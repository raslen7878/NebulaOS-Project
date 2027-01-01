/* ARP, IPv4, ICMP echo and DHCP over the Realtek driver. Everything is
 * polled: a command that waits for an answer keeps calling net_poll(). */
#include <stddef.h>
#include "../include/network.h"
#include "../include/rtl8169.h"
#include "../include/nic.h"
#include "../include/pit.h"

#define FRAME_MAX   1514u
#define TYPE_IP     0x0800u
#define TYPE_ARP    0x0806u
#define PROTO_ICMP  1u
#define PROTO_UDP   17u
#define PROTO_TCP   6u
#define TCP_BUF     8192u               /* receive buffer */
#define TCP_MSS     1460u
#define T_FIN       0x01u
#define T_SYN       0x02u
#define T_RST       0x04u
#define T_PSH       0x08u
#define T_ACK       0x10u
#define ARP_CACHE   8u
#define DNS_PORT    49152u              /* our side of a DNS query */
#define DHCP_XID    0x4E45424Cu         /* "NEBL" */

static net_interface_t g_net;
static uint8_t g_frame_in[FRAME_MAX + 4u];
static uint8_t g_frame_out[FRAME_MAX];
static struct { uint32_t ip; uint8_t mac[6]; } g_arp[ARP_CACHE];
static uint32_t g_arp_next;
static uint16_t g_ping_seq;
static int g_ping_answered;
static struct {                         /* the last DHCP answer */
    int type;                           /* 2 offer, 5 ack, 6 nak */
    uint32_t ip, mask, router, dns, server;
} g_dhcp;
static struct {                         /* the DNS query in flight */
    uint16_t id;
    uint32_t len;                       /* length of the question */
    uint8_t question[260];
    uint32_t ip;
    int done;
} g_dns;
static struct {                         /* the one TCP connection */
    int open, connected, peer_closed, failed;
    uint32_t ip;
    uint16_t port, local;
    uint32_t seq;                       /* next byte we send */
    uint32_t una;                       /* oldest byte not acknowledged */
    uint32_t ack;                       /* next byte we expect */
    uint8_t mac[6];
    uint8_t buf[TCP_BUF];
    uint32_t head, used;
} g_tcp;

static void copy(uint8_t *to, const uint8_t *from, uint32_t n)
{
    while (n--)
        *to++ = *from++;
}
static void put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}
static void put32(uint8_t *p, uint32_t v)
{
    put16(p, v >> 16);
    put16(p + 2, v);
}
static uint32_t get16(const uint8_t *p)
{
    return ((uint32_t)p[0] << 8) | p[1];
}
static uint32_t get32(const uint8_t *p)
{
    return (get16(p) << 16) | get16(p + 2);
}

static uint32_t checksum(const uint8_t *p, uint32_t n)
{
    uint32_t sum = 0u;
    for (; n > 1u; n -= 2u, p += 2)
        sum += get16(p);
    if (n)
        sum += (uint32_t)p[0] << 8;
    while (sum >> 16)
        sum = (sum & 0xFFFFu) + (sum >> 16);
    return ~sum & 0xFFFFu;
}

static void eth_header(const uint8_t *to, uint32_t type)
{
    copy(g_frame_out, to, 6u);
    copy(g_frame_out + 6, g_net.mac, 6u);
    put16(g_frame_out + 12, type);
}

static void arp_send(uint32_t op, const uint8_t *to, uint32_t target_ip)
{
    static const uint8_t broadcast[6] = { 255, 255, 255, 255, 255, 255 };
    uint8_t *a = g_frame_out + 14;
    uint32_t i;

    eth_header(to ? to : broadcast, TYPE_ARP);
    put16(a, 1u);
    put16(a + 2, TYPE_IP);
    a[4] = 6u;
    a[5] = 4u;
    put16(a + 6, op);
    copy(a + 8, g_net.mac, 6u);
    put32(a + 14, g_net.ip);
    for (i = 0u; i < 6u; ++i)
        a[18 + i] = to ? to[i] : 0u;
    put32(a + 24, target_ip);
    (void)rtl8169_send(g_frame_out, 42u);
}

static const uint8_t *arp_find(uint32_t ip)
{
    uint32_t i;
    for (i = 0u; i < ARP_CACHE; ++i)
        if (g_arp[i].ip == ip && ip)
            return g_arp[i].mac;
    return NULL;
}

static void arp_receive(const uint8_t *a, uint32_t len)
{
    uint32_t sender, i;

    if (len < 28u || get16(a + 2) != TYPE_IP)
        return;
    sender = get32(a + 14);
    if (sender && g_net.ip && get32(a + 24) == g_net.ip) {
        for (i = 0u; i < ARP_CACHE && g_arp[i].ip != sender; ++i)
            ;
        if (i == ARP_CACHE)
            i = g_arp_next++ % ARP_CACHE;
        g_arp[i].ip = sender;
        copy(g_arp[i].mac, a + 8, 6u);
        if (get16(a + 6) == 1u)
            arp_send(2u, g_arp[i].mac, sender);
    }
}

/* the payload is already at g_frame_out + 34 */
static void ip_send(const uint8_t *mac, uint32_t to, uint32_t proto,
                    uint32_t len)
{
    uint8_t *ip = g_frame_out + 14;
    static uint16_t id;

    eth_header(mac, TYPE_IP);
    ip[0] = 0x45u;
    ip[1] = 0u;
    put16(ip + 2, 20u + len);
    put16(ip + 4, ++id);
    put16(ip + 6, 0x4000u);             /* do not fragment */
    ip[8] = 64u;
    ip[9] = (uint8_t)proto;
    put16(ip + 10, 0u);
    put32(ip + 12, g_net.ip);
    put32(ip + 16, to);
    put16(ip + 10, checksum(ip, 20u));
    (void)rtl8169_send(g_frame_out, 34u + len);
}

static void icmp_receive(const uint8_t *frame, uint32_t from,
                         const uint8_t *icmp, uint32_t len)
{
    if (len < 8u || len > FRAME_MAX - 34u || checksum(icmp, len))
        return;
    if (icmp[0] == 0u && get16(icmp + 6) == g_ping_seq) {
        g_ping_answered = 1;
    } else if (icmp[0] == 8u) {         /* somebody pings us */
        uint8_t *out = g_frame_out + 34;
        copy(out, icmp, len);
        out[0] = 0u;
        put16(out + 2, 0u);
        put16(out + 2, checksum(out, len));
        ip_send(frame + 6, from, PROTO_ICMP, len);
    }
}

static void dhcp_receive(const uint8_t *d, uint32_t len)
{
    uint32_t i = 240u, k;

    if (len < 244u || d[0] != 2u || get32(d + 4) != DHCP_XID ||
        get32(d + 236) != 0x63825363u)
        return;
    for (k = 0u; k < 6u; ++k)
        if (d[28 + k] != g_net.mac[k])
            return;
    g_dhcp.ip = get32(d + 16);
    while (i < len && d[i] != 255u) {
        uint32_t code = d[i], n;
        if (!code) {
            ++i;
            continue;
        }
        if (i + 1u >= len || i + 2u + (n = d[i + 1u]) > len)
            break;
        if (code == 53u && n >= 1u) g_dhcp.type = d[i + 2u];
        if (code == 1u && n >= 4u)  g_dhcp.mask = get32(d + i + 2u);
        if (code == 3u && n >= 4u)  g_dhcp.router = get32(d + i + 2u);
        if (code == 6u && n >= 4u)  g_dhcp.dns = get32(d + i + 2u);
        if (code == 54u && n >= 4u) g_dhcp.server = get32(d + i + 2u);
        i += 2u + n;
    }
}

/* bytes taken by the name at d[i], 0 when it runs past the end */
static uint32_t dns_name_size(const uint8_t *d, uint32_t len, uint32_t i)
{
    uint32_t start = i;
    while (i < len) {
        if (!d[i])
            return i + 1u - start;
        if ((d[i] & 0xC0u) == 0xC0u)    /* pointer: always ends a name */
            return i + 2u <= len ? i + 2u - start : 0u;
        i += 1u + d[i];
    }
    return 0u;
}

static void dns_receive(const uint8_t *d, uint32_t len)
{
    uint32_t i, k, n, count, size;

    if (len < 12u + g_dns.len || get16(d) != g_dns.id ||
        !(d[2] & 0x80u) || get16(d + 4) != 1u)
        return;
    for (k = 0u; k < g_dns.len; ++k)    /* it must answer our question */
        if (d[12u + k] != g_dns.question[k])
            return;
    g_dns.done = 1;
    if (d[3] & 0x0Fu)                   /* the server reports an error */
        return;
    count = get16(d + 6);
    i = 12u + g_dns.len;
    while (count--) {
        n = dns_name_size(d, len, i);
        if (!n || i + n + 10u > len)
            return;
        i += n;
        size = get16(d + i + 8);
        if (i + 10u + size > len)
            return;
        if (get16(d + i) == 1u && get16(d + i + 2) == 1u && size == 4u) {
            g_dns.ip = get32(d + i + 10);
            return;
        }
        i += 10u + size;                /* a CNAME or other record */
    }
}

/* one's complement sum over the pseudo header and the segment */
static uint32_t tcp_checksum(uint32_t from, uint32_t to,
                             const uint8_t *seg, uint32_t len)
{
    uint32_t sum = (from >> 16) + (from & 0xFFFFu) + (to >> 16) +
                   (to & 0xFFFFu) + PROTO_TCP + len;
    uint32_t i;

    for (i = 0u; i + 1u < len; i += 2u)
        sum += get16(seg + i);
    if (len & 1u)
        sum += (uint32_t)seg[len - 1u] << 8;
    while (sum >> 16)
        sum = (sum & 0xFFFFu) + (sum >> 16);
    return ~sum & 0xFFFFu;
}

static void tcp_segment(uint32_t flags, uint32_t seq,
                        const uint8_t *data, uint32_t len)
{
    uint8_t *t = g_frame_out + 34;
    uint32_t header = (flags & T_SYN) ? 24u : 20u;

    put16(t, g_tcp.local);
    put16(t + 2, g_tcp.port);
    put32(t + 4, seq);
    put32(t + 8, (flags & T_ACK) ? g_tcp.ack : 0u);
    t[12] = (uint8_t)((header / 4u) << 4);
    t[13] = (uint8_t)flags;
    put16(t + 14, TCP_BUF - g_tcp.used);        /* window */
    put16(t + 16, 0u);
    put16(t + 18, 0u);
    if (flags & T_SYN) {                        /* our maximum segment */
        t[20] = 2u;
        t[21] = 4u;
        put16(t + 22, TCP_MSS);
    }
    if (len)
        copy(t + header, data, len);
    put16(t + 16, tcp_checksum(g_net.ip, g_tcp.ip, t, header + len));
    ip_send(g_tcp.mac, g_tcp.ip, PROTO_TCP, header + len);
}

static void tcp_receive(uint32_t from, const uint8_t *t, uint32_t len)
{
    uint32_t header, flags, seq, ack, n, i;

    if (!g_tcp.open || len < 20u || from != g_tcp.ip ||
        get16(t) != g_tcp.port || get16(t + 2) != g_tcp.local ||
        tcp_checksum(from, g_net.ip, t, len))
        return;
    header = (uint32_t)(t[12] >> 4) * 4u;
    if (header < 20u || header > len)
        return;
    flags = t[13];
    seq = get32(t + 4);
    ack = get32(t + 8);

    if (!g_tcp.connected) {                     /* waiting for SYN+ACK */
        if (!(flags & T_ACK) || ack != g_tcp.seq)
            return;
        if (flags & T_RST) {
            g_tcp.failed = 1;
        } else if (flags & T_SYN) {
            g_tcp.ack = seq + 1u;
            g_tcp.una = ack;
            g_tcp.connected = 1;
            tcp_segment(T_ACK, g_tcp.seq, NULL, 0u);
        }
        return;
    }
    if (flags & T_RST) {
        if (seq == g_tcp.ack)
            g_tcp.failed = 1;
        return;
    }
    if ((flags & T_ACK) && ack - g_tcp.una <= g_tcp.seq - g_tcp.una)
        g_tcp.una = ack;

    n = len - header;
    if (!n && !(flags & (T_FIN | T_SYN)))
        return;                                 /* a bare ACK */
    if (seq == g_tcp.ack && !g_tcp.peer_closed) {   /* only in order */
        uint32_t room = TCP_BUF - g_tcp.used;
        uint32_t take = n < room ? n : room;
        for (i = 0u; i < take; ++i)
            g_tcp.buf[(g_tcp.head + g_tcp.used + i) % TCP_BUF] = t[header + i];
        g_tcp.used += take;
        g_tcp.ack += take;
        if ((flags & T_FIN) && take == n) {
            g_tcp.ack++;
            g_tcp.peer_closed = 1;
        }
    }
    tcp_segment(T_ACK, g_tcp.seq, NULL, 0u);    /* also asks for a resend */
}

static void ip_receive(const uint8_t *frame, const uint8_t *ip, uint32_t len)
{
    uint32_t header, total;
    const uint8_t *body;

    if (len < 20u || (ip[0] >> 4) != 4u)
        return;
    header = (uint32_t)(ip[0] & 0x0Fu) * 4u;
    total = get16(ip + 2);
    if (header < 20u || total < header || total > len ||
        (get16(ip + 6) & 0x3FFFu))              /* no fragments */
        return;
    body = ip + header;
    total -= header;
    if (ip[9] == PROTO_UDP && total >= 8u && get16(body + 2) == 68u)
        dhcp_receive(body + 8, total - 8u);
    else if (ip[9] == PROTO_UDP && total >= 8u &&
             get16(body) == 53u && get16(body + 2) == DNS_PORT &&
             get32(ip + 12) == g_net.dns && get32(ip + 16) == g_net.ip)
        dns_receive(body + 8, total - 8u);
    else if (ip[9] == PROTO_TCP && g_net.ip && get32(ip + 16) == g_net.ip)
        tcp_receive(get32(ip + 12), body, total);
    else if (ip[9] == PROTO_ICMP && g_net.ip && get32(ip + 16) == g_net.ip)
        icmp_receive(frame, get32(ip + 12), body, total);
}

void net_poll(void)
{
    int len, budget = 32;

    if (!g_net.up)
        return;
    while (budget-- &&
           (len = rtl8169_receive(g_frame_in, sizeof(g_frame_in))) > 0) {
        if (len < 14)
            continue;
        if (get16(g_frame_in + 12) == TYPE_ARP)
            arp_receive(g_frame_in + 14, (uint32_t)len - 14u);
        else if (get16(g_frame_in + 12) == TYPE_IP)
            ip_receive(g_frame_in, g_frame_in + 14, (uint32_t)len - 14u);
    }
}

/* polls until *flag is set or `ticks` (10 ms each) have passed */
static int wait_for(const int *flag, uint32_t ticks)
{
    uint32_t start = pit_get_ticks();
    do {
        net_poll();
        if (*(const volatile int *)flag)
            return 1;
    } while (pit_get_ticks() - start < ticks);
    return 0;
}

int net_init(void)
{
    const nic_info_t *nic;

    if (g_net.up)
        return 0;
    if (rtl8169_init() < 0)
        return -1;
    nic = nic_get();
    copy(g_net.mac, nic->mac, 6u);
    g_net.up = 1;
    return 0;
}

const net_interface_t *net_state(void)
{
    return &g_net;
}

/* builds and broadcasts a DISCOVER (1) or REQUEST (3) */
static void dhcp_send(uint32_t type)
{
    static const uint8_t broadcast[6] = { 255, 255, 255, 255, 255, 255 };
    uint8_t *udp = g_frame_out + 34, *d = udp + 8;
    uint32_t i, n = 240u, saved = g_net.ip;

    for (i = 0u; i < 300u; ++i)
        d[i] = 0u;
    d[0] = 1u;                          /* request */
    d[1] = 1u;                          /* Ethernet */
    d[2] = 6u;
    put32(d + 4, DHCP_XID);
    put16(d + 10, 0x8000u);             /* answer by broadcast */
    copy(d + 28, g_net.mac, 6u);
    put32(d + 236, 0x63825363u);
    d[n++] = 53u; d[n++] = 1u; d[n++] = (uint8_t)type;
    if (type == 3u) {
        d[n++] = 50u; d[n++] = 4u; put32(d + n, g_dhcp.ip); n += 4u;
        d[n++] = 54u; d[n++] = 4u; put32(d + n, g_dhcp.server); n += 4u;
    }
    d[n++] = 55u; d[n++] = 3u; d[n++] = 1u; d[n++] = 3u; d[n++] = 6u;
    d[n++] = 255u;

    put16(udp, 68u);
    put16(udp + 2, 67u);
    put16(udp + 4, 308u);
    put16(udp + 6, 0u);                 /* no checksum (allowed in IPv4) */
    g_net.ip = 0u;
    ip_send(broadcast, 0xFFFFFFFFu, PROTO_UDP, 308u);
    g_net.ip = saved;
}

/* sends and waits for an answer of the wanted type, three times */
static int dhcp_exchange(uint32_t send, int want)
{
    uint32_t attempt, start;

    for (attempt = 0u; attempt < 3u; ++attempt) {
        g_dhcp.type = 0;
        dhcp_send(send);
        start = pit_get_ticks();
        while (pit_get_ticks() - start < 200u) {
            net_poll();
            if (g_dhcp.type == want)
                return 0;
            if (g_dhcp.type == 6)
                return -1;
        }
    }
    return -1;
}

int net_dhcp(void)
{
    if (net_init() < 0)
        return -1;
    g_dhcp.mask = g_dhcp.router = g_dhcp.dns = g_dhcp.server = 0u;
    if (dhcp_exchange(1u, 2) < 0 || dhcp_exchange(3u, 5) < 0)
        return -1;
    g_net.ip = g_dhcp.ip;
    g_net.netmask = g_dhcp.mask;
    g_net.gateway = g_dhcp.router;
    g_net.dns = g_dhcp.dns;
    return 0;
}

/* MAC of the next hop towards `to`, asking by ARP when needed */
static const uint8_t *next_hop(uint32_t to)
{
    const uint8_t *mac;
    uint32_t hop, attempt, start;

    /* outside our network everything goes through the gateway */
    hop = (to & g_net.netmask) == (g_net.ip & g_net.netmask) ? to
                                                             : g_net.gateway;
    if (!hop)
        return NULL;
    for (attempt = 0u; !(mac = arp_find(hop)) && attempt < 3u; ++attempt) {
        arp_send(1u, NULL, hop);
        start = pit_get_ticks();
        while (!arp_find(hop) && pit_get_ticks() - start < 50u)
            net_poll();
    }
    return arp_find(hop);
}

int net_ping(uint32_t to, uint32_t *ms)
{
    uint8_t *icmp;
    const uint8_t *mac;
    uint32_t start, i;

    if (!g_net.up || !g_net.ip)
        return -1;
    mac = next_hop(to);
    if (!mac)
        return -1;

    icmp = g_frame_out + 34;
    icmp[0] = 8u;
    icmp[1] = 0u;
    put16(icmp + 2, 0u);
    put16(icmp + 4, 0x4E42u);
    put16(icmp + 6, ++g_ping_seq);
    for (i = 8u; i < 40u; ++i)
        icmp[i] = (uint8_t)i;
    put16(icmp + 2, checksum(icmp, 40u));
    g_ping_answered = 0;
    start = pit_get_ticks();
    ip_send(mac, to, PROTO_ICMP, 40u);
    if (!wait_for(&g_ping_answered, 100u))
        return -2;
    if (ms)
        *ms = (pit_get_ticks() - start) * 10u;
    return 0;
}

/* writes "www.example.com" as labels, returns the length or 0 if invalid */
static uint32_t dns_encode(const char *name, uint8_t *out)
{
    uint32_t n = 0u, label;

    while (*name) {
        for (label = 0u; name[label] && name[label] != '.'; ++label)
            ;
        if (!label || label > 63u || n + label + 2u > 255u)
            return 0u;
        out[n++] = (uint8_t)label;
        copy(out + n, (const uint8_t *)name, label);
        n += label;
        name += label;
        if (*name == '.')
            ++name;
    }
    if (!n)
        return 0u;
    out[n++] = 0u;
    return n;
}

uint32_t net_resolve(const char *name)
{
    uint8_t *udp = g_frame_out + 34, *d = udp + 8;
    const uint8_t *mac;
    uint32_t n, attempt;

    if (!g_net.up || !g_net.ip || !g_net.dns)
        return 0u;
    n = dns_encode(name, g_dns.question);
    if (!n)
        return 0u;
    put16(g_dns.question + n, 1u);      /* type A */
    put16(g_dns.question + n + 2u, 1u); /* class IN */
    g_dns.len = n + 4u;
    g_dns.id = (uint16_t)(g_dns.id + 1u + pit_get_ticks());
    g_dns.ip = 0u;

    for (attempt = 0u; attempt < 3u; ++attempt) {
        mac = next_hop(g_net.dns);
        if (!mac)
            return 0u;
        put16(d, g_dns.id);
        put16(d + 2, 0x0100u);          /* please recurse */
        put16(d + 4, 1u);               /* one question */
        put16(d + 6, 0u);
        put16(d + 8, 0u);
        put16(d + 10, 0u);
        copy(d + 12, g_dns.question, g_dns.len);
        put16(udp, DNS_PORT);
        put16(udp + 2, 53u);
        put16(udp + 4, 20u + g_dns.len);
        put16(udp + 6, 0u);             /* no checksum */
        g_dns.done = 0;
        ip_send(mac, g_net.dns, PROTO_UDP, 20u + g_dns.len);
        if (wait_for(&g_dns.done, 200u))
            break;
    }
    g_dns.len = 0u;                     /* ignore late answers */
    g_dns.id++;
    return g_dns.ip;
}

int net_tcp_connect(uint32_t to, uint16_t port)
{
    const uint8_t *mac;
    uint32_t attempt, start;
    static uint16_t next_port;

    if (!g_net.up || !g_net.ip || !(mac = next_hop(to)))
        return -1;
    copy(g_tcp.mac, mac, 6u);
    g_tcp.ip = to;
    g_tcp.port = port;
    g_tcp.local = (uint16_t)(50000u + (pit_get_ticks() + next_port++) % 10000u);
    g_tcp.connected = g_tcp.peer_closed = g_tcp.failed = 0;
    g_tcp.head = g_tcp.used = g_tcp.ack = 0u;
    g_tcp.seq = pit_get_ticks() * 2654435761u;
    g_tcp.open = 1;
    g_tcp.seq++;                                /* the SYN takes a number */

    for (attempt = 0u; attempt < 4u && !g_tcp.failed; ++attempt) {
        tcp_segment(T_SYN, g_tcp.seq - 1u, NULL, 0u);
        start = pit_get_ticks();
        while (pit_get_ticks() - start < 150u) {
            net_poll();
            if (g_tcp.connected)
                return 0;
            if (g_tcp.failed)
                break;
        }
    }
    g_tcp.open = 0;
    return -1;
}

/* one segment at a time, sent again until it is acknowledged */
int net_tcp_send(const void *data, uint32_t len)
{
    const uint8_t *p = data;
    uint32_t n, seq, attempt, start;

    while (len) {
        if (!g_tcp.open || g_tcp.failed)
            return -1;
        n = len < TCP_MSS ? len : TCP_MSS;
        seq = g_tcp.seq;
        g_tcp.seq += n;
        for (attempt = 0u; g_tcp.una != g_tcp.seq; ++attempt) {
            if (attempt == 5u || g_tcp.failed)
                return -1;
            tcp_segment(T_ACK | T_PSH, seq, p, n);
            start = pit_get_ticks();
            while (g_tcp.una != g_tcp.seq && pit_get_ticks() - start < 100u)
                net_poll();
        }
        p += n;
        len -= n;
    }
    return 0;
}

/* bytes read, 0 when the other side has finished, -1 on error or timeout */
int net_tcp_recv(void *buf, uint32_t max)
{
    uint8_t *out = buf;
    uint32_t n = 0u, start, was_low;

    if (!g_tcp.open)
        return -1;
    start = pit_get_ticks();
    while (!g_tcp.used) {
        if (g_tcp.peer_closed)
            return 0;
        if (g_tcp.failed || pit_get_ticks() - start > 1000u)
            return -1;
        net_poll();
    }
    was_low = TCP_BUF - g_tcp.used < TCP_MSS;
    while (n < max && g_tcp.used) {
        out[n++] = g_tcp.buf[g_tcp.head];
        g_tcp.head = (g_tcp.head + 1u) % TCP_BUF;
        g_tcp.used--;
    }
    if (was_low)                                /* tell it there is room */
        tcp_segment(T_ACK, g_tcp.seq, NULL, 0u);
    return (int)n;
}

void net_tcp_close(void)
{
    if (g_tcp.open && g_tcp.connected && !g_tcp.failed) {
        tcp_segment(T_FIN | T_ACK, g_tcp.seq, NULL, 0u);
        g_tcp.seq++;
    }
    g_tcp.open = 0;
}

uint32_t net_aton(const char *text)
{
    uint32_t ip = 0u, part, digits, i;

    for (i = 0u; i < 4u; ++i) {
        for (part = digits = 0u; *text >= '0' && *text <= '9' && digits < 3u;
             ++text, ++digits)
            part = part * 10u + (uint32_t)(*text - '0');
        if (!digits || part > 255u || *text != (i < 3u ? '.' : '\0'))
            return 0u;
        if (i < 3u)
            ++text;
        ip = (ip << 8) | part;
    }
    return ip;
}

void net_ntoa(uint32_t ip, char *out)
{
    uint32_t i;
    for (i = 0u; i < 4u; ++i) {
        uint32_t v = (ip >> (24u - 8u * i)) & 255u;
        if (v >= 100u) *out++ = (char)('0' + v / 100u);
        if (v >= 10u)  *out++ = (char)('0' + v / 10u % 10u);
        *out++ = (char)('0' + v % 10u);
        if (i < 3u)    *out++ = '.';
    }
    *out = '\0';
}

/* lwIP on top of the rtl8169/rtl8139 driver (NO_SYS, polled). */
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/timeouts.h"
#include "lwip/dhcp.h"
#include "lwip/dns.h"
#include "lwip/tcp.h"
#include "string.h"
#include "lwip/etharp.h"
#include "netif/ethernet.h"
#include "network.h"
#include "rtl8169.h"
#include "pit.h"
#include "lwip_port.h"
#include "rtc.h"
#include "bearssl.h"
#include "trust_anchors.h"

static struct netif nif;
static unsigned char rx[1600], tx[1600];
static int started;

u32_t sys_now(void) { return pit_get_ticks() * 10u; }      /* PIT is 100 Hz */

static int has_rdrand(void)
{
    unsigned a = 1, b, c = 0, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
    return (c >> 30) & 1u;
}

static int rdrand32(unsigned *out)
{
    unsigned char ok = 0;
    int tries;
    for (tries = 0; tries < 10 && !ok; ++tries)
        __asm__ volatile("rdrand %0; setc %1" : "=r"(*out), "=qm"(ok));
    return ok;
}

unsigned int lwip_port_rand(void)
{
    static unsigned int s = 0x9e3779b9u;
    unsigned r;
    if (has_rdrand() && rdrand32(&r))
        return r;
    s ^= pit_get_ticks();                  /* weak fallback, never for TLS */
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return s;
}

static err_t link_output(struct netif *n, struct pbuf *p)
{
    (void)n;
    if (p->tot_len > sizeof(tx))
        return ERR_BUF;
    pbuf_copy_partial(p, tx, p->tot_len, 0);
    return rtl8169_send(tx, p->tot_len) < 0 ? ERR_IF : ERR_OK;
}

static err_t netif_setup(struct netif *n)
{
    int i;
    n->name[0] = 'e'; n->name[1] = 'n';
    n->output = etharp_output;
    n->linkoutput = link_output;
    n->mtu = 1500;
    n->hwaddr_len = 6;
    for (i = 0; i < 6; ++i) n->hwaddr[i] = net_state()->mac[i];
    n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
    return ERR_OK;
}

static void poll(void)
{
    int len, budget = 32;
    while (budget-- && (len = rtl8169_receive(rx, sizeof(rx))) > 0) {
        struct pbuf *p = pbuf_alloc(PBUF_RAW, (u16_t)len, PBUF_POOL);
        if (!p) break;
        pbuf_take(p, rx, (u16_t)len);
        if (nif.input(p, &nif) != ERR_OK) pbuf_free(p);
    }
    sys_check_timeouts();
}

int lwip_start(void)
{
    u32_t t0;
    if (!started) {
        if (net_init() < 0) return -1;
        lwip_init();
        if (!netif_add(&nif, IP4_ADDR_ANY4, IP4_ADDR_ANY4, IP4_ADDR_ANY4,
                       0, netif_setup, ethernet_input))
            return -1;
        netif_set_default(&nif);
        netif_set_link_up(&nif);
        netif_set_up(&nif);
        if (dhcp_start(&nif) != ERR_OK) return -1;
        started = 1;
    }
    for (t0 = sys_now(); !dhcp_supplied_address(&nif); poll())
        if (sys_now() - t0 > 10000u) return -1;
    return 0;
}

static unsigned lwip_port_seq;
static int dns_state;                     /* 0 waiting, 1 found, -1 failed */
static ip_addr_t dns_result;

static void found(const char *name, const ip_addr_t *ip, void *arg)
{
    (void)name;                                  /* seq drops late answers */
    if ((unsigned)(mem_ptr_t)arg != lwip_port_seq) return;
    if (ip) { dns_result = *ip; dns_state = 1; } else dns_state = -1;
}

int lwip_resolve(const char *host, char out[16])
{
    u32_t t0;
    err_t e;
    if (lwip_start() < 0) return -1;
    dns_state = 0;
    ++lwip_port_seq;
    e = dns_gethostbyname(host, &dns_result, found,
                          (void *)(mem_ptr_t)lwip_port_seq);
    if (e == ERR_OK) dns_state = 1;
    else if (e != ERR_INPROGRESS) return -1;
    for (t0 = sys_now(); !dns_state && sys_now() - t0 < 8000u; )
        poll();
    if (dns_state != 1) return -1;
    ip4addr_ntoa_r(ip_2_ip4(&dns_result), out, 16);
    return 0;
}


/* ---------------- HTTP/1.0 GET, plain or over TLS ---------------- */
static struct {
    struct tcp_pcb *pcb;
    struct pbuf *rx;                 /* received, not yet consumed */
    int up, eof;
    char req[400];
} c;
static br_ssl_client_context sc;
static br_x509_minimal_context xc;
static unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];
static int tls_error;

int lwip_tls_error(void) { return tls_error; }

static err_t on_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    (void)arg; (void)pcb; (void)err;
    if (!p) c.eof = 1;
    else if (c.rx) pbuf_cat(c.rx, p);
    else c.rx = p;
    return ERR_OK;
}

static void on_err(void *arg, err_t err)          /* lwIP already freed the pcb */
{
    (void)arg; (void)err;
    c.pcb = 0;
    c.eof = 1;
}

static err_t on_connected(void *arg, struct tcp_pcb *pcb, err_t err)
{
    (void)arg; (void)pcb; (void)err;
    c.up = 1;
    return ERR_OK;
}

/* take up to n received bytes and reopen the TCP window */
static int take(void *dst, int n)
{
    if (!c.rx) return 0;
    if (n > c.rx->tot_len) n = c.rx->tot_len;
    pbuf_copy_partial(c.rx, dst, (u16_t)n, 0);
    c.rx = pbuf_free_header(c.rx, (u16_t)n);
    if (c.pcb) tcp_recved(c.pcb, (u16_t)n);
    return n;
}

static int give(const void *src, int n)
{
    if (!c.pcb) return 0;
    if (n > tcp_sndbuf(c.pcb)) n = tcp_sndbuf(c.pcb);
    if (!n || tcp_write(c.pcb, src, (u16_t)n, TCP_WRITE_FLAG_COPY) != ERR_OK)
        return 0;
    tcp_output(c.pcb);
    return n;
}

static int add(int n, const char *s)
{
    while (*s && n < (int)sizeof(c.req) - 1) c.req[n++] = *s++;
    c.req[n] = '\0';
    return n;
}

/* certificate dates are checked against the CMOS clock (taken as UTC) */
static void set_cert_time(void)
{
    rtc_time_t t;
    unsigned y, era, yoe, doy, m;
    rtc_read(&t);
    y = t.year - (t.month <= 2);
    m = t.month > 2 ? t.month - 3u : t.month + 9u;
    era = y / 400u;
    yoe = y - era * 400u;
    doy = (153u * m + 2u) / 5u + t.day - 1u;
    br_x509_minimal_set_time(&xc,
        era * 146097u + yoe * 365u + yoe / 4u - yoe / 100u + doy + 60u,
        t.hour * 3600u + t.minute * 60u + t.second);
}

static int tls_setup(const char *host)
{
    unsigned seed[8];
    int i;
    if (!has_rdrand()) return 0;
    for (i = 0; i < 8; ++i)
        if (!rdrand32(&seed[i])) return 0;
    br_ssl_client_init_full(&sc, &xc, TAs, TAs_NUM);
    set_cert_time();
    br_ssl_engine_set_buffer(&sc.eng, iobuf, sizeof(iobuf), 1);
    br_ssl_engine_inject_entropy(&sc.eng, seed, sizeof(seed));
    return br_ssl_client_reset(&sc, host, 0);
}

/* Stores headers + body in buf, NUL ended. Returns the length, or
 * -1 network, -2 no hardware random (TLS refused), -3 TLS failure. */
int lwip_http_get(int secure, const char *host, const char *path,
                  char *buf, int max)
{
    char ip[16];
    ip_addr_t addr;
    u32_t t0;
    int n, len = 0, sent = 0, reqlen;
    br_ssl_engine_context *e = &sc.eng;

    tls_error = 0;
    if (max < 2 || lwip_resolve(host, ip) < 0 || !ipaddr_aton(ip, &addr))
        return -1;
    n = add(0, "GET ");
    n = add(n, path);
    n = add(n, " HTTP/1.0\r\nHost: ");
    n = add(n, host);
    reqlen = add(n, "\r\nUser-Agent: Nebula\r\nConnection: close\r\n\r\n");
    if (secure && !tls_setup(host)) return -2;

    c.rx = 0;
    c.up = c.eof = 0;
    c.pcb = tcp_new();
    if (!c.pcb) return -1;
    tcp_recv(c.pcb, on_recv);
    tcp_err(c.pcb, on_err);
    if (tcp_connect(c.pcb, &addr, secure ? 443 : 80, on_connected) != ERR_OK)
        c.eof = 1;

    for (t0 = sys_now(); len < max - 1 && sys_now() - t0 < 20000u; ) {
        unsigned st, moved = 0;
        size_t room;
        unsigned char *p;

        poll();
        if (!c.up) { if (c.eof) break; continue; }
        if (!secure) {
            if (sent < reqlen) sent += give(c.req + sent, reqlen - sent);
            len += take(buf + len, max - 1 - len);
            if (c.eof && !c.rx) break;
            continue;
        }
        st = br_ssl_engine_current_state(e);
        if (st & BR_SSL_CLOSED) break;
        if (st & BR_SSL_SENDREC) {
            p = br_ssl_engine_sendrec_buf(e, &room);
            n = give(p, (int)room);
            if (n) { br_ssl_engine_sendrec_ack(e, n); moved = 1; }
        } else if (st & BR_SSL_RECVAPP) {
            p = br_ssl_engine_recvapp_buf(e, &room);
            n = (int)room < max - 1 - len ? (int)room : max - 1 - len;
            memcpy(buf + len, p, n);
            len += n;
            br_ssl_engine_recvapp_ack(e, n);
            moved = 1;
        } else if ((st & BR_SSL_SENDAPP) && sent < reqlen) {
            p = br_ssl_engine_sendapp_buf(e, &room);
            n = (int)room < reqlen - sent ? (int)room : reqlen - sent;
            memcpy(p, c.req + sent, n);
            sent += n;
            br_ssl_engine_sendapp_ack(e, n);
            if (sent == reqlen) br_ssl_engine_flush(e, 0);
            moved = 1;
        }
        if ((br_ssl_engine_current_state(e) & BR_SSL_RECVREC) && c.rx) {
            p = br_ssl_engine_recvrec_buf(e, &room);
            n = take(p, (int)room);
            br_ssl_engine_recvrec_ack(e, n);
            moved = 1;
        }
        if (!moved && c.eof && !c.rx) break;
    }
    if (secure) tls_error = br_ssl_engine_last_error(e);
    if (c.pcb) {                              /* detach before letting go */
        tcp_recv(c.pcb, 0); tcp_err(c.pcb, 0);
        tcp_abort(c.pcb);
        c.pcb = 0;
    }
    if (c.rx) { pbuf_free(c.rx); c.rx = 0; }
    buf[len] = '\0';
    return len ? len : secure && tls_error ? -3 : -1;
}

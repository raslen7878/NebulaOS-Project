#include "bearssl.h"
#include "tls.h"
#include "../../include/network.h"
#include "../../include/rtc.h"
#include "trust.inc"                /* TAs, TAs_NUM: made by scripts/get_bearssl.sh */

static br_ssl_client_context sc;
static br_x509_minimal_context xc;
static br_sslio_context io;
static unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];

static int sock_read(void *c, unsigned char *buf, size_t len)
{
    int n = net_tcp_recv(buf, (uint32_t)len);
    (void)c;
    return n > 0 ? n : -1;
}
static int sock_write(void *c, const unsigned char *buf, size_t len)
{
    (void)c;
    return net_tcp_send(buf, (uint32_t)len) == 0 ? (int)len : -1;
}
static void cpuid(uint32_t leaf, uint32_t *a, uint32_t *c)
{
    uint32_t b, d;
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(b), "=c"(*c), "=d"(d)
                     : "a"(leaf), "c"(0));
}
/* random bytes from the CPU; without RDRAND there is no HTTPS */
static int entropy(unsigned char *out, int len)
{
    uint32_t a, c, v = 0;
    int i, tries;
    cpuid(1, &a, &c);
    if (!(c & (1u << 30)))
        return 0;
    for (i = 0; i < len; ++i) {
        if (!(i & 3)) {
            unsigned char ok = 0;
            for (tries = 0; tries < 10 && !ok; ++tries)
                __asm__ volatile("rdrand %0; setc %1" : "=r"(v), "=qm"(ok));
            if (!ok)
                return 0;
        }
        out[i] = (unsigned char)(v >> (8 * (i & 3)));
    }
    return 1;
}
/* the clock, as BearSSL wants it: days since year 0, seconds in the day */
static void now(uint32_t *days, uint32_t *secs)
{
    static const uint16_t before[12] =
        { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    rtc_time_t t;
    uint32_t y, leap;
    rtc_read(&t);
    y = t.year;
    leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    *days = 365u * y + (y + 3u) / 4u - (y + 99u) / 100u + (y + 399u) / 400u +
            before[(t.month - 1) % 12] + (leap && t.month > 2) + t.day - 1u;
    *secs = t.hour * 3600u + t.minute * 60u + t.second;
}
int tls_open(unsigned long ip, const char *host)
{
    unsigned char seed[32];
    uint32_t days, secs;

    if (!entropy(seed, sizeof(seed)))
        return -1;
    br_ssl_client_init_full(&sc, &xc, TAs, TAs_NUM);   /* checks certificates */
    now(&days, &secs);
    br_x509_minimal_set_time(&xc, days, secs);
    br_ssl_engine_set_buffer(&sc.eng, iobuf, sizeof(iobuf), 1);
    br_ssl_engine_inject_entropy(&sc.eng, seed, sizeof(seed));
    if (!br_ssl_client_reset(&sc, host, 0))            /* host is verified */
        return -1;
    if (net_tcp_connect(ip, 443) < 0)
        return -1;
    br_sslio_init(&io, &sc.eng, sock_read, 0, sock_write, 0);
    return 0;
}
int tls_send(const char *data, int len) { return br_sslio_write_all(&io, data, len); }
int tls_flush(void) { return br_sslio_flush(&io); }
int tls_recv(char *buf, int max) { return br_sslio_read(&io, buf, max); }
void tls_close(void) { net_tcp_close(); }
int tls_error(void) { return br_ssl_engine_last_error(&sc.eng); }

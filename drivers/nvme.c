/* NVMe: identify only (admin queue). No I/O queues, so it cannot touch data. */
#include "../include/types.h"
#include "../include/io.h"
#include "../include/serial.h"
#include "../include/pci.h"
#include "../include/nvme.h"

#define REG_CAP  0x00
#define REG_CC   0x14
#define REG_CSTS 0x1C
#define REG_AQA  0x24
#define REG_ASQ  0x28
#define REG_ACQ  0x30
#define DEPTH    4

static uint32_t g_sq[DEPTH][16] __attribute__((aligned(4096)));
static volatile uint32_t g_cq[DEPTH][4] __attribute__((aligned(4096)));
static uint8_t g_data[4096] __attribute__((aligned(4096)));
static volatile uint8_t *g_regs;
static uint32_t g_tail, g_head, g_phase, g_stride;
static char g_report[160] = "no NVMe controller\n";

static uint32_t rd(uint32_t o) { return *(volatile uint32_t *)(g_regs + o); }
static void wr(uint32_t o, uint32_t v) { *(volatile uint32_t *)(g_regs + o) = v; }

static void delay_ms(uint32_t ms)
{
    for (uint32_t i = 0; i < ms * 1000u; i++)
        outb(0, 0x80);                       /* about 1 us each */
}

static void set_report(const char *a, const char *b)
{
    int n = 0;
    while (*a && n < 158) g_report[n++] = *a++;
    while (*b && n < 158) g_report[n++] = *b++;
    g_report[n++] = '\n';
    g_report[n] = '\0';
    serial_write("[nvme] ");
    serial_write(g_report);
}

static int fail(const char *why) { set_report("NVMe: ", why); return -1; }

static int wait_ready(uint32_t want, uint32_t ms)
{
    while (ms--) {
        if ((rd(REG_CSTS) & 1u) == want)
            return 0;
        delay_ms(1);
    }
    return -1;
}

/* Identify: cns 1 = controller, cns 0 = namespace */
static int identify(uint32_t nsid, uint32_t cns)
{
    uint32_t *c = g_sq[g_tail];
    for (int i = 0; i < 16; i++) c[i] = 0;
    c[0] = 0x06u | (g_tail << 16);
    c[1] = nsid;
    c[6] = (uint32_t)g_data;
    c[10] = cns;
    g_tail = (g_tail + 1) % DEPTH;
    __asm__ volatile("" ::: "memory");
    wr(0x1000, g_tail);                      /* admin SQ doorbell */

    for (uint32_t ms = 0; ms < 2000; ms++) {
        uint32_t st = g_cq[g_head][3];
        if (((st >> 16) & 1u) == g_phase) {
            g_head = (g_head + 1) % DEPTH;
            if (!g_head) g_phase ^= 1u;
            wr(0x1000 + g_stride, g_head);   /* admin CQ doorbell */
            return (st >> 17) ? -1 : 0;
        }
        delay_ms(1);
    }
    return -1;
}

int nvme_init(void)
{
    const pci_device_t *d = 0;
    for (int i = 0; i < pci_count(); i++) {
        const pci_device_t *p = pci_get(i);
        if (p->class_code == 0x01 && p->subclass == 0x08 && p->prog_if == 0x02) {
            d = p;
            break;
        }
    }
    if (!d)
        return fail("unsupported controller type");

    uint32_t base = d->bar[0] & ~0xFu;
    if (((d->bar[0] & 0x6u) == 0x4u && d->bar[1]) || !base ||
        (base >= 0x40000000u && base < 0x80000000u))
        return fail("BAR0 not reachable from this 32-bit kernel");
    g_regs = (volatile uint8_t *)base;
    pci_write(d->bus, d->dev, d->fn, 0x04,
              (pci_read(d->bus, d->dev, d->fn, 0x04) & 0xFFFFu) | 0x6u);

    uint32_t cap_lo = rd(REG_CAP), cap_hi = rd(REG_CAP + 4);
    uint32_t timeout = (((cap_lo >> 24) & 0xFFu) + 1) * 500u;
    g_stride = 4u << (cap_hi & 0xFu);
    if ((cap_hi >> 16) & 0xFu)
        return fail("needs a page size above 4 KB");

    wr(REG_CC, rd(REG_CC) & ~1u);
    if (wait_ready(0, timeout))
        return fail("disable timeout");
    for (int i = 0; i < DEPTH; i++) g_cq[i][3] = 0;
    g_tail = g_head = 0;
    g_phase = 1;
    wr(REG_AQA, ((DEPTH - 1) << 16) | (DEPTH - 1));
    wr(REG_ASQ, (uint32_t)g_sq); wr(REG_ASQ + 4, 0);
    wr(REG_ACQ, (uint32_t)g_cq); wr(REG_ACQ + 4, 0);
    wr(REG_CC, (4u << 20) | (6u << 16) | 1u);    /* entry sizes 16 B / 64 B, enable */
    if (wait_ready(1, timeout))
        return fail("enable timeout");

    if (identify(0, 1))
        return fail("identify controller failed");
    char model[41];
    for (int i = 0; i < 40; i++) model[i] = (char)g_data[24 + i];
    model[40] = '\0';
    for (int i = 39; i >= 0 && model[i] == ' '; i--) model[i] = '\0';

    if (identify(1, 0))
        return fail("identify namespace failed");
    uint64_t blocks = *(uint32_t *)g_data | ((uint64_t)*(uint32_t *)(g_data + 4) << 32);
    uint32_t shift = g_data[128 + (g_data[26] & 0xFu) * 4 + 2];
    if (shift < 9 || shift > 20)
        return fail("unknown block size");
    uint32_t mb = (uint32_t)(blocks >> (20 - shift));

    char num[11];
    int i = 10;
    num[10] = '\0';
    do { num[--i] = (char)('0' + mb % 10); mb /= 10; } while (mb);

    char line[64];
    int n = 0;
    for (const char *s = " size MB: "; *s; s++) line[n++] = *s;
    for (const char *s = num + i; *s; s++) line[n++] = *s;
    line[n] = '\0';
    set_report(model, line);
    return 0;
}

const char *nvme_report(void) { return g_report; }

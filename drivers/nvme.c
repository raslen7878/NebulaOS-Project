/* NVMe: identify and read. There is no write command in this driver. */
#include "dma.h"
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

typedef struct {
    uint32_t (*sq)[16];
    volatile uint32_t (*cq)[4];
    uint32_t id, tail, head, phase;
} queue_t;

static uint32_t g_asq[DEPTH][16] __attribute__((aligned(4096)));
static uint32_t g_isq[DEPTH][16] __attribute__((aligned(4096)));
static volatile uint32_t g_acq[DEPTH][4] __attribute__((aligned(4096)));
static volatile uint32_t g_icq[DEPTH][4] __attribute__((aligned(4096)));
static uint8_t g_data[4096] __attribute__((aligned(4096)));
static queue_t g_admin = { g_asq, g_acq, 0, 0, 0, 1 };
static queue_t g_io    = { g_isq, g_icq, 1, 0, 0, 1 };
static volatile uint8_t *g_regs;
static uint32_t g_stride, g_block;
static uint64_t g_blocks;
static char g_report[640] = "no NVMe controller\n";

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
    while (*a && n < 638) g_report[n++] = *a++;
    while (*b && n < 638) g_report[n++] = *b++;
    g_report[n++] = '\n';
    g_report[n] = '\0';
    serial_write("[nvme] ");
    serial_write(g_report);
}

static void set_report_line(const char *a)       /* adds a second line */
{
    int n = 0;
    while (g_report[n]) n++;
    serial_write("[nvme] ");
    serial_write(a);
    serial_write("\n");
    if (n >= 638)                   /* report full: keep it on serial only */
        return;
    while (*a && n < 638) g_report[n++] = *a++;
    g_report[n++] = '\n';
    g_report[n] = '\0';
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

/* Send one command and wait for its answer. All data goes to g_data. */
static int submit(queue_t *q, uint8_t op, uint32_t nsid, uint32_t prp,
                  uint32_t cdw10, uint32_t cdw11, uint32_t cdw12)
{
    uint32_t *c = q->sq[q->tail];
    for (int i = 0; i < 16; i++) c[i] = 0;
    c[0] = op | (q->tail << 16);
    c[1] = nsid;
    c[6] = prp;
    c[10] = cdw10;
    c[11] = cdw11;
    c[12] = cdw12;
    q->tail = (q->tail + 1) % DEPTH;
    __asm__ volatile("" ::: "memory");
    wr(0x1000 + 2 * q->id * g_stride, q->tail);          /* SQ doorbell */

    for (uint32_t ms = 0; ms < 2000; ms++) {
        uint32_t st = q->cq[q->head][3];
        if (((st >> 16) & 1u) == q->phase) {
            q->head = (q->head + 1) % DEPTH;
            if (!q->head) q->phase ^= 1u;
            wr(0x1000 + (2 * q->id + 1) * g_stride, q->head);  /* CQ doorbell */
            return (st >> 17) ? -1 : 0;
        }
        delay_ms(1);
    }
    return -1;
}

static int identify(uint32_t nsid, uint32_t cns)
{
    return submit(&g_admin, 0x06, nsid, dma32(g_data), cns, 0, 0);
}

/* One block into g_data */
static int nvme_read_block(uint64_t lba)
{
    if (!g_block || lba >= g_blocks)
        return -1;
    return submit(&g_io, 0x02, 1, dma32(g_data),
                  (uint32_t)lba, (uint32_t)(lba >> 32), 0);
}

static int io_queue_create(void)
{
    /* one I/O queue pair: set count, then CQ before SQ */
    if (submit(&g_admin, 0x09, 0, 0, 0x07, 0, 0) ||
        submit(&g_admin, 0x05, 0, dma32(g_icq), ((DEPTH - 1) << 16) | 1, 1, 0) ||
        submit(&g_admin, 0x01, 0, dma32(g_isq), ((DEPTH - 1) << 16) | 1, (1u << 16) | 1, 0))
        return -1;
    return 0;
}

static void add_num(char *o, int *n, uint32_t v)
{
    char t[11];
    int i = 10;
    t[10] = '\0';
    do { t[--i] = (char)('0' + v % 10); v /= 10; } while (v);
    while (t[i]) o[(*n)++] = t[i++];
}

static void add_part(uint32_t number, uint64_t first, uint64_t count)
{
    char line[64];
    int n = 0;
    for (const char *s = "partition "; *s; s++) line[n++] = *s;
    add_num(line, &n, number);
    for (const char *s = ": start "; *s; s++) line[n++] = *s;
    add_num(line, &n, (uint32_t)first);                /* shown as 32 bit */
    for (const char *s = ", MB "; *s; s++) line[n++] = *s;
    uint32_t shift = 9;
    while ((1u << shift) < g_block) shift++;
    add_num(line, &n, (uint32_t)(count >> (20 - shift)));
    line[n] = '\0';
    set_report_line(line);
}

static uint32_t le32(const uint8_t *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t le64(const uint8_t *p)
{
    return le32(p) | ((uint64_t)le32(p + 4) << 32);
}

/* g_data holds sector 0 on entry */
static void show_partitions(void)
{
    uint8_t mbr[64];
    uint32_t found = 0;

    if (g_data[510] != 0x55 || g_data[511] != 0xAA) {
        set_report_line("no partition table");
        return;
    }
    for (int i = 0; i < 64; i++) mbr[i] = g_data[446 + i];

    if (mbr[4] != 0xEE) {                              /* plain MBR */
        for (int i = 0; i < 4; i++) {
            const uint8_t *e = mbr + i * 16;
            if (e[4] && le32(e + 12)) {
                add_part(i + 1, le32(e + 8), le32(e + 12));
                found++;
            }
        }
    } else {                                           /* GPT */
        if (nvme_read_block(1) || le32(g_data) != 0x20494645u ||
            le32(g_data + 4) != 0x54524150u) {
            set_report_line("GPT header not readable");
            return;
        }
        uint64_t table = le64(g_data + 72), cached = 0;
        uint32_t total = le32(g_data + 80), size = le32(g_data + 84);
        if (size < 128 || size > g_block || g_block % size || total > 128) {
            set_report_line("unsupported GPT layout");
            return;
        }
        uint32_t per = g_block / size;
        for (uint32_t i = 0; i < total && found < 8; i++) {
            uint64_t lba = table + i / per;
            if (lba != cached) {
                if (nvme_read_block(lba)) {
                    set_report_line("GPT read failed");
                    return;
                }
                cached = lba;
            }
            const uint8_t *e = g_data + (i % per) * size;
            if (le64(e) || le64(e + 8)) {              /* type GUID not empty */
                add_part(i + 1, le64(e + 32), le64(e + 40) - le64(e + 32) + 1);
                found++;
            }
        }
    }
    if (!found)
        set_report_line("no partitions");
}

static void show_sector0(void)
{
    static const char hex[] = "0123456789abcdef";
    char line[120];
    int n = 0, len = 0;

    if (io_queue_create() || nvme_read_block(0)) {
        set_report_line("sector 0: read failed");
        return;
    }
    for (const char *s = "sector 0: "; *s; s++) line[n++] = *s;
    for (len = 0; len < 16; len++) {
        line[n++] = hex[g_data[len] >> 4];
        line[n++] = hex[g_data[len] & 15];
        line[n++] = ' ';
    }
    for (const char *s = (g_data[510] == 0x55 && g_data[511] == 0xAA)
                         ? "| boot signature: yes" : "| boot signature: no"; *s; s++)
        line[n++] = *s;
    line[n] = '\0';
    set_report_line(line);
    show_partitions();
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
    g_regs = (volatile uint8_t *)(uintptr_t)base;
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
    for (int i = 0; i < DEPTH; i++) g_acq[i][3] = g_icq[i][3] = 0;
    g_admin.tail = g_admin.head = g_io.tail = g_io.head = 0;
    g_admin.phase = g_io.phase = 1;
    wr(REG_AQA, ((DEPTH - 1) << 16) | (DEPTH - 1));
    wr(REG_ASQ, dma32(g_asq)); wr(REG_ASQ + 4, 0);
    wr(REG_ACQ, dma32(g_acq)); wr(REG_ACQ + 4, 0);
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
    g_blocks = blocks;
    g_block = shift <= 12 ? 1u << shift : 0;     /* one page at most */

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
    show_sector0();
    return 0;
}

const char *nvme_report(void) { return g_report; }

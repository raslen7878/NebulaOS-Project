/*
 *  NebulaOS AHCI (SATA) driver - polling (no interrupts).
 *
 *  Finds AHCI controllers on PCI, hands them over from the BIOS, starts every
 *  port that has a SATA disk, identifies it and reads sectors with READ DMA EXT.
 *  Writes are refused unless they fall inside the window given to
 *  ahci_allow_writes() (the NEBULA partition), so a file system bug cannot
 *  reach the rest of the disk.
 */

#include "../../include/disk/ahci.h"
#include "../../include/io.h"
#include "../../include/serial.h"
#include "../../include/string.h"
#include "../../include/types.h"
#include <stdint.h>
#include <stddef.h>

#define AHCI_MAX_DISKS   4u
#define AHCI_BOUNCE_SECS 128u

/* HBA registers */
#define HBA_CAP   0x00u
#define HBA_GHC   0x04u
#define HBA_IS    0x08u
#define HBA_PI    0x0Cu
#define HBA_CAP2  0x24u
#define HBA_BOHC  0x28u
#define GHC_AE    (1u << 31)

/* port registers (offset from 0x100 + 0x80 * port) */
#define PX_CLB    0x00u
#define PX_CLBU   0x04u
#define PX_FB     0x08u
#define PX_FBU    0x0Cu
#define PX_IS     0x10u
#define PX_IE     0x14u
#define PX_CMD    0x18u
#define PX_TFD    0x20u
#define PX_SIG    0x24u
#define PX_SSTS   0x28u
#define PX_SERR   0x30u
#define PX_SACT   0x34u
#define PX_CI     0x38u

#define CMD_ST    (1u << 0)
#define CMD_SUD   (1u << 1)
#define CMD_POD   (1u << 2)
#define CMD_FRE   (1u << 4)
#define CMD_FR    (1u << 14)
#define CMD_CR    (1u << 15)
#define TFD_ERR   (1u << 0)
#define TFD_DRQ   (1u << 3)
#define TFD_BSY   (1u << 7)
#define TFD_DF    (1u << 5)
#define IS_TFES   (1u << 30)

#define SIG_SATA  0x00000101u

#define RD(addr)      (*(volatile uint32_t *)(uintptr_t)(addr))
#define WR(addr, v)   (*(volatile uint32_t *)(uintptr_t)(addr) = (v))

typedef struct {
    uint32_t hba;                 /* ABAR */
    uint32_t port;                /* port base address */
    ata_drive_info_t info;
} ahci_disk_t;

static ahci_disk_t g_disk[AHCI_MAX_DISKS];
static int g_count;
static int g_win_disk = -1;          /* the only writable range */
static uint32_t g_win_first, g_win_count;
static char g_rep[1536];
static uint32_t g_rep_len;

/* DMA memory (the kernel is identity mapped, so virtual == physical) */
static uint8_t g_clb[AHCI_MAX_DISKS][1024]  __attribute__((aligned(1024)));
static uint8_t g_fis[AHCI_MAX_DISKS][256]   __attribute__((aligned(256)));
static uint8_t g_ctba[AHCI_MAX_DISKS][256]  __attribute__((aligned(128)));
static uint8_t g_bounce[512u * AHCI_BOUNCE_SECS] __attribute__((aligned(4096)));

/* ---------------- small helpers ---------------- */
static void rep_add(const char *s)
{
    serial_write(s);
    while (*s && g_rep_len + 1u < sizeof(g_rep))
        g_rep[g_rep_len++] = *s++;
    g_rep[g_rep_len] = '\0';
}

static void rep_hex(uint32_t v, int digits)
{
    char b[9];
    int i;
    for (i = 0; i < digits; i++)
        b[i] = "0123456789ABCDEF"[(v >> (4 * (digits - 1 - i))) & 0xFu];
    b[digits] = '\0';
    rep_add(b);
}

static void rep_dec(uint32_t v)
{
    char b[12];
    int n = 0, i;
    char o[12];
    if (v == 0) { rep_add("0"); return; }
    while (v) { b[n++] = (char)('0' + v % 10u); v /= 10u; }
    for (i = 0; i < n; i++) o[i] = b[n - 1 - i];
    o[n] = '\0';
    rep_add(o);
}

static void udelay(uint32_t us)
{
    while (us--)
        (void)inb(0x80);          /* ~1 us per ISA bus cycle on real hardware */
}

/* wait until (reg & mask) == want, up to ms milliseconds */
static int wait_reg(uint32_t addr, uint32_t mask, uint32_t want, uint32_t ms)
{
    uint32_t i;
    for (i = 0; i < ms * 10u; i++) {
        if ((RD(addr) & mask) == want)
            return 0;
        udelay(100);
    }
    return (RD(addr) & mask) == want ? 0 : -1;
}

/* ---------------- PCI ---------------- */
static uint32_t pci_r32(uint32_t b, uint32_t d, uint32_t f, uint32_t off)
{
    outl(0x80000000u | (b << 16) | (d << 11) | (f << 8) | (off & 0xFCu), 0xCF8);
    return inl(0xCFC);
}

static void pci_w32(uint32_t b, uint32_t d, uint32_t f, uint32_t off, uint32_t v)
{
    outl(0x80000000u | (b << 16) | (d << 11) | (f << 8) | (off & 0xFCu), 0xCF8);
    outl(v, 0xCFC);
}

/* ---------------- port handling ---------------- */
static int port_stop(uint32_t p)
{
    uint32_t cmd = RD(p + PX_CMD);
    if (cmd & (CMD_ST | CMD_FRE | CMD_CR | CMD_FR)) {
        WR(p + PX_CMD, cmd & ~(CMD_ST | CMD_FRE));
        if (wait_reg(p + PX_CMD, CMD_CR | CMD_FR, 0, 500) != 0)
            return -1;
    }
    return 0;
}

static void port_start(uint32_t p)
{
    WR(p + PX_SERR, 0xFFFFFFFFu);
    WR(p + PX_IS, 0xFFFFFFFFu);
    WR(p + PX_CMD, RD(p + PX_CMD) | CMD_FRE);
    WR(p + PX_CMD, RD(p + PX_CMD) | CMD_ST);
}

static int port_setup(int idx, uint32_t p)
{
    if (port_stop(p) != 0)
        return -1;
    memset(g_clb[idx], 0, sizeof(g_clb[idx]));
    memset(g_fis[idx], 0, sizeof(g_fis[idx]));
    memset(g_ctba[idx], 0, sizeof(g_ctba[idx]));
    WR(p + PX_CLB,  (uint32_t)(uintptr_t)g_clb[idx]);
    WR(p + PX_CLBU, 0);
    WR(p + PX_FB,   (uint32_t)(uintptr_t)g_fis[idx]);
    WR(p + PX_FBU,  0);
    WR(p + PX_IE, 0);                         /* polling only */
    WR(p + PX_CMD, RD(p + PX_CMD) | CMD_POD | CMD_SUD);
    port_start(p);
    return 0;
}

/* one command in slot 0, data through the bounce buffer */
static int port_cmd(int idx, uint32_t p, uint8_t cmd, uint32_t lba, uint32_t count, uint32_t bytes)
{
    int is_write = cmd == 0x35u;
    uint32_t limit = (cmd == 0x35u || cmd == 0xEAu) ? 300000u : 50000u;
    uint8_t *t = g_ctba[idx];
    volatile uint32_t *hdr = (volatile uint32_t *)(uintptr_t)g_clb[idx];
    uint32_t prd;
    uint32_t i;

    if (wait_reg(p + PX_TFD, TFD_BSY | TFD_DRQ, 0, 1000) != 0)
        return -1;

    memset(t, 0, 256);
    t[0] = 0x27;                              /* register host-to-device FIS */
    t[1] = 0x80;                              /* command bit */
    t[2] = cmd;
    t[4] = (uint8_t)lba;
    t[5] = (uint8_t)(lba >> 8);
    t[6] = (uint8_t)(lba >> 16);
    t[7] = (cmd == 0xECu) ? 0x00u : 0x40u;    /* LBA mode */
    t[8] = (uint8_t)(lba >> 24);              /* LBA 31:24, 47:32 stay 0 */
    t[12] = (uint8_t)count;
    t[13] = (uint8_t)(count >> 8);

    prd = 0x80;
    *(uint32_t *)(void *)(t + prd + 0)  = (uint32_t)(uintptr_t)g_bounce;
    *(uint32_t *)(void *)(t + prd + 4)  = 0;
    *(uint32_t *)(void *)(t + prd + 8)  = 0;
    *(uint32_t *)(void *)(t + prd + 12) = bytes - 1u;

    /* 5 dwords of FIS, a PRD entry when there is data, bit 6 = write */
    hdr[0] = 5u | (is_write ? (1u << 6) : 0u) | (bytes ? (1u << 16) : 0u);
    hdr[1] = 0;
    hdr[2] = (uint32_t)(uintptr_t)t;
    hdr[3] = 0;

    if (!is_write && bytes)
        memset(g_bounce, 0, bytes);
    __sync_synchronize();
    WR(p + PX_IS, 0xFFFFFFFFu);
    WR(p + PX_CI, 1u);

    for (i = 0; i < limit; i++) {             /* ~5 s, ~30 s for writes */
        if ((RD(p + PX_CI) & 1u) == 0)
            break;
        if (RD(p + PX_IS) & IS_TFES)
            break;
        udelay(100);
    }
    __sync_synchronize();

    if ((RD(p + PX_CI) & 1u) || (RD(p + PX_IS) & IS_TFES) ||
        (RD(p + PX_TFD) & (TFD_ERR | TFD_DF))) {
        /* recover: restart the port so the next command starts clean */
        (void)port_stop(p);
        port_start(p);
        return -1;
    }
    return 0;
}

static int identify_disk(int idx, uint32_t p, ata_drive_info_t *info)
{
    uint16_t *w = (uint16_t *)(void *)g_bounce;
    uint64_t sectors;
    uint32_t logical_words;
    int i;

    if (port_cmd(idx, p, 0xECu, 0, 0, 512u) != 0)
        return -1;

    if (w[83] & (1u << 10))
        sectors = (uint64_t)w[100] | ((uint64_t)w[101] << 16) |
                  ((uint64_t)w[102] << 32) | ((uint64_t)w[103] << 48);
    else
        sectors = (uint64_t)w[60] | ((uint64_t)w[61] << 16);
    if (sectors > 0xFFFFFFFFull)
        sectors = 0xFFFFFFFFull;              /* the ATA API uses 32-bit LBAs: first 2 TB */

    logical_words = 256;
    if ((w[106] & 0xC000u) == 0x4000u && (w[106] & (1u << 12)))
        logical_words = (uint32_t)w[117] | ((uint32_t)w[118] << 16);
    if (logical_words != 256u)
        return -2;                            /* 4Kn disks are not supported */

    memset(info, 0, sizeof(*info));
    info->present = true;
    info->sectors = (uint32_t)sectors;
    info->sector_size = 512;
    info->size_mb = (uint32_t)(sectors / 2048u);
    for (i = 0; i < 20; i++) {
        info->model[i * 2]     = (char)(w[27 + i] >> 8);
        info->model[i * 2 + 1] = (char)(w[27 + i] & 0xFFu);
    }
    info->model[40] = '\0';
    for (i = 39; i >= 0 && info->model[i] == ' '; i--)
        info->model[i] = '\0';
    return 0;
}

/* ---------------- controller ---------------- */
static void init_controller(uint32_t abar)
{
    uint32_t cap = RD(abar + HBA_CAP);
    uint32_t pi, n;

    /* BIOS/OS handoff */
    if ((RD(abar + HBA_CAP2) & 1u) && (RD(abar + HBA_BOHC) & 1u)) {
        WR(abar + HBA_BOHC, RD(abar + HBA_BOHC) | 2u);
        (void)wait_reg(abar + HBA_BOHC, 1u, 0, 2000);
    }
    WR(abar + HBA_GHC, RD(abar + HBA_GHC) | GHC_AE);
    WR(abar + HBA_IS, 0xFFFFFFFFu);

    pi = RD(abar + HBA_PI);
    rep_add("  ports implemented: 0x"); rep_hex(pi, 8); rep_add("\n");

    for (n = 0; n < 32u && n < ((cap & 0x1Fu) + 1u); n++) {
        uint32_t p, ssts, det, ipm;
        ata_drive_info_t info;
        int idx, r;

        if (!(pi & (1u << n)))
            continue;
        p = abar + 0x100u + 0x80u * n;
        ssts = RD(p + PX_SSTS);
        det = ssts & 0xFu;
        ipm = (ssts >> 8) & 0xFu;
        rep_add("  port "); rep_dec(n);
        rep_add(": det="); rep_dec(det); rep_add(" ipm="); rep_dec(ipm);
        if (det != 3u) { rep_add(" (no device)\n"); continue; }
        if (g_count >= (int)AHCI_MAX_DISKS) { rep_add(" (too many disks)\n"); continue; }

        idx = g_count;
        if (port_setup(idx, p) != 0) { rep_add(" port will not stop\n"); continue; }

        /* wait for the device signature / ready */
        (void)wait_reg(p + PX_TFD, TFD_BSY | TFD_DRQ, 0, 2000);
        rep_add(" sig=0x"); rep_hex(RD(p + PX_SIG), 8);
        if (RD(p + PX_SIG) != SIG_SATA) {
            rep_add(" (not a SATA disk)\n");
            (void)port_stop(p);
            continue;
        }
        r = identify_disk(idx, p, &info);
        if (r != 0) {
            rep_add(r == -2 ? " 4K-sector disk, not supported\n" : " IDENTIFY failed\n");
            (void)port_stop(p);
            continue;
        }
        g_disk[idx].hba = abar;
        g_disk[idx].port = p;
        g_disk[idx].info = info;
        g_count++;
        rep_add(" disk: "); rep_add(info.model);
        rep_add(", "); rep_dec(info.size_mb); rep_add(" MB\n");
    }
}

int ahci_init(void)
{
    uint32_t bus, dev, fn;

    g_count = 0;
    g_rep_len = 0;
    g_rep[0] = '\0';

    for (bus = 0; bus < 256u; bus++) {
        for (dev = 0; dev < 32u; dev++) {
            uint32_t nfn = 1;
            for (fn = 0; fn < nfn; fn++) {
                uint32_t id = pci_r32(bus, dev, fn, 0x00);
                uint32_t cls, hdr, cmd, bar5;
                if ((id & 0xFFFFu) == 0xFFFFu) {
                    if (fn == 0) break;
                    continue;
                }
                if (fn == 0) {
                    hdr = (pci_r32(bus, dev, 0, 0x0C) >> 16) & 0xFFu;
                    if (hdr & 0x80u) nfn = 8;
                }
                cls = pci_r32(bus, dev, fn, 0x08) >> 8;     /* class:sub:progif */
                if ((cls >> 16) != 0x01u)
                    continue;                                /* not mass storage */
                rep_add("PCI "); rep_hex(bus, 2); rep_add(":"); rep_hex(dev, 2);
                rep_add("."); rep_hex(fn, 1);
                rep_add(" id="); rep_hex(id & 0xFFFFu, 4); rep_add(":"); rep_hex(id >> 16, 4);
                rep_add(" class="); rep_hex(cls, 6);
                if (cls != 0x010601u) {
                    if ((cls >> 8) == 0x0106u) rep_add(" SATA, not AHCI mode\n");
                    else if ((cls >> 8) == 0x0108u) rep_add(" NVMe (no driver yet)\n");
                    else if ((cls >> 8) == 0x0104u) rep_add(" RAID mode (set the BIOS to AHCI)\n");
                    else rep_add("\n");
                    continue;
                }
                bar5 = pci_r32(bus, dev, fn, 0x24);
                if ((bar5 & 1u) || (bar5 & ~0xFu) == 0) {
                    rep_add(" AHCI with no usable BAR5\n");
                    continue;
                }
                rep_add(" AHCI\n");
                cmd = pci_r32(bus, dev, fn, 0x04) & 0xFFFFu;   /* keep the RW1C status bits at 0 */
                pci_w32(bus, dev, fn, 0x04, cmd | 0x6u);        /* memory space + bus master */
                init_controller(bar5 & ~0xFu);
            }
        }
    }
    if (g_count == 0)
        rep_add("no SATA disk found through AHCI\n");
    return g_count;
}

int ahci_disk_count(void) { return g_count; }

int ahci_disk_info(int index, ata_drive_info_t *info)
{
    if (index < 0 || index >= g_count || !info)
        return -1;
    *info = g_disk[index].info;
    return 0;
}

int ahci_read(int index, uint32_t lba, uint32_t count, uint8_t *buffer)
{
    ahci_disk_t *d;
    if (index < 0 || index >= g_count || !buffer || count == 0 || count > AHCI_BOUNCE_SECS)
        return -1;
    d = &g_disk[index];
    if (lba >= d->info.sectors || count > d->info.sectors - lba)
        return -1;
    if (port_cmd(index, d->port, 0x25u, lba, count, count * 512u) != 0)
        return -1;
    memcpy(buffer, g_bounce, (size_t)count * 512u);
    return 0;
}

void ahci_allow_writes(int index, uint32_t first, uint32_t count)
{
    g_win_disk = index;
    g_win_first = first;
    g_win_count = count;
}

int ahci_write(int index, uint32_t lba, uint32_t count, const uint8_t *buffer)
{
    ahci_disk_t *d;
    if (index < 0 || index >= g_count || !buffer || count == 0 || count > AHCI_BOUNCE_SECS)
        return -1;
    d = &g_disk[index];
    if (lba >= d->info.sectors || count > d->info.sectors - lba)
        return -1;
    if (index != g_win_disk || lba < g_win_first ||
        lba - g_win_first >= g_win_count ||
        count > g_win_count - (lba - g_win_first)) {
        serial_write_line("[ahci] write outside the NEBULA partition refused");
        return -1;
    }
    memcpy(g_bounce, buffer, (size_t)count * 512u);
    if (port_cmd(index, d->port, 0x35u, lba, count, count * 512u) != 0)  /* WRITE DMA EXT */
        return -1;
    return port_cmd(index, d->port, 0xEAu, 0, 0, 0);                     /* FLUSH CACHE EXT */
}

const char *ahci_report(void) { return g_rep; }

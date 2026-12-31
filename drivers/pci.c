/* PCI enumeration (config mechanism #1). Scan only: it never writes to devices. */
#include "../include/pci.h"
#include "../include/io.h"
#include "../include/serial.h"
#include "../include/hda.h"
#include "../include/nvme.h"
#include "../include/xhci.h"
#include "../include/disk/ahci.h"

static pci_device_t devices[PCI_MAX_DEVICES];
static int count;

static uint32_t pci_addr(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off)
{
    return 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) |
           ((uint32_t)fn << 8) | (off & 0xFCu);
}

uint32_t pci_read(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off)
{
    outl(pci_addr(bus, dev, fn, off), 0xCF8);
    return inl(0xCFC);
}

void pci_write(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint32_t val)
{
    outl(pci_addr(bus, dev, fn, off), 0xCF8);
    outl(val, 0xCFC);
}

static void pci_add(uint8_t bus, uint8_t dev, uint8_t fn, uint32_t id)
{
    if (count >= PCI_MAX_DEVICES) {
        serial_write("[pci] table full\n");
        return;
    }
    pci_device_t *d = &devices[count++];
    uint32_t cls = pci_read(bus, dev, fn, 0x08);

    d->bus = bus; d->dev = dev; d->fn = fn;
    d->vendor_id  = id & 0xFFFF;
    d->device_id  = id >> 16;
    d->class_code = cls >> 24;
    d->subclass   = (cls >> 16) & 0xFF;
    d->prog_if    = (cls >> 8) & 0xFF;
    d->header_type = (pci_read(bus, dev, fn, 0x0C) >> 16) & 0x7F;

    /* Normal devices have 6 BARs, bridges 2 */
    int bars = d->header_type == 0 ? 6 : d->header_type == 1 ? 2 : 0;
    for (int i = 0; i < 6; i++)
        d->bar[i] = i < bars ? pci_read(bus, dev, fn, 0x10 + i * 4) : 0;
}

void pci_scan(void)
{
    count = 0;
    for (int bus = 0; bus < 256; bus++)
        for (int dev = 0; dev < 32; dev++) {
            uint32_t id = pci_read(bus, dev, 0, 0x00);
            if ((id & 0xFFFF) == 0xFFFF)
                continue;
            int multi = pci_read(bus, dev, 0, 0x0C) & 0x00800000u;
            pci_add(bus, dev, 0, id);
            for (int fn = 1; multi && fn < 8; fn++) {
                id = pci_read(bus, dev, fn, 0x00);
                if ((id & 0xFFFF) != 0xFFFF)
                    pci_add(bus, dev, fn, id);
            }
        }
}

int pci_count(void) { return count; }

const pci_device_t *pci_get(int index)
{
    return (index >= 0 && index < count) ? &devices[index] : 0;
}

void pci_dump(void)
{
    for (int i = 0; i < count; i++) {
        const pci_device_t *d = &devices[i];
        serial_write("[pci] bdf=");
        serial_write_hex(((uint32_t)d->bus << 8) | (d->dev << 3) | d->fn);
        serial_write(" id=");
        serial_write_hex(((uint32_t)d->vendor_id << 16) | d->device_id);
        serial_write(" class=");
        serial_write_hex(((uint32_t)d->class_code << 16) |
                         (d->subclass << 8) | d->prog_if);
        serial_write("\n");
    }
}

/* ---- Matching: one line per driver ---- */
typedef struct {
    uint8_t class_code, subclass;
    const char *name;
    int (*init)(void);          /* 0 = ok */
} pci_driver_t;

static const pci_driver_t drivers[] = {
    { 0x0C, 0x03, "usb", xhci_probe }, /* handles EHCI and xHCI itself */
    { 0x04, 0x03, "hda", hda_init },
    { 0x01, 0x08, "nvme", nvme_init },
};

/* 0 = no device, 1 = ok, 2 = init failed */
static uint8_t state[sizeof(drivers) / sizeof(drivers[0])];

void pci_match(void)
{
    for (unsigned n = 0; n < sizeof(drivers) / sizeof(drivers[0]); n++) {
        const pci_driver_t *drv = &drivers[n];
        int i = 0;
        while (i < count && (devices[i].class_code != drv->class_code ||
                             devices[i].subclass != drv->subclass))
            i++;

        serial_write("[match] ");
        serial_write(drv->name);
        if (i == count) {
            serial_write(": no device, skipped\n");
            continue;
        }
        serial_write(": probing\n");
        int rc = drv->init();               /* called once, even with 2 cards */
        state[n] = rc ? 2 : 1;
        serial_write("[match] ");
        serial_write(drv->name);
        serial_write(rc ? ": init failed, boot continues\n" : ": ok\n");
    }
}

/* ---- Text report for the lspci command ---- */
static char report[4096];
static unsigned rlen;

static void put(const char *s)
{
    while (*s && rlen < sizeof(report) - 1)
        report[rlen++] = *s++;
    report[rlen] = '\0';
}

static void put_hex(uint32_t v, int digits)
{
    char c[2] = { 0, 0 };
    while (digits--) {
        c[0] = "0123456789abcdef"[(v >> (digits * 4)) & 0xF];
        put(c);
    }
}

/* Status of this device itself, not of its whole class */
static const char *device_status(const pci_device_t *d, uint8_t st)
{
    if (d->class_code == 0x04) {        /* HD Audio drives one card only */
        int bdf = (d->bus << 8) | (d->dev << 3) | d->fn;
        if (hda_claimed_bdf() == bdf)
            return "ok";
        return hda_claimed_bdf() < 0 ? "failed" : "not used";
    }
    if (d->class_code == 0x01) {        /* NVMe drives one controller only */
        for (int i = 0; i < count; i++) {
            const pci_device_t *p = &devices[i];
            if (p->class_code == 0x01 && p->subclass == 0x08 && p->prog_if == 0x02)
                return p != d ? "not used" : st == 1 ? "ok" : "failed";
        }
        return "not supported";
    }
    if (d->prog_if == 0x30)             /* xHCI */
        return st == 1 ? "ok" : "failed";
    if (d->prog_if == 0x20)             /* EHCI: the driver only reads its ports */
        return "ports only";
    return "not supported";
}

const char *pci_report(void)
{
    rlen = 0;
    report[0] = '\0';
    put("bus:dev.fn vendor:device class driver\n");
    for (int i = 0; i < count; i++) {
        const pci_device_t *d = &devices[i];
        put_hex(d->bus, 2); put(":"); put_hex(d->dev, 2); put("."); put_hex(d->fn, 1);
        put(" "); put_hex(d->vendor_id, 4); put(":"); put_hex(d->device_id, 4);
        put(" "); put_hex(d->class_code, 2); put_hex(d->subclass, 2);

        unsigned n, total = sizeof(drivers) / sizeof(drivers[0]);
        for (n = 0; n < total; n++)
            if (d->class_code == drivers[n].class_code && d->subclass == drivers[n].subclass)
                break;
        /* AHCI is started earlier by ata.c, so only report it here */
        if (d->class_code == 0x01 && d->subclass == 0x06 && d->prog_if == 0x01) {
            put(ahci_disk_count() > 0 ? " ahci ok\n" : " ahci no disk\n");
            continue;
        }
        if (n == total) {
            put(" -\n");                    /* not in the match table */
            continue;
        }
        put(" "); put(drivers[n].name); put(" "); put(device_status(d, state[n]));
        put("\n");
    }
    return report;
}

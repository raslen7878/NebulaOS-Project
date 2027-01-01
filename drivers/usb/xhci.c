/* Read-only PCI and xHCI capability discovery for the first USB host stage. */

#include "dma.h"
#include "../../include/xhci.h"
#include "../../include/io.h"
#include "../../include/serial.h"
#include "../../include/string.h"
#include "../../include/usb_mouse.h"
#include "../../include/framebuffer.h"

/* log في الذاكرة: يتشاف بأمر "usb" في الشيل */
static char g_log[4096];
static uint32_t g_log_len;
static void xl_str(const char *t)
{
    serial_write(t);
    while (*t && g_log_len < sizeof(g_log) - 1u)
        g_log[g_log_len++] = *t++;
    g_log[g_log_len] = 0;
}
static void xl_line(const char *t) { xl_str(t); xl_str("\n"); }
static void xl_hex(uint32_t v)
{
    static const char h[] = "0123456789ABCDEF";
    char b[11] = "0x";
    int i;
    for (i = 0; i < 8; ++i) b[2 + i] = h[(v >> (28 - 4 * i)) & 15u];
    b[10] = 0;
    xl_str(b);
}
static void xl_dec(uint32_t v)
{
    char b[12];
    int i = 11;
    b[i] = 0;
    do { b[--i] = (char)('0' + v % 10u); v /= 10u; } while (v);
    xl_str(&b[i]);
}
#define serial_write_line xl_line
#define serial_write xl_str
#define serial_write_hex xl_hex
#define serial_write_dec xl_dec
const char *xhci_get_log(void);

void kbd_inject_char(char c);        /* keyboard.c */
void mouse_apply_usb_packet(void);   /* mouse.c */

#define PCI_CONFIG_ADDRESS 0xCF8u
#define PCI_CONFIG_DATA    0xCFCu
#define PCI_CLASS_USB      0x0Cu
#define PCI_SUBCLASS_USB   0x03u
#define PCI_IF_EHCI        0x20u
#define PCI_IF_XHCI        0x30u
#define PCI_COMMAND_MEMORY 0x0002u

typedef struct {
    uint8_t bus;
    uint8_t device;
    uint8_t function;
    uint16_t vendor;
    uint16_t product;
    uintptr_t bar;
    uint16_t version;
    uint8_t max_ports;
    uint8_t max_slots;
} xhci_info_t;

static xhci_info_t g_xhci;
static int g_xhci_found;
static int xhci_start(uintptr_t base);

static uint32_t pci_read32(uint8_t bus, uint8_t device, uint8_t function,
                           uint8_t offset)
{
    uint32_t address = 0x80000000u |
        ((uint32_t)bus << 16) | ((uint32_t)device << 11) |
        ((uint32_t)function << 8) | (offset & 0xFCu);
    outl(address, PCI_CONFIG_ADDRESS);
    return inl(PCI_CONFIG_DATA);
}

static uint16_t pci_read16(uint8_t bus, uint8_t device, uint8_t function,
                           uint8_t offset)
{
    uint32_t value = pci_read32(bus, device, function, offset);
    return (uint16_t)(value >> ((offset & 2u) * 8u));
}

static void pci_location(uint8_t bus, uint8_t device, uint8_t function)
{
    serial_write(" [");
    serial_write_hex(bus);
    serial_write(":");
    serial_write_hex(device);
    serial_write(":");
    serial_write_hex(function);
    serial_write("] ");
}

static int pci_mmio_bar(uint8_t bus, uint8_t device, uint8_t function,
                       uint32_t *base_out)
{
    uint32_t low, high = 0u;
    if (!(pci_read16(bus, device, function, 0x04u) & PCI_COMMAND_MEMORY))
        return -1;
    low = pci_read32(bus, device, function, 0x10u);
    if (!low || low == 0xFFFFFFFFu || (low & 1u))
        return -1;
    if (((low >> 1) & 3u) == 2u)
        high = pci_read32(bus, device, function, 0x14u);
    if (high)
        return -1;
    *base_out = low & ~0x0Fu;
    return *base_out >= 0x10000u ? 0 : -1;
}

static void ehci_read_ports(uint8_t bus, uint8_t device, uint8_t function,
                            uint32_t pci_id)
{
    uintptr_t base;
    uint32_t cap0, hcs, operational, status, port_count, port;
    volatile uint32_t *regs;

    serial_write("[usb] EHCI controller");
    pci_location(bus, device, function);
    serial_write("vendor/device ");
    serial_write_hex(pci_id);
    if (pci_mmio_bar(bus, device, function, &base) != 0) {
        serial_write_line(" MMIO unavailable; controller left untouched");
        return;
    }

    regs = (volatile uint32_t *)base;
    cap0 = regs[0];
    hcs = regs[1];
    if (cap0 == 0u || cap0 == 0xFFFFFFFFu || (cap0 & 0xFFu) < 0x10u) {
        serial_write_line(" invalid capabilities; controller left untouched");
        return;
    }
    operational = cap0 & 0xFFu;
    status = *(volatile uint32_t *)(base + operational + 0x04u);
    port_count = hcs & 0x0Fu;
    if (port_count > 15u)
        port_count = 15u;

    serial_write(" BAR ");
    serial_write_hex(base);
    serial_write(" version ");
    serial_write_hex((cap0 >> 16) & 0xFFFFu);
    serial_write(" ports ");
    serial_write_dec(port_count);
    serial_write(" state ");
    serial_write_line((status & (1u << 12)) ? "halted" : "running");

    for (port = 0u; port < port_count; ++port) {
        uint32_t portsc = *(volatile uint32_t *)(base + operational +
                                                  0x44u + port * 4u);
        if (portsc & 1u) {
            serial_write("[usb] EHCI port ");
            serial_write_dec(port + 1u);
            serial_write(" connected, PORTSC ");
            serial_write_hex(portsc);
            serial_write_line(" (read-only)");
        }
    }
}

static int xhci_read_capabilities(uint8_t bus, uint8_t device,
                                 uint8_t function)
{
    uint16_t command;
    uint32_t bar_low, bar_high = 0u, cap0, hcs1;
    uintptr_t base;
    uint32_t cap_length;
    volatile uint32_t *cap;
    uint32_t id;

    command = pci_read16(bus, device, function, 0x04u);
    if (!(command & PCI_COMMAND_MEMORY)) {
        serial_write_line("[usb] xHCI memory decoding is disabled; leaving controller untouched");
        return -1;
    }

    bar_low = pci_read32(bus, device, function, 0x10u);
    if (!bar_low || bar_low == 0xFFFFFFFFu || (bar_low & 1u)) {
        serial_write_line("[usb] xHCI BAR0 is not a usable MMIO BAR");
        return -1;
    }
    if (((bar_low >> 1) & 3u) == 2u)
        bar_high = pci_read32(bus, device, function, 0x14u);
    if (bar_high) {
        serial_write_line("[usb] xHCI BAR is above the 32-bit address range");
        return -1;
    }
    base = bar_low & ~0x0Fu;
    if (base < 0x10000u) {
        serial_write_line("[usb] xHCI BAR address is invalid");
        return -1;
    }

    /* Kernel physical addresses are directly accessible in this 32-bit build. */
    cap = (volatile uint32_t *)base;
    cap0 = cap[0];
    hcs1 = cap[1];
    cap_length = cap0 & 0xFFu;
    if (cap0 == 0u || cap0 == 0xFFFFFFFFu || cap_length < 0x20u) {
        serial_write_line("[usb] xHCI capability registers are unreadable");
        return -1;
    }

    g_xhci.bus = bus;
    g_xhci.device = device;
    g_xhci.function = function;
    id = pci_read32(bus, device, function, 0x00u);
    g_xhci.vendor = (uint16_t)id;
    g_xhci.product = (uint16_t)(id >> 16);
    g_xhci.bar = base;
    g_xhci.version = (uint16_t)(cap0 >> 16);
    g_xhci.max_slots = (uint8_t)(hcs1 & 0xFFu);
    g_xhci.max_ports = (uint8_t)(hcs1 >> 24);
    g_xhci_found = 1;

    serial_write("[usb] xHCI controller");
    pci_location(bus, device, function);
    serial_write("vendor/device ");
    serial_write_hex(((uint32_t)g_xhci.vendor << 16) | g_xhci.product);
    serial_write(" BAR ");
    serial_write_hex(base);
    serial_write(" version ");
    serial_write_hex(g_xhci.version);
    serial_write(" ports ");
    serial_write_dec(g_xhci.max_ports);
    serial_write(" slots ");
    serial_write_dec(g_xhci.max_slots);
    serial_write_line("");
    if (g_xhci.vendor == 0x8086u && g_xhci.product == 0x1E31u) {
        uint32_t route = pci_read32(bus, device, function, 0xD0u);
        uint32_t route_mask = pci_read32(bus, device, function, 0xD4u);
        serial_write("[usb] Intel USB2 route/mask: ");
        serial_write_hex(route);
        serial_write(" / ");
        serial_write_hex(route_mask);
        serial_write_line(" (read-only)");
    }
    {
        uint32_t port, shown = g_xhci.max_ports;
        if (shown > 64u)
            shown = 64u;
        for (port = 0u; port < shown; ++port) {
            uint32_t portsc = *(volatile uint32_t *)(base + cap_length +
                                                       0x400u + port * 0x10u);
            if (portsc & 1u) {
                serial_write("[usb] xHCI port ");
                serial_write_dec(port + 1u);
                serial_write(" connected, speed ");
                serial_write_dec((portsc >> 10) & 0x0Fu);
                serial_write_line(" (read-only)");
            }
        }
    }
    /*
     * كل xHCI: بعد الـ handoff، الكيبورد والماوس يخدمو بالدرايفر متاعنا.
     */
    {
        uint32_t reg = 0x80000000u | ((uint32_t)bus << 16) |
            ((uint32_t)device << 11) | ((uint32_t)function << 8) | 0x04u;
        outl(reg, PCI_CONFIG_ADDRESS);          /* memory + bus master */
        outl((uint32_t)command | 0x0006u, PCI_CONFIG_DATA);
        if (xhci_start(base) != 0)
            serial_write_line("[xhci] start failed");
    }
    return 0;
}

/* ---------- المرحلة 1: reset + rings + No-Op + port reset ---------- */
#define RING_TRBS 64
typedef struct { uint32_t d[4]; } trb_t;

/* مافماش paging: العنوان في C = العنوان الفيزيائي */
static uint64_t g_dcbaa[256] __attribute__((aligned(4096)));
static trb_t g_cmd_ring[RING_TRBS] __attribute__((aligned(4096)));
static trb_t g_evt_ring[RING_TRBS] __attribute__((aligned(4096)));
static uint32_t g_erst[4] __attribute__((aligned(64)));

static void delay_us(uint32_t us)   /* الـ interrupts مازالت مسكرة */
{
    while (us--)
        (void)inb(0x80);
}

static void wr(uintptr_t addr, uint32_t v) { *(volatile uint32_t *)addr = v; }
static uint32_t rd(uintptr_t addr) { return *(volatile uint32_t *)addr; }

static int wait_bits(uintptr_t addr, uint32_t mask, uint32_t want)
{
    uint32_t i;
    for (i = 0; i < 10000u; ++i) {
        if ((rd(addr) & mask) == want)
            return 0;
        delay_us(100u);
    }
    return -1;
}

/* ---------- المرحلة 2: slot + address + device descriptor ---------- */
static uint8_t g_in_ctx[4096] __attribute__((aligned(4096)));
static uint8_t g_desc[256] __attribute__((aligned(256)));
static uint32_t g_evt_cycle;

#define MAX_DEV 4u
/* وين كل حقل في الـ report (بالـ bits) حسب HID report descriptor */
typedef struct {
    uint8_t ok, has_id, id;
    uint16_t bo, bn;            /* buttons: offset، عدد */
    uint16_t xo, xs, yo, ys, wo, ws;
} hidmap_t;

typedef struct {
    uint32_t slot, dci, mps, kind;       /* kind: 1 keyboard, 2 mouse */
    uint32_t ep0_idx, int_idx, int_cycle;
    uint32_t pending;                    /* عنوان الـ TRB اللي نستناو */
    uint32_t deq;                        /* index متاع الـ TRB الجاي في الـ completion */
    uint32_t port;                       /* رقم الـ port (1-based) */
    hidmap_t map;
    uint8_t last[8];                     /* آخر report متاع keyboard */
} usbdev_t;
static usbdev_t g_dev[MAX_DEV], *d;
static uint32_t g_ndev;
static uint32_t g_stage;       /* bit لكل مرحلة نجحت */
static uint32_t g_draw_tick;
static uint32_t g_last_err, g_err_count;
static uint32_t g_n_ev, g_n_ign, g_n_ok, g_ctxsz;
static uintptr_t g_op;
static void draw_status(void);
#define IDX ((uint32_t)(d - g_dev))
static uint8_t g_out_ctx[MAX_DEV][4096] __attribute__((aligned(4096)));
static trb_t g_ep0_ring[MAX_DEV][RING_TRBS] __attribute__((aligned(4096)));
static trb_t g_int_ring[MAX_DEV][RING_TRBS] __attribute__((aligned(4096)));
#define INT_DEPTH 4u     /* قداش TRB جاهز في نفس الوقت لكل جهاز */
static uint8_t g_report[MAX_DEV][RING_TRBS][64] __attribute__((aligned(4096)));
static uint32_t g_cmd_idx, g_evt_idx;
static uintptr_t g_db, g_rt;

/* يستنى event من نوع معين، ويتعدى على الباقي (port change...) */
static uint32_t g_ev_ptr;   /* عنوان الـ TRB متاع آخر event */

/* event واحد كان موجود: يرجع 1 ويعمر d2 و d3 */
static int next_event(uint32_t *d2, uint32_t *d3)
{
    volatile uint32_t *e = g_evt_ring[g_evt_idx].d;
    if ((e[3] & 1u) != g_evt_cycle)
        return 0;
    *d3 = e[3];
    *d2 = e[2];
    g_ev_ptr = e[0];
    if (++g_evt_idx == RING_TRBS) {
        g_evt_idx = 0u;
        g_evt_cycle ^= 1u;
    }
    wr(g_rt + 0x38u, dma32(&g_evt_ring[g_evt_idx]) | 8u);
    wr(g_rt + 0x3Cu, 0u);                 /* 64-bit كيما Linux */
    return 1;
}

static int wait_event(uint32_t type, uint32_t *control)
{
    uint32_t tries, d2, d3;
    for (tries = 0; tries < 10000u; ++tries) {
        if (!next_event(&d2, &d3)) {
            delay_us(100u);
            continue;
        }
        if (((d3 >> 10) & 0x3Fu) != type)
            continue;
        if (control)
            *control = d3;
        return (int)(d2 >> 24);        /* completion code: 1 = OK */
    }
    return -1;
}

static int command(uint32_t type, uint32_t ptr, uint32_t slot, uint32_t *control)
{
    trb_t *t = &g_cmd_ring[g_cmd_idx++];
    t->d[0] = ptr;
    t->d[1] = 0u;
    t->d[2] = 0u;
    t->d[3] = (slot << 24) | (type << 10) | 1u;
    wr(g_db, 0u);
    return wait_event(33u, control);
}

static uint32_t g_ctl_idx;      /* wIndex للـ control transfer */

static void hid_parse(const uint8_t *p, uint32_t n, hidmap_t *m)
{
    uint32_t i = 0, page = 0, size = 0, count = 0, bitpos = 0;
    uint32_t us[8], nus = 0, umin = 0, umax = 0;

    memset(m, 0, sizeof(*m));
    while (i < n) {
        uint32_t b = p[i], sz = b & 3u, tag = b & 0xFCu, val = 0u, k;
        if (b == 0xFEu) {                       /* long item */
            i += 3u + (i + 1u < n ? p[i + 1u] : 0u);
            continue;
        }
        if (sz == 3u) sz = 4u;
        for (k = 0; k < sz && i + 1u + k < n; ++k)
            val |= (uint32_t)p[i + 1u + k] << (8u * k);
        i += 1u + sz;
        switch (tag) {
        case 0x04: page = val; break;
        case 0x74: size = val; break;
        case 0x94: count = val; break;
        case 0x84: m->has_id = 1u; m->id = (uint8_t)val; bitpos = 8u; break;
        case 0x08: if (nus < 8u) us[nus++] = val; break;
        case 0x18: umin = val; break;
        case 0x28: umax = val; break;
        case 0x80:                              /* Input */
            if (!(val & 1u)) {                  /* data، موش constant */
                for (k = 0; k < count; ++k) {
                    uint32_t u = nus ? us[k < nus ? k : nus - 1u]
                                     : (umax >= umin ? umin + k : 0u);
                    uint32_t off = bitpos + k * size;
                    if (page == 9u && !m->bn) {
                        m->bo = (uint16_t)off;
                        m->bn = (uint16_t)(count > 3u ? 3u : count);
                    } else if (page == 1u && u == 0x30u) {
                        m->xo = (uint16_t)off; m->xs = (uint16_t)size;
                    } else if (page == 1u && u == 0x31u) {
                        m->yo = (uint16_t)off; m->ys = (uint16_t)size;
                    } else if (page == 1u && u == 0x38u) {
                        m->wo = (uint16_t)off; m->ws = (uint16_t)size;
                    }
                }
            }
            bitpos += size * count;
            nus = 0; umin = umax = 0;
            break;
        case 0x90: case 0xB0: case 0xA0:
            nus = 0; umin = umax = 0;
            break;
        }
    }
    m->ok = (m->xs && m->ys && m->xs <= 16u && m->ys <= 16u);
}

static int32_t hid_bits(const uint8_t *r, uint32_t off, uint32_t size)
{
    uint32_t v = 0, i;
    for (i = 0; i < size && i < 32u; ++i)
        v |= (uint32_t)((r[(off + i) >> 3] >> ((off + i) & 7u)) & 1u) << i;
    if (size && size < 32u && (v >> (size - 1u)))     /* signed */
        v |= ~0u << size;
    return (int32_t)v;
}

static void ep0_push(uint32_t d0, uint32_t d1, uint32_t d2, uint32_t d3)
{
    trb_t *t = &g_ep0_ring[IDX][d->ep0_idx++];
    t->d[0] = d0;
    t->d[1] = d1;
    t->d[2] = d2;
    t->d[3] = d3 | 1u;
}

static int control_xfer(uint32_t setup, uint32_t len)   /* len>0: قراية */
{
    ep0_push(setup, (len << 16) | g_ctl_idx, 8u,
             ((len ? 3u : 0u) << 16) | (2u << 10) | (1u << 6));
    if (len)
        ep0_push(dma32(g_desc), 0u, len, (1u << 16) | (3u << 10));
    ep0_push(0u, 0u, 0u, (len ? 0u : 1u << 16) | (4u << 10) | (1u << 5));
    wr(g_db + d->slot * 4u, 1u);
    g_ctl_idx = 0u;
    return wait_event(32u, 0) == 1 ? 0 : -1;
}

static void int_queue(void)    /* نطلبو report جديد من الماوس */
{
    trb_t *t = &g_int_ring[IDX][d->int_idx];
    t->d[0] = dma32(g_report[IDX][d->int_idx]);
    t->d[1] = 0u;
    t->d[2] = d->mps;
    t->d[3] = (1u << 10) | (1u << 5) | (1u << 2) | d->int_cycle;
    if (++d->int_idx == RING_TRBS - 1u) {     /* Link TRB: نرجعو للأول */
        t = &g_int_ring[IDX][d->int_idx];
        t->d[0] = dma32(g_int_ring[IDX]);
        t->d[3] = (6u << 10) | 2u | d->int_cycle;
        d->int_idx = 0u;
        d->int_cycle ^= 1u;
    }
    wr(g_db + d->slot * 4u, d->dci);
}

static int mouse_setup(uint32_t speed, uint32_t ctx)
{
    uint32_t total, i, config, kind = 0u, ep = 0u, mps = 0u, interval = 0u;
    uint32_t *c, dci, iface = 0u, hid_len = 0u;

    if (control_xfer(0x02000680u, sizeof(g_desc) - 1u))   /* config desc */
        return -1;
    total = (uint32_t)g_desc[2] | ((uint32_t)g_desc[3] << 8);
    if (total > sizeof(g_desc) - 1u)
        total = sizeof(g_desc) - 1u;
    config = g_desc[5];
    for (i = 0; i + 7u <= total && g_desc[i]; i += g_desc[i]) {
        if (g_desc[i + 1] == 0x21u && kind == 2u)         /* HID descriptor */
            hid_len = (uint32_t)g_desc[i + 7] | ((uint32_t)g_desc[i + 8] << 8);
        if (g_desc[i + 1] == 4u) {                        /* interface */
            iface = g_desc[i + 2];
            serial_write("[xhci]  iface class/sub/proto ");
            serial_write_dec(g_desc[i + 5]);
            serial_write("/");
            serial_write_dec(g_desc[i + 6]);
            serial_write("/");
            serial_write_dec(g_desc[i + 7]);
            serial_write_line("");
            /* HID: proto 1 = keyboard، 2 ولا 0 = ماوس */
            kind = g_desc[i + 5] == 3u
                       ? (g_desc[i + 7] == 1u ? 1u : 2u) : 0u;
        }
        else if (g_desc[i + 1] == 5u && (kind == 1u || kind == 2u) &&
                 (g_desc[i + 2] & 0x80u) && (g_desc[i + 3] & 3u) == 3u) {
            ep = g_desc[i + 2] & 0x0Fu;
            mps = g_desc[i + 4];
            interval = g_desc[i + 6];
            break;
        }
    }
    if (!ep || !mps || mps > sizeof(g_report[IDX][0])) {
        serial_write("[xhci]  no HID interrupt endpoint, config bytes ");
        serial_write_dec(total);
        serial_write_line("");
        return -1;
    }
    if (control_xfer(0x00000900u | (config << 16), 0u)) { /* set config */
        serial_write_line("[xhci]  set configuration failed");
        return -1;
    }

    if (speed >= 3u) {
        interval = interval ? interval - 1u : 0u;
    } else {
        for (i = 3u; i < 10u && (1u << i) < interval * 8u; ++i)
            ;
        interval = i;
    }
    dci = ep * 2u + 1u;
    memset(g_in_ctx, 0, sizeof(g_in_ctx));
    memset(g_int_ring[IDX], 0, sizeof(g_int_ring[IDX]));
    c = (uint32_t *)g_in_ctx;
    c[1] = 1u | (1u << dci);
    memcpy(g_in_ctx + ctx, g_out_ctx[IDX], ctx);
    c = (uint32_t *)(g_in_ctx + ctx);
    c[0] = (c[0] & 0x07FFFFFFu) | (dci << 27);
    c = (uint32_t *)(g_in_ctx + (dci + 1u) * ctx);
    c[0] = interval << 16;
    c[1] = (3u << 1) | (7u << 3) | (mps << 16);
    c[2] = dma32(g_int_ring[IDX]) | 1u;
    c[4] = mps | (mps << 16);
    if (command(12u, dma32(g_in_ctx), d->slot, 0) != 1) { /* configure EP */
        serial_write_line("[xhci]  configure endpoint failed");
        return -1;
    }

    if (kind == 1u && control_xfer(0x00000B21u, 0u))   /* boot protocol */
        return -1;
    if (kind == 2u && hid_len && hid_len < sizeof(g_desc)) {
        g_ctl_idx = iface;
        if (control_xfer(0x22000681u, hid_len) == 0) {
            hid_parse(g_desc, hid_len, &d->map);
            serial_write("[xhci]  report map x/y/wheel/btn bits: ");
            serial_write_dec(d->map.xo); serial_write("/");
            serial_write_dec(d->map.yo); serial_write("/");
            serial_write_dec(d->map.wo); serial_write("/");
            serial_write_dec(d->map.bo);
            serial_write(d->map.ok ? " (ok)" : " (fallback)");
            serial_write_line("");
        }
    }
    d->kind = kind;
    d->mps = mps;
    d->deq = 0u;
    d->dci = dci;
    d->int_idx = 0u;
    d->int_cycle = 1u;
    serial_write_line(kind == 1u ? "[xhci] keyboard ready"
                                 : "[xhci] mouse ready");
    return 0;
}

static int cmd_ep(uint32_t type, uint32_t ptr, uint32_t ep)
{
    trb_t *t = &g_cmd_ring[g_cmd_idx++];
    t->d[0] = ptr;
    t->d[1] = 0u;
    t->d[2] = 0u;
    t->d[3] = (d->slot << 24) | (ep << 16) | (type << 10) | 1u;
    wr(g_db, 0u);
    return wait_event(33u, 0);
}

static void keyboard_report(const uint8_t *r)
{
    /* HID usage 4..56 */
    static const char plain[] =
        "abcdefghijklmnopqrstuvwxyz1234567890\n\x1b\b\t -=[]\\\0;'`,./";
    static const char shifted[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()\n\x1b\b\t _+{}|\0:\"~<>?";
    static int caps;
    uint32_t i, j;

    for (i = 2u; i < 8u; ++i) {
        uint8_t key = r[i];
        char c = 0;
        for (j = 2u; j < 8u && d->last[j] != key; ++j)
            ;
        if (key < 4u || j < 8u)          /* فارغ ولا مازال مضغوط */
            continue;
        if (key == 57u) caps = !caps;
        else if (key == 70u ||                   /* PrintScreen, */
                 (key == 22u && (r[0] & 0x11u) && (r[0] & 0x22u)))
            c = 0x1E;                            /* or Ctrl+Shift+S */
        else if (key == 75u) c = 0x15;   /* PageUp */
        else if (key == 78u) c = 0x04;   /* PageDown */
        else if (key == 82u) c = 0x10;   /* Up */
        else if (key == 81u) c = 0x0E;   /* Down */
        else if (key <= 56u) {
            int shift = (r[0] & 0x22u) != 0u;
            if (key <= 29u) shift ^= caps;
            c = shift ? shifted[key - 4u] : plain[key - 4u];
            if ((r[0] & 0x11u) && key <= 29u)     /* Ctrl */
                c = (char)(key - 3u);
        }
        if (c)
            kbd_inject_char(c);
    }
    memcpy(d->last, r, 8u);
}

/* يتعيطلها من mouse_poll */
int xhci_poll(void)
{
    uint32_t d2, d3, code, n;
    int got = 0;

    (void)n;
    if ((++g_draw_tick & 0x3Fu) == 0u)
        draw_status();
    if (!g_ndev)
        return 0;
    while (next_event(&d2, &d3)) {
        const uint8_t *r;
        code = d2 >> 24;
        if (((d3 >> 10) & 0x3Fu) != 32u)
            continue;
        for (d = g_dev; d < g_dev + g_ndev && d->slot != (d3 >> 24); ++d)
            ;
        if (d == g_dev + g_ndev)
            continue;
        /* Intel يبعث event ثاني "spurious" لنفس الـ TRB: نتجاهلوه */
        ++g_n_ev;
        d->pending = dma32(&g_int_ring[IDX][d->deq]);
        if (g_ev_ptr != d->pending) {
            ++g_n_ign;
            continue;
        }
        ++g_n_ok;
        if (code != 1u && code != 13u) {
            /* error: نعملو Reset Endpoint + نرجعو الـ dequeue، وبعد نعاودو الطلب */
            g_last_err = code;
            ++g_err_count;
            if (g_cmd_idx + 3u < RING_TRBS) {
                (void)cmd_ep(14u, 0u, d->dci);
                (void)cmd_ep(16u, dma32(&g_int_ring[IDX][d->int_idx]) |
                                  d->int_cycle, d->dci);
            }
            d->deq = d->int_idx;
            for (n = 0; n < INT_DEPTH; ++n)
                int_queue();
            continue;
        }
        r = g_report[IDX][d->deq];
        if (++d->deq == RING_TRBS - 1u)
            d->deq = 0u;
        if (d->kind == 1u) {
            keyboard_report(r);
        } else {
            int dx, dy, wheel = 0;
            uint32_t btn;
            if (d->map.ok) {
                dx = hid_bits(r, d->map.xo, d->map.xs);
                dy = hid_bits(r, d->map.yo, d->map.ys);
                btn = d->map.bn ? (uint32_t)hid_bits(r, d->map.bo, d->map.bn) & 7u : 0u;
                if (d->map.ws)
                    wheel = hid_bits(r, d->map.wo, d->map.ws);
            } else {
                dx = (int8_t)r[1];
                dy = (int8_t)r[2];
                btn = r[0] & 7u;
                if (d->mps >= 4u)
                    wheel = (int8_t)r[3];
            }
            usb_mouse_set_packet(dx, -dy, btn & 1u, btn & 2u, btn & 4u);
            if (wheel)
                kbd_inject_char(wheel > 0 ? 0x15 : 0x04);
            mouse_apply_usb_packet();
        }
        got = 1;
        int_queue();
    }
    return got;
}

static int xhci_enumerate(uint32_t port, uint32_t speed, uint32_t ctx)
{
    uint32_t control = 0u, slot, mps, *c, i;
    int code;

    if (command(9u, 0u, 0u, &control) != 1) {      /* Enable Slot */
        serial_write_line("[xhci] enable slot failed");
        return -1;
    }
    slot = control >> 24;
    d->slot = slot;
    d->port = port;
    mps = speed == 4u ? 512u : speed == 3u ? 64u : 8u;

    memset(g_in_ctx, 0, sizeof(g_in_ctx));
    memset(g_out_ctx[IDX], 0, sizeof(g_out_ctx[IDX]));
    memset(g_ep0_ring[IDX], 0, sizeof(g_ep0_ring[IDX]));

    c = (uint32_t *)g_in_ctx;
    c[1] = 3u;                                      /* slot + EP0 */
    c = (uint32_t *)(g_in_ctx + ctx);               /* slot context */
    c[0] = (speed << 20) | (1u << 27);
    c[1] = port << 16;
    c = (uint32_t *)(g_in_ctx + 2u * ctx);          /* EP0 context */
    c[1] = (3u << 1) | (4u << 3) | (mps << 16);
    c[2] = dma32(g_ep0_ring[IDX]) | 1u;
    c[4] = 8u;
    g_dcbaa[slot] = dma32(g_out_ctx[IDX]);

    code = command(11u, dma32(g_in_ctx), slot, 0);   /* Address Device */
    if (code != 1) {
        serial_write("[xhci] address device failed, code ");
        serial_write_dec((uint32_t)code);
        serial_write_line("");
        return -1;
    }
    serial_write_line("[xhci] device addressed");
    d->ep0_idx = 3u;               /* أول 3 TRBs للـ device descriptor */

    /* GET_DESCRIPTOR(device, 18 bytes): setup, data, status */
    g_ep0_ring[IDX][0].d[0] = 0x01000680u;
    g_ep0_ring[IDX][0].d[1] = 18u << 16;
    g_ep0_ring[IDX][0].d[2] = 8u;
    g_ep0_ring[IDX][0].d[3] = (3u << 16) | (2u << 10) | (1u << 6) | 1u;
    g_ep0_ring[IDX][1].d[0] = dma32(g_desc);
    g_ep0_ring[IDX][1].d[2] = 18u;
    g_ep0_ring[IDX][1].d[3] = (1u << 16) | (3u << 10) | 1u;
    g_ep0_ring[IDX][2].d[3] = (4u << 10) | (1u << 5) | 1u;
    wr(g_db + slot * 4u, 1u);

    if (wait_event(32u, 0) != 1) {
        serial_write_line("[xhci] get descriptor failed");
        return -1;
    }
    serial_write("[xhci] device vendor:product ");
    i = (uint32_t)g_desc[8] | ((uint32_t)g_desc[9] << 8);
    serial_write_hex(i);
    serial_write(" : ");
    i = (uint32_t)g_desc[10] | ((uint32_t)g_desc[11] << 8);
    serial_write_hex(i);
    serial_write_line("");
    if (mouse_setup(speed, ctx))
        serial_write_line("[xhci] not a usable keyboard/mouse");
    else {
        ++g_ndev;
        g_stage |= d->kind == 1u ? 16u : 32u;
    }
    return 0;
}

/* ---------- المرحلة 4: PC حقيقي ---------- */
static uint64_t g_scratch_ptrs[32] __attribute__((aligned(64)));
static uint8_t g_scratch_pages[32][4096] __attribute__((aligned(4096)));

/* ناخذو الـ controller من الـ BIOS (USB Legacy Support capability) */
static int bios_handoff(uintptr_t base)
{
    uint32_t off = ((rd(base + 0x10u) >> 16) & 0xFFFFu) << 2;
    uint32_t guard;

    for (guard = 0; off && guard < 32u; ++guard) {
        uint32_t cap = rd(base + off);
        if ((cap & 0xFFu) == 1u) {
            uint32_t v;
            if (cap & (1u << 16)) {
                wr(base + off, cap | (1u << 24));
                if (wait_bits(base + off, 1u << 16, 0u)) {
                    serial_write_line("[xhci] BIOS did not release controller");
                    return -1;
                }
            }
            wr(base + off, rd(base + off) | (1u << 24));
            v = rd(base + off + 4u);          /* نسكرو SMI متاع BIOS */
            v &= (3u << 1) | (0xFFu << 5) | (7u << 17);
            wr(base + off + 4u, v | (7u << 29));
            serial_write_line("[xhci] BIOS handoff done");
            return 0;
        }
        if (!((cap >> 8) & 0xFFu))
            break;
        off += ((cap >> 8) & 0xFFu) << 2;
    }
    return 0;                                  /* ما فماش legacy cap */
}

/* Intel 7 Series: ننقلو الـ ports من EHCI لـ xHCI */
static void intel_route_ports(void)
{
    uint8_t b = g_xhci.bus, dv = g_xhci.device, f = g_xhci.function;
    uint32_t mask;
    uint32_t addr = 0x80000000u | ((uint32_t)b << 16) |
                    ((uint32_t)dv << 11) | ((uint32_t)f << 8);

    mask = pci_read32(b, dv, f, 0xDCu);               /* USB3 */
    outl(addr | 0xD8u, PCI_CONFIG_ADDRESS);
    outl(mask, PCI_CONFIG_DATA);
    mask = pci_read32(b, dv, f, 0xD4u);               /* USB2 */
    outl(addr | 0xD0u, PCI_CONFIG_ADDRESS);
    outl(mask, PCI_CONFIG_DATA);
    serial_write_line("[xhci] Intel ports routed to xHCI");
}

/* 1 يرجّع مربعات التشخيص متاع USB فوق على اليسار */
#define XHCI_DEBUG_OVERLAY 0

/* مربعات في الركن: أخضر = نجح، أحمر = لا */
static void draw_status(void)
{
    uint32_t i;
    if (!XHCI_DEBUG_OVERLAY || !framebuffer_is_available())
        return;
    for (i = 0; i < 6u; ++i)
        framebuffer_fill_rect(4u + i * 14u, 4u, 10u, 10u,
            (g_stage >> i) & 1u ? framebuffer_rgb(0u, 220u, 90u)
                                : framebuffer_rgb(230u, 40u, 60u));
    /* heartbeat: يتبدل لونو كل ~64 poll. كان وقف = النظام كامل واقف */
    framebuffer_fill_rect(4u + 6u * 14u, 4u, 10u, 10u,
        (g_draw_tick >> 6) & 1u ? framebuffer_rgb(255u, 255u, 255u)
                                : framebuffer_rgb(40u, 40u, 60u));
    /* الصف التالت: حالة endpoint متاع أول جهازين (3 bits لكل جهاز:
     * 1 شغال، 2 halted، 3 stopped، 4 error) ثم USBSTS: HCH، HSE، HCE */
    {
        uint32_t k, b, n = 0u, sts = rd(g_op + 4u);
        for (k = 0; k < 2u; ++k) {
            uint32_t st = 0u;
            if (k < g_ndev)
                st = ((volatile uint32_t *)(g_out_ctx[k] +
                      g_ctxsz * (g_dev[k].dci + 1u)))[0] & 7u;
            for (b = 0; b < 3u; ++b, ++n)
                framebuffer_fill_rect(4u + n * 14u, 32u, 10u, 10u,
                    (st >> (2u - b)) & 1u ? framebuffer_rgb(255u, 220u, 40u)
                                          : framebuffer_rgb(30u, 40u, 60u));
        }
        framebuffer_fill_rect(4u + n++ * 14u, 32u, 10u, 10u,
            sts & 1u ? framebuffer_rgb(230u, 40u, 60u) : framebuffer_rgb(30u, 40u, 60u));
        framebuffer_fill_rect(4u + n++ * 14u, 32u, 10u, 10u,
            sts & 4u ? framebuffer_rgb(230u, 40u, 60u) : framebuffer_rgb(30u, 40u, 60u));
        framebuffer_fill_rect(4u + n * 14u, 32u, 10u, 10u,
            sts & 0x1000u ? framebuffer_rgb(230u, 40u, 60u) : framebuffer_rgb(30u, 40u, 60u));
    }
    /* الصف الرابع: PORTSC لكل جهاز: CCS (متصل)، PED (enabled)، وPLS (4 bits).
     * طبيعي: 1 1 0000 (U0). */
    {
        uint32_t k, b, n = 0u;
        for (k = 0; k < 2u; ++k) {
            uint32_t ps = 0u;
            if (k < g_ndev && g_dev[k].port)
                ps = rd(g_op + 0x400u + (g_dev[k].port - 1u) * 0x10u);
            uint32_t bits[6];
            bits[0] = ps & 1u;
            bits[1] = (ps >> 1) & 1u;
            for (b = 0; b < 4u; ++b)
                bits[2u + b] = (ps >> (8u - b)) & 1u;   /* PLS = bits 8..5 */
            for (b = 0; b < 6u; ++b, ++n)
                framebuffer_fill_rect(4u + n * 14u + (k ? 6u : 0u), 46u, 10u, 10u,
                    bits[b] ? framebuffer_rgb(60u, 230u, 220u)
                            : framebuffer_rgb(30u, 40u, 60u));
        }
    }
    /* الصف التاني: آخر error code بالـ binary (أزرق فاتح = 1)، 6 bits */
    for (i = 0; i < 6u; ++i)
        framebuffer_fill_rect(4u + i * 14u, 18u, 10u, 10u,
            (g_last_err >> (5u - i)) & 1u ? framebuffer_rgb(90u, 190u, 255u)
                                          : framebuffer_rgb(30u, 40u, 60u));
}

static uint32_t g_enum_failed;    /* an enumeration failed in this attempt */
static uint32_t g_bad_ports;      /* bit per port that failed */

static int xhci_start_once(uintptr_t base, int last)
{
    uintptr_t op = base + (rd(base) & 0xFFu);
    g_op = op;
    g_ctxsz = (rd(base + 0x10u) & 4u) ? 64u : 32u;
    g_stage = 0u;
    g_enum_failed = 0u;
    uintptr_t db = base + (rd(base + 0x14u) & ~3u);
    uintptr_t rt = base + (rd(base + 0x18u) & ~0x1Fu);
    uint32_t port, i;

    if (bios_handoff(base) == 0)
        g_stage |= 1u;
    wr(op, rd(op) & ~1u);                       /* stop */
    if (wait_bits(op + 4u, 1u, 1u)) return -1;
    wr(op, 2u);                                 /* reset */
    if (wait_bits(op, 2u, 0u) || wait_bits(op + 4u, 1u << 11, 0u)) return -1;

    memset(g_dcbaa, 0, sizeof(g_dcbaa));
    memset(g_cmd_ring, 0, sizeof(g_cmd_ring));
    memset(g_evt_ring, 0, sizeof(g_evt_ring));

    {
        uint32_t hcs2 = rd(base + 0x08u);
        uint32_t n = ((hcs2 >> 27) & 0x1Fu) | (((hcs2 >> 21) & 0x1Fu) << 5);
        if (n > 32u) {
            serial_write_line("[xhci] too many scratchpads");
            return -1;
        }
        for (i = 0; i < n; ++i)
            g_scratch_ptrs[i] = dma32(g_scratch_pages[i]);
        if (n)
            g_dcbaa[0] = dma32(g_scratch_ptrs);
    }
    if (g_xhci.vendor == 0x8086u && g_xhci.product == 0x1E31u)
        intel_route_ports();
    wr(op + 0x38u, g_xhci.max_slots);
    wr(op + 0x30u, dma32(g_dcbaa));
    wr(op + 0x34u, 0u);
    wr(op + 0x18u, dma32(g_cmd_ring) | 1u);
    wr(op + 0x1Cu, 0u);

    g_erst[0] = dma32(g_evt_ring);
    g_erst[1] = 0u;
    g_erst[2] = RING_TRBS;
    g_erst[3] = 0u;
    wr(rt + 0x28u, 1u);
    wr(rt + 0x38u, dma32(g_evt_ring));
    wr(rt + 0x3Cu, 0u);
    wr(rt + 0x30u, dma32(g_erst));
    wr(rt + 0x34u, 0u);

    wr(op, 1u);                                 /* run */
    if (wait_bits(op + 4u, 1u, 0u)) return -1;
    serial_write_line("[xhci] controller running");
    g_stage |= 2u;
    delay_us(1500000u);          /* نستناو الأجهزة تتصل بعد التحويل */

    g_db = db;
    g_rt = rt;
    g_cmd_idx = 0u;
    g_evt_idx = 0u;
    g_evt_cycle = 1u;
    g_ndev = 0u;
    if (command(23u, 0u, 0u, 0) == 1)           /* No-Op */
    {
        serial_write_line("[xhci] No-Op OK: rings work");
        g_stage |= 4u;
    }

    /* Scan the ports.  A keyboard that is slow to appear, or whose first enumeration
     * failed, would stay dead until the next boot, so while no keyboard is ready we
     * scan again a few times (ports that already have a device are skipped). */
    {
        uint32_t pass;
        for (pass = 0; pass < 4u && !g_enum_failed; ++pass) {
            if (pass) {
                if (g_stage & 16u)
                    break;                      /* keyboard found */
                serial_write_line("[xhci] no keyboard yet: scanning the ports again");
                delay_us(800000u);
            }
            for (port = 0; port < g_xhci.max_ports; ++port) {
                uintptr_t reg = op + 0x400u + port * 0x10u;
                uint32_t k, owned = 0;
                for (k = 0; k < g_ndev; ++k)
                    if (g_dev[k].port == port + 1u)
                        owned = 1;
                /* last attempt: leave the failing port, keep the others working */
                if (last && (g_bad_ports & (1u << (port & 31u))))
                    continue;
                if (owned || !(rd(reg) & 1u))
                    continue;
                g_stage |= 8u;
                /* بلاش ما نكتبو 1 على bits اللي تتمسح بالكتابة */
                /* clear old change bits first: a stale PRC ends the wait at once */
                wr(reg, (rd(reg) & 0x0E00C200u) | 0x00FE0000u);
                wr(reg, (rd(reg) & 0x0E00C200u) | (1u << 4));
                (void)wait_bits(reg, 1u << 21, 1u << 21);
                wr(reg, (rd(reg) & 0x0E00C200u) | (1u << 21));
                delay_us(50000u);   /* reset recovery before SET_ADDRESS */
                serial_write("[xhci] port ");
                serial_write_dec(port + 1u);
                serial_write_line((rd(reg) & 2u) ? " enabled" : " reset failed");
                if ((rd(reg) & 2u) && g_ndev < MAX_DEV) {
                    d = &g_dev[g_ndev];
                    memset(d, 0, sizeof(*d));
                    if (xhci_enumerate(port + 1u, (rd(reg) >> 10) & 0xFu,
                                       (rd(base + 0x10u) & 4u) ? 64u : 32u)) {
                        /* the command ring may be stuck: stop and reset */
                        g_enum_failed = 1u;
                        g_bad_ports |= 1u << (port & 31u);
                        break;
                    }
                }
            }
        }
    }
    /* الطلبات بعد ما نكملو الكل، باش ما يتخلطوش الـ events */
    for (d = g_dev; d < g_dev + g_ndev; ++d) {
        uint32_t n;
        for (n = 0; n < INT_DEPTH; ++n)
            int_queue();
    }
    return 0;
}

static int xhci_start(uintptr_t base)
{
    int attempt, rc = -1;

    g_bad_ports = 0u;
    for (attempt = 0; attempt < 3; ++attempt) {
        rc = xhci_start_once(base, attempt == 2);
        if (rc || (g_stage & 16u) || !g_enum_failed)
            break;
        if (attempt < 2)
            serial_write_line("[xhci] enumeration failed: resetting the controller");
    }
    return rc;
}

const char *xhci_get_log(void)
{
    static uint32_t base;
    uint32_t k;
    if (!base)
        base = g_log_len;
    g_log_len = base;
    g_log[g_log_len] = 0;
    xl_str("--- live stats ---\nUSBSTS ");
    xl_hex(rd(g_op + 4u));
    xl_str("  events ");
    xl_dec(g_n_ev);
    xl_str("  ok ");
    xl_dec(g_n_ok);
    xl_str("  ignored ");
    xl_dec(g_n_ign);
    xl_str("  errors ");
    xl_dec(g_err_count);
    xl_str(" (last ");
    xl_dec(g_last_err);
    xl_line(")");
    for (k = 0; k < g_ndev; ++k) {
        uint32_t st = ((volatile uint32_t *)
            (g_out_ctx[k] + g_ctxsz * (g_dev[k].dci + 1u)))[0] & 7u;
        xl_str("dev ");
        xl_dec(k);
        xl_str(" kind ");
        xl_dec(g_dev[k].kind);
        xl_str(" ep_state ");
        xl_dec(st);                      /* 1 شغال، 2 halted، 4 error */
        xl_str(" idx ");
        xl_dec(g_dev[k].int_idx);
        xl_str(" cyc ");
        xl_dec(g_dev[k].int_cycle);
        xl_str(" pending ");
        xl_hex(g_dev[k].pending);
        xl_line("");
    }
    return g_log;
}

int xhci_probe(void)
{
    uint8_t buses[256];
    uint8_t visited[256];
    uint16_t head = 0u, tail = 0u;
    uint8_t bus;

    memset(visited, 0, sizeof(visited));
    buses[tail++] = 0u;
    visited[0] = 1u;
    g_xhci_found = 0;

    while (head < tail) {
        uint8_t device;
        bus = buses[head++];
        for (device = 0u; device < 32u; ++device) {
            uint8_t function, function_count = 1u;
            uint32_t id0 = pci_read32(bus, device, 0u, 0x00u);
            uint32_t header0;
            if ((uint16_t)id0 == 0xFFFFu)
                continue;
            header0 = pci_read32(bus, device, 0u, 0x0Cu);
            if ((header0 & 0x00800000u) != 0u)
                function_count = 8u;

            for (function = 0u; function < function_count; ++function) {
                uint32_t id = function ? pci_read32(bus, device, function, 0x00u) : id0;
                uint32_t class_info;
                uint8_t class_code, subclass, prog_if;
                if ((uint16_t)id == 0xFFFFu)
                    continue;
                class_info = pci_read32(bus, device, function, 0x08u);
                class_code = (uint8_t)(class_info >> 24);
                subclass = (uint8_t)(class_info >> 16);
                prog_if = (uint8_t)(class_info >> 8);

                if (class_code == PCI_CLASS_USB && subclass == PCI_SUBCLASS_USB) {
                    if (prog_if == PCI_IF_XHCI) {
                        (void)xhci_read_capabilities(bus, device, function);
                    } else if (prog_if == PCI_IF_EHCI) {
                        ehci_read_ports(bus, device, function, id);
                    }
                }

                if (class_code == 0x06u && subclass == 0x04u) {
                    uint32_t buses_reg = pci_read32(bus, device, function, 0x18u);
                    uint8_t secondary = (uint8_t)(buses_reg >> 8);
                    if (secondary && !visited[secondary] && tail < sizeof(buses)) {
                        visited[secondary] = 1u;
                        buses[tail++] = secondary;
                    }
                }
            }
        }
    }

    if (!g_xhci_found) {
        serial_write_line("[usb] no usable xHCI controller found");
        return -1;
    }
    return 0;
}

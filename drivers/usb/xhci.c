/* Read-only PCI and xHCI capability discovery for the first USB host stage. */

#include "../../include/xhci.h"
#include "../../include/io.h"
#include "../../include/serial.h"
#include "../../include/string.h"
#include "../../include/usb_mouse.h"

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
    uint32_t bar;
    uint16_t version;
    uint8_t max_ports;
    uint8_t max_slots;
} xhci_info_t;

static xhci_info_t g_xhci;
static int g_xhci_found;
static int xhci_start(uint32_t base);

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
    uint32_t base, cap0, hcs, operational, status, port_count, port;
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
    uint32_t bar_low, bar_high = 0u, base, cap0, hcs1;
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
     * للتجربة في QEMU برك (vendor 0x1B36). على PC حقيقي الـ reset
     * يقطع تقليد الـ BIOS وينجم يوقف الكيبورد.
     */
    if (g_xhci.vendor == 0x1B36u) {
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

static void wr(uint32_t addr, uint32_t v) { *(volatile uint32_t *)addr = v; }
static uint32_t rd(uint32_t addr) { return *(volatile uint32_t *)addr; }

static int wait_bits(uint32_t addr, uint32_t mask, uint32_t want)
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
static uint8_t g_out_ctx[4096] __attribute__((aligned(4096)));
static trb_t g_ep0_ring[RING_TRBS] __attribute__((aligned(4096)));
static uint8_t g_desc[256] __attribute__((aligned(256)));
static trb_t g_int_ring[RING_TRBS] __attribute__((aligned(4096)));
static uint8_t g_report[64] __attribute__((aligned(64)));
static uint32_t g_evt_cycle, g_ep0_idx, g_int_idx, g_int_cycle;
static uint32_t g_slot, g_dci, g_mps;   /* g_dci != 0: الماوس حاضر */
static uint32_t g_cmd_idx, g_evt_idx, g_db, g_rt;

/* يستنى event من نوع معين، ويتعدى على الباقي (port change...) */
/* event واحد كان موجود: يرجع 1 ويعمر d2 و d3 */
static int next_event(uint32_t *d2, uint32_t *d3)
{
    volatile uint32_t *e = g_evt_ring[g_evt_idx].d;
    if ((e[3] & 1u) != g_evt_cycle)
        return 0;
    *d3 = e[3];
    *d2 = e[2];
    if (++g_evt_idx == RING_TRBS) {
        g_evt_idx = 0u;
        g_evt_cycle ^= 1u;
    }
    wr(g_rt + 0x38u, (uint32_t)&g_evt_ring[g_evt_idx] | 8u);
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

static void ep0_push(uint32_t d0, uint32_t d1, uint32_t d2, uint32_t d3)
{
    trb_t *t = &g_ep0_ring[g_ep0_idx++];
    t->d[0] = d0;
    t->d[1] = d1;
    t->d[2] = d2;
    t->d[3] = d3 | 1u;
}

static int control_xfer(uint32_t setup, uint32_t len)   /* len>0: قراية */
{
    ep0_push(setup, len << 16, 8u,
             ((len ? 3u : 0u) << 16) | (2u << 10) | (1u << 6));
    if (len)
        ep0_push((uint32_t)g_desc, 0u, len, (1u << 16) | (3u << 10));
    ep0_push(0u, 0u, 0u, (len ? 0u : 1u << 16) | (4u << 10) | (1u << 5));
    wr(g_db + g_slot * 4u, 1u);
    return wait_event(32u, 0) == 1 ? 0 : -1;
}

static void int_queue(void)    /* نطلبو report جديد من الماوس */
{
    trb_t *t = &g_int_ring[g_int_idx];
    t->d[0] = (uint32_t)g_report;
    t->d[1] = 0u;
    t->d[2] = g_mps;
    t->d[3] = (1u << 10) | (1u << 5) | (1u << 2) | g_int_cycle;
    if (++g_int_idx == RING_TRBS - 1u) {     /* Link TRB: نرجعو للأول */
        t = &g_int_ring[g_int_idx];
        t->d[0] = (uint32_t)g_int_ring;
        t->d[3] = (6u << 10) | 2u | g_int_cycle;
        g_int_idx = 0u;
        g_int_cycle ^= 1u;
    }
    wr(g_db + g_slot * 4u, g_dci);
}

static int mouse_setup(uint32_t speed, uint32_t ctx)
{
    uint32_t total, i, config, is_mouse = 0u, ep = 0u, mps = 0u, interval = 0u;
    uint32_t *c, dci;

    if (control_xfer(0x02000680u, sizeof(g_desc) - 1u))   /* config desc */
        return -1;
    total = (uint32_t)g_desc[2] | ((uint32_t)g_desc[3] << 8);
    if (total > sizeof(g_desc) - 1u)
        total = sizeof(g_desc) - 1u;
    config = g_desc[5];
    for (i = 0; i + 7u <= total && g_desc[i]; i += g_desc[i]) {
        if (g_desc[i + 1] == 4u)                          /* interface */
            is_mouse = g_desc[i + 5] == 3u && g_desc[i + 7] == 2u;
        else if (g_desc[i + 1] == 5u && is_mouse &&
                 (g_desc[i + 2] & 0x80u) && (g_desc[i + 3] & 3u) == 3u) {
            ep = g_desc[i + 2] & 0x0Fu;
            mps = g_desc[i + 4];
            interval = g_desc[i + 6];
            break;
        }
    }
    if (!ep || !mps || mps > sizeof(g_report))
        return -1;
    if (control_xfer(0x00000900u | (config << 16), 0u))   /* set config */
        return -1;

    if (speed >= 3u) {
        interval = interval ? interval - 1u : 0u;
    } else {
        for (i = 3u; i < 10u && (1u << i) < interval * 8u; ++i)
            ;
        interval = i;
    }
    dci = ep * 2u + 1u;
    memset(g_in_ctx, 0, sizeof(g_in_ctx));
    memset(g_int_ring, 0, sizeof(g_int_ring));
    c = (uint32_t *)g_in_ctx;
    c[1] = 1u | (1u << dci);
    memcpy(g_in_ctx + ctx, g_out_ctx, ctx);
    c = (uint32_t *)(g_in_ctx + ctx);
    c[0] = (c[0] & 0x07FFFFFFu) | (dci << 27);
    c = (uint32_t *)(g_in_ctx + (dci + 1u) * ctx);
    c[0] = interval << 16;
    c[1] = (3u << 1) | (7u << 3) | (mps << 16);
    c[2] = (uint32_t)g_int_ring | 1u;
    c[4] = mps | (mps << 16);
    if (command(12u, (uint32_t)g_in_ctx, g_slot, 0) != 1) /* configure EP */
        return -1;

    g_mps = mps;
    g_dci = dci;
    g_int_idx = 0u;
    g_int_cycle = 1u;
    int_queue();
    serial_write_line("[xhci] mouse ready");
    return 0;
}

/* يتعيطلها من mouse_poll. يرجع 1 كان وصلت حركة */
int xhci_poll(void)
{
    uint32_t d2, d3, code;
    int got = 0;

    if (!g_dci)
        return 0;
    while (next_event(&d2, &d3)) {
        code = d2 >> 24;
        if (((d3 >> 10) & 0x3Fu) != 32u || (code != 1u && code != 13u))
            continue;
        usb_mouse_set_packet((int8_t)g_report[1], -(int8_t)g_report[2],
                             g_report[0] & 1u, g_report[0] & 2u,
                             g_report[0] & 4u);
        if (g_mps >= 4u && g_report[3])     /* wheel */
            kbd_inject_char((int8_t)g_report[3] > 0 ? 0x15 : 0x04);
        mouse_apply_usb_packet();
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
    g_slot = slot;
    mps = speed == 4u ? 512u : speed == 3u ? 64u : 8u;

    memset(g_in_ctx, 0, sizeof(g_in_ctx));
    memset(g_out_ctx, 0, sizeof(g_out_ctx));
    memset(g_ep0_ring, 0, sizeof(g_ep0_ring));

    c = (uint32_t *)g_in_ctx;
    c[1] = 3u;                                      /* slot + EP0 */
    c = (uint32_t *)(g_in_ctx + ctx);               /* slot context */
    c[0] = (speed << 20) | (1u << 27);
    c[1] = port << 16;
    c = (uint32_t *)(g_in_ctx + 2u * ctx);          /* EP0 context */
    c[1] = (3u << 1) | (4u << 3) | (mps << 16);
    c[2] = (uint32_t)g_ep0_ring | 1u;
    c[4] = 8u;
    g_dcbaa[slot] = (uint32_t)g_out_ctx;

    code = command(11u, (uint32_t)g_in_ctx, slot, 0);   /* Address Device */
    if (code != 1) {
        serial_write("[xhci] address device failed, code ");
        serial_write_dec((uint32_t)code);
        serial_write_line("");
        return -1;
    }
    serial_write_line("[xhci] device addressed");
    g_ep0_idx = 3u;               /* أول 3 TRBs للـ device descriptor */

    /* GET_DESCRIPTOR(device, 18 bytes): setup, data, status */
    g_ep0_ring[0].d[0] = 0x01000680u;
    g_ep0_ring[0].d[1] = 18u << 16;
    g_ep0_ring[0].d[2] = 8u;
    g_ep0_ring[0].d[3] = (3u << 16) | (2u << 10) | (1u << 6) | 1u;
    g_ep0_ring[1].d[0] = (uint32_t)g_desc;
    g_ep0_ring[1].d[2] = 18u;
    g_ep0_ring[1].d[3] = (1u << 16) | (3u << 10) | 1u;
    g_ep0_ring[2].d[3] = (4u << 10) | (1u << 5) | 1u;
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
        serial_write_line("[xhci] mouse setup failed");
    return 0;
}

static int xhci_start(uint32_t base)
{
    uint32_t op = base + (rd(base) & 0xFFu);
    uint32_t db = base + (rd(base + 0x14u) & ~3u);
    uint32_t rt = base + (rd(base + 0x18u) & ~0x1Fu);
    uint32_t port;

    if (rd(base + 0x08u) & 0xFFE00000u) {
        serial_write_line("[xhci] needs scratchpads (not supported yet)");
        return -1;
    }
    wr(op, rd(op) & ~1u);                       /* stop */
    if (wait_bits(op + 4u, 1u, 1u)) return -1;
    wr(op, 2u);                                 /* reset */
    if (wait_bits(op, 2u, 0u) || wait_bits(op + 4u, 1u << 11, 0u)) return -1;

    memset(g_dcbaa, 0, sizeof(g_dcbaa));
    memset(g_cmd_ring, 0, sizeof(g_cmd_ring));
    memset(g_evt_ring, 0, sizeof(g_evt_ring));

    wr(op + 0x38u, g_xhci.max_slots);
    wr(op + 0x30u, (uint32_t)g_dcbaa);
    wr(op + 0x34u, 0u);
    wr(op + 0x18u, (uint32_t)g_cmd_ring | 1u);
    wr(op + 0x1Cu, 0u);

    g_erst[0] = (uint32_t)g_evt_ring;
    g_erst[1] = 0u;
    g_erst[2] = RING_TRBS;
    g_erst[3] = 0u;
    wr(rt + 0x28u, 1u);
    wr(rt + 0x38u, (uint32_t)g_evt_ring);
    wr(rt + 0x3Cu, 0u);
    wr(rt + 0x30u, (uint32_t)g_erst);
    wr(rt + 0x34u, 0u);

    wr(op, 1u);                                 /* run */
    if (wait_bits(op + 4u, 1u, 0u)) return -1;
    serial_write_line("[xhci] controller running");

    g_db = db;
    g_rt = rt;
    g_cmd_idx = 0u;
    g_evt_idx = 0u;
    g_evt_cycle = 1u;
    g_dci = 0u;
    if (command(23u, 0u, 0u, 0) == 1)           /* No-Op */
        serial_write_line("[xhci] No-Op OK: rings work");

    for (port = 0; port < g_xhci.max_ports; ++port) {
        uint32_t reg = op + 0x400u + port * 0x10u;
        if (!(rd(reg) & 1u))
            continue;
        /* بلاش ما نكتبو 1 على bits اللي تتمسح بالكتابة */
        wr(reg, (rd(reg) & 0x0E00C200u) | (1u << 4));
        (void)wait_bits(reg, 1u << 21, 1u << 21);
        serial_write("[xhci] port ");
        serial_write_dec(port + 1u);
        serial_write_line((rd(reg) & 2u) ? " enabled" : " reset failed");
        if (rd(reg) & 2u) {      /* توا جهاز واحد: الأول */
            (void)xhci_enumerate(port + 1u, (rd(reg) >> 10) & 0xFu,
                                 (rd(base + 0x10u) & 4u) ? 64u : 32u);
            break;
        }
    }
    return 0;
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

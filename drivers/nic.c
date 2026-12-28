/* PCI scan for network cards, and the two Realtek families whose MAC address
 * and cable state can be read through their I/O ports:
 *   RTL8139             (what QEMU emulates)
 *   RTL8111/8168/8411   (common on real laptops) */
#include <stddef.h>
#include "../include/nic.h"

static nic_info_t g_nic;
static uint16_t g_io;
static uint32_t g_bus, g_slot, g_func;
static int g_scanned;

static inline void out32(uint16_t port, uint32_t v)
{
    __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(port));
}

static inline uint32_t in32(uint16_t port)
{
    uint32_t v;
    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline uint8_t in8(uint16_t port)
{
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static uint32_t cfg_read(uint32_t bus, uint32_t slot, uint32_t func,
                         uint32_t offset)
{
    out32(0xCF8u, 0x80000000u | (bus << 16) | (slot << 11) | (func << 8) |
                  (offset & 0xFCu));
    return in32(0xCFCu);
}

static void cfg_write(uint32_t bus, uint32_t slot, uint32_t func,
                      uint32_t offset, uint32_t value)
{
    out32(0xCF8u, 0x80000000u | (bus << 16) | (slot << 11) | (func << 8) |
                  (offset & 0xFCu));
    out32(0xCFCu, value);
}

static int is_8168(void)
{
    return g_nic.vendor == 0x10ECu &&
           (g_nic.device == 0x8168u || g_nic.device == 0x8161u);
}

static int is_8139(void)
{
    return g_nic.vendor == 0x10ECu && g_nic.device == 0x8139u;
}

static void take_ethernet(uint32_t bus, uint32_t slot, uint32_t func,
                          uint32_t id)
{
    uint32_t bar0, command, i;
    uint8_t any = 0u, all = 0xFFu;

    g_nic.found = 1;
    g_nic.vendor = (uint16_t)id;
    g_nic.device = (uint16_t)(id >> 16);
    g_nic.name = is_8168() ? "Realtek RTL8111/8168" :
                 is_8139() ? "Realtek RTL8139" :
                 g_nic.vendor == 0x8086u ? "Intel Ethernet" :
                                           "Ethernet card";
    bar0 = cfg_read(bus, slot, func, 0x10u);
    if ((!is_8168() && !is_8139()) || !(bar0 & 1u))
        return;
    g_io = (uint16_t)(bar0 & ~3u);
    if (!g_io)
        return;
    /* let the card answer on its ports; leave the status half alone */
    command = cfg_read(bus, slot, func, 0x04u) & 0xFFFFu;
    cfg_write(bus, slot, func, 0x04u, command | 1u);
    g_nic.supported = 1;
    g_bus = bus;
    g_slot = slot;
    g_func = func;
    for (i = 0u; i < 6u; ++i) {
        g_nic.mac[i] = in8((uint16_t)(g_io + i));
        any |= g_nic.mac[i];
        all &= g_nic.mac[i];
    }
    g_nic.mac_ok = any != 0u && all != 0xFFu;
}

static void scan(void)
{
    uint32_t bus, slot, func;

    g_scanned = 1;
    for (bus = 0u; bus < 256u; ++bus)
        for (slot = 0u; slot < 32u; ++slot)
            for (func = 0u; func < 8u; ++func) {
                uint32_t id = cfg_read(bus, slot, func, 0x00u), type;
                if ((id & 0xFFFFu) == 0xFFFFu) {
                    if (!func)
                        break;
                    continue;
                }
                /* class and subclass */
                type = cfg_read(bus, slot, func, 0x08u) >> 16;
                if (type == 0x0200u && !g_nic.found)
                    take_ethernet(bus, slot, func, id);
                else if (type == 0x0280u && !g_nic.wifi)
                    g_nic.wifi = (id == 0x0032168Cu) ? "Atheros AR9485"
                                                     : "Wireless card";
                if (!func &&
                    !(cfg_read(bus, slot, 0u, 0x0Cu) & 0x00800000u))
                    break;              /* a single-function device */
            }
}

const nic_info_t *nic_get(void)
{
    if (!g_scanned)
        scan();
    return &g_nic;
}

uint16_t nic_enable_dma(void)
{
    uint32_t command;

    if (!nic_get()->supported || !g_nic.mac_ok)
        return 0u;
    command = cfg_read(g_bus, g_slot, g_func, 0x04u) & 0xFFFFu;
    cfg_write(g_bus, g_slot, g_func, 0x04u, command | 5u);  /* I/O, master */
    return g_io;
}

int nic_link_speed(void)
{
    uint8_t status;

    if (!nic_get()->supported || !g_nic.mac_ok)
        return -1;
    if (is_8139()) {                    /* media status: bit 2 = no link */
        status = in8((uint16_t)(g_io + 0x58u));
        return (status & 0x04u) ? 0 : (status & 0x08u) ? 10 : 100;
    }
    status = in8((uint16_t)(g_io + 0x6Cu));     /* 8168 PHY status */
    if (!(status & 0x02u))
        return 0;
    return (status & 0x10u) ? 1000 : (status & 0x08u) ? 100 : 10;
}

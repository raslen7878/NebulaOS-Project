/* RTL8111/8168 and RTL8139C+ driver: two descriptor rings, polled, all
 * registers through the I/O ports. The kernel is identity mapped, so the
 * address of a buffer is also what the card is given. */
#include <stddef.h>
#include "../include/rtl8169.h"
#include "../include/nic.h"

#define REG_MAR       0x08u
#define REG_TX_RING   0x20u
#define REG_CMD       0x37u
#define REG_TX_POLL_8139  0xD9u
#define REG_TX_POLL_8168  0x38u
#define REG_IMR       0x3Cu
#define REG_ISR       0x3Eu
#define REG_TX_CONFIG 0x40u
#define REG_RX_CONFIG 0x44u
#define REG_CFG_LOCK  0x50u
#define REG_PHY       0x60u
#define REG_RX_MAX    0xDAu
#define REG_CPLUS_CMD 0xE0u
#define REG_RX_RING   0xE4u
#define REG_TX_MAX    0xECu
#define REG_MISC      0xF0u

#define CMD_RESET     0x10u
#define CMD_RX_TX     0x0Cu
#define RXDV_GATED    (1u << 19)    /* 8168G and later: blocks receiving */

#define D_OWN         0x80000000u   /* the card owns the descriptor */
#define D_END         0x40000000u   /* last one of the ring */
#define D_FIRST       0x20000000u
#define D_LAST        0x10000000u
#define D_RX_ERROR    0x00200000u

#define RX_COUNT      16u
#define TX_COUNT      4u
#define BUF_SIZE      2048u

typedef struct {
    volatile uint32_t opts1, opts2, addr_low, addr_high;
} desc_t;

static desc_t g_rx[RX_COUNT] __attribute__((aligned(256)));
static desc_t g_tx[TX_COUNT] __attribute__((aligned(256)));
static uint8_t g_rx_buf[RX_COUNT][BUF_SIZE] __attribute__((aligned(8)));
static uint8_t g_tx_buf[TX_COUNT][BUF_SIZE] __attribute__((aligned(8)));
static uint16_t g_io;
static uint32_t g_rx_next, g_tx_next;
static int g_is_8139, g_ready;

#define barrier() __asm__ volatile("" : : : "memory")

static inline void w8(uint32_t reg, uint8_t v)
{
    __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"((uint16_t)(g_io + reg)));
}
static inline void w16(uint32_t reg, uint16_t v)
{
    __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"((uint16_t)(g_io + reg)));
}
static inline void w32(uint32_t reg, uint32_t v)
{
    __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"((uint16_t)(g_io + reg)));
}
static inline uint8_t r8(uint32_t reg)
{
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"((uint16_t)(g_io + reg)));
    return v;
}
static inline uint32_t r32(uint32_t reg)
{
    uint32_t v;
    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"((uint16_t)(g_io + reg)));
    return v;
}

/* 8168 only: write a standard PHY register and wait for it to be taken */
static void phy_write(uint32_t reg, uint32_t value)
{
    uint32_t i;
    w32(REG_PHY, 0x80000000u | (reg << 16) | value);
    for (i = 0u; i < 100000u && (r32(REG_PHY) & 0x80000000u); ++i)
        ;
}

static void give_rx(uint32_t i)
{
    g_rx[i].opts2 = 0u;
    g_rx[i].addr_low = (uint32_t)(size_t)g_rx_buf[i];
    g_rx[i].addr_high = 0u;
    barrier();
    g_rx[i].opts1 = D_OWN | (i == RX_COUNT - 1u ? D_END : 0u) | BUF_SIZE;
}

int rtl8169_init(void)
{
    const nic_info_t *nic = nic_get();
    uint32_t i;

    if (g_ready)
        return 0;
    g_io = nic_enable_dma();
    if (!g_io)
        return -1;
    g_is_8139 = nic->device == 0x8139u;

    w16(REG_IMR, 0u);
    w8(REG_CMD, CMD_RESET);
    for (i = 0u; i < 1000000u && (r8(REG_CMD) & CMD_RESET); ++i)
        ;
    if (r8(REG_CMD) & CMD_RESET)
        return -1;

    w8(REG_CFG_LOCK, 0xC0u);                    /* unlock */
    w16(REG_CPLUS_CMD, g_is_8139 ? 0x0003u : 0x0000u);
    for (i = 0u; i < TX_COUNT; ++i) {
        g_tx[i].opts1 = i == TX_COUNT - 1u ? D_END : 0u;
        g_tx[i].opts2 = g_tx[i].addr_high = 0u;
        g_tx[i].addr_low = (uint32_t)(size_t)g_tx_buf[i];
    }
    for (i = 0u; i < RX_COUNT; ++i)
        give_rx(i);
    g_rx_next = g_tx_next = 0u;
    w32(REG_TX_RING, (uint32_t)(size_t)g_tx);
    w32(REG_TX_RING + 4u, 0u);
    w32(REG_RX_RING, (uint32_t)(size_t)g_rx);
    w32(REG_RX_RING + 4u, 0u);
    if (!g_is_8139) {
        w16(REG_RX_MAX, 1536u);
        w8(REG_TX_MAX, 0x3Bu);
        w32(REG_MISC, r32(REG_MISC) & ~RXDV_GATED);
    }
    w8(REG_CMD, CMD_RX_TX);
    w32(REG_TX_CONFIG, 0x03000700u);
    /* frames for this MAC and broadcasts, no thresholds */
    w32(REG_RX_CONFIG, 0x0000E70Au);
    w32(REG_MAR, 0u);
    w32(REG_MAR + 4u, 0u);
    w8(REG_CFG_LOCK, 0x00u);
    w16(REG_ISR, 0xFFFFu);

    if (!g_is_8139) {                           /* wake the PHY, negotiate */
        phy_write(0x1Fu, 0u);
        phy_write(0x00u, 0x1200u);
    }
    g_ready = 1;
    return 0;
}

int rtl8169_send(const uint8_t *frame, uint32_t len)
{
    uint32_t i = g_tx_next, k, size;

    if (!g_ready || len > 1514u || (g_tx[i].opts1 & D_OWN))
        return -1;
    for (k = 0u; k < len; ++k)
        g_tx_buf[i][k] = frame[k];
    for (size = len; size < 60u; ++size)        /* shortest Ethernet frame */
        g_tx_buf[i][size] = 0u;
    barrier();
    g_tx[i].opts1 = D_OWN | D_FIRST | D_LAST |
                    (i == TX_COUNT - 1u ? D_END : 0u) | size;
    barrier();
    w8(g_is_8139 ? REG_TX_POLL_8139 : REG_TX_POLL_8168, 0x40u);
    g_tx_next = (i + 1u) % TX_COUNT;
    return 0;
}

int rtl8169_receive(uint8_t *frame, uint32_t max)
{
    uint32_t i = g_rx_next, status, len, k;

    if (!g_ready || (g_rx[i].opts1 & D_OWN))
        return 0;
    barrier();
    status = g_rx[i].opts1;
    len = status & (g_is_8139 ? 0x1FFFu : 0x3FFFu);
    if ((status & D_RX_ERROR) || (status & (D_FIRST | D_LAST)) !=
        (D_FIRST | D_LAST) || len < 18u || len - 4u > max)
        len = 0u;                               /* drop it */
    else
        len -= 4u;                              /* the CRC */
    for (k = 0u; k < len; ++k)
        frame[k] = g_rx_buf[i][k];
    give_rx(i);
    g_rx_next = (i + 1u) % RX_COUNT;
    w16(REG_ISR, 0xFFFFu);
    return (int)len;
}

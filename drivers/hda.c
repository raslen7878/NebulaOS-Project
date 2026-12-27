/* Intel HD Audio: step 1 (find the PCI function) and step 2 (reset, list codecs). */
#include "../include/types.h"
#include "../include/io.h"
#include "../include/serial.h"
#include "../include/hda.h"

#define HDA_GCTL     0x08   /* bit 0: CRST (0 = controller in reset) */
#define HDA_STATESTS 0x0E   /* bit n: a codec is present at address n */

static volatile uint8_t *g_regs;

static uint32_t rd32(uint32_t r) { return *(volatile uint32_t *)(g_regs + r); }
static uint16_t rd16(uint32_t r) { return *(volatile uint16_t *)(g_regs + r); }
static void wr32(uint32_t r, uint32_t v) { *(volatile uint32_t *)(g_regs + r) = v; }
static void wr16(uint32_t r, uint16_t v) { *(volatile uint16_t *)(g_regs + r) = v; }

static void delay_us(uint32_t us)          /* port 0x80 write takes about 1 us */
{
    while (us--)
        outb(0, 0x80);
}

static uint32_t cfg_read(uint32_t bdf, uint32_t off)
{
    outl(0x80000000u | (bdf << 8) | off, 0xCF8);
    return inl(0xCFC);
}

static void cfg_write(uint32_t bdf, uint32_t off, uint32_t v)
{
    outl(0x80000000u | (bdf << 8) | off, 0xCF8);
    outl(v, 0xCFC);
}

/* class 04.03 = HD Audio. Intel wins over others (e.g. a GPU's HDMI audio). */
static int find_controller(uint32_t *out)
{
    uint32_t bdf, id;
    int found = -1;

    for (bdf = 0; bdf < 0x10000u; bdf++) {
        id = cfg_read(bdf, 0x00);
        if ((id & 0xFFFFu) == 0xFFFFu || (cfg_read(bdf, 0x08) >> 16) != 0x0403u)
            continue;
        if (found == 0 && (id & 0xFFFFu) != 0x8086u)
            continue;
        *out = bdf;
        found = 0;
        if ((id & 0xFFFFu) == 0x8086u)
            break;
    }
    return found;
}

static int wait_crst(uint32_t want)
{
    uint32_t i;
    for (i = 0; i < 100000u; i++) {
        if ((rd32(HDA_GCTL) & 1u) == want)
            return 0;
        delay_us(1);
    }
    return -1;
}

int hda_init(void)
{
    uint32_t bdf, id, bar, i;
    uint16_t codecs;

    if (find_controller(&bdf) != 0) {
        serial_write_line("[hda] no HD Audio controller");
        return -1;
    }
    id = cfg_read(bdf, 0x00);
    bar = cfg_read(bdf, 0x10);
    serial_write("[hda] controller id (device:vendor) "); serial_write_hex(id);
    serial_write(" BAR0 "); serial_write_hex(bar);
    serial_write_line("");

    /* need a memory BAR below 4 GB and outside the 1-2 GB user window */
    if ((bar & 1u) || ((bar & 0x6u) == 0x4u && cfg_read(bdf, 0x14) != 0) ||
        !(bar & ~0xFu) || ((bar >= 0x40000000u) && (bar < 0x80000000u))) {
        serial_write_line("[hda] unusable BAR0");
        return -1;
    }
    g_regs = (volatile uint8_t *)(bar & ~0xFu);

    /* memory space + bus master; status bits are write-1-to-clear, so write 0 there */
    cfg_write(bdf, 0x04, (cfg_read(bdf, 0x04) & 0xFFFFu) | 0x6u);

    wr16(HDA_STATESTS, 0x7FFF);                 /* clear old presence bits */
    wr32(HDA_GCTL, rd32(HDA_GCTL) & ~1u);
    if (wait_crst(0) != 0)
        goto timeout;
    delay_us(200);
    wr32(HDA_GCTL, rd32(HDA_GCTL) | 1u);
    if (wait_crst(1) != 0)
        goto timeout;
    delay_us(1000);                             /* codecs need >= 521 us to report */

    codecs = rd16(HDA_STATESTS) & 0x7FFFu;
    for (i = 0; i < 15; i++)
        if (codecs & (1u << i)) {
            serial_write("[hda] codec at address "); serial_write_dec(i);
            serial_write_line("");
        }
    if (!codecs) {
        serial_write_line("[hda] no codec answered");
        return -1;
    }
    serial_write_line("[hda] ready");
    return 0;
timeout:
    serial_write_line("[hda] reset timeout");
    return -1;
}

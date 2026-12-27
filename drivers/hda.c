/* Intel HD Audio: step 1 (find the PCI function) and step 2 (reset, list codecs). */
#include "../include/types.h"
#include "../include/io.h"
#include "../include/serial.h"
#include "../include/hda.h"

#define HDA_GCTL     0x08   /* bit 0: CRST (0 = controller in reset) */
#define HDA_STATESTS 0x0E   /* bit n: a codec is present at address n */
#define HDA_ICOI     0x60   /* immediate command out */
#define HDA_ICII     0x64   /* immediate response in */
#define HDA_ICIS     0x68   /* bit 0: busy, bit 1: response valid (write 1 to clear) */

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

/* One command, one answer. verb = 12-bit verb id, data = 8-bit payload. */
static int codec_command(uint32_t cad, uint32_t nid, uint32_t verb, uint32_t data,
                         uint32_t *answer)
{
    uint32_t i;

    for (i = 0; (rd16(HDA_ICIS) & 1u) && i < 1000u; i++)
        delay_us(1);
    if (rd16(HDA_ICIS) & 1u)
        return -1;
    wr16(HDA_ICIS, 2);                          /* drop any old response */
    wr32(HDA_ICOI, (cad << 28) | (nid << 20) | (verb << 8) | data);
    wr16(HDA_ICIS, 1);                          /* send */
    for (i = 0; i < 1000u; i++) {
        if ((rd16(HDA_ICIS) & 3u) == 2u) {
            *answer = rd32(HDA_ICII);
            return 0;
        }
        delay_us(1);
    }
    return -1;
}

/* ---------------- step 4: output path ---------------- */
static uint32_t g_cad, g_afg_out_amp, g_afg_in_amp;
static uint8_t g_dacs[8];                  /* DACs that step 5 must feed */
static uint32_t g_ndacs, g_last_dac;

static uint32_t verb(uint32_t nid, uint32_t v, uint32_t data)
{
    uint32_t r = 0;
    if (codec_command(g_cad, nid, v, data, &r) != 0)
        return 0;
    return r;
}

static uint32_t param(uint32_t nid, uint32_t p) { return verb(nid, 0xF00, p); }

/* "set amplifier gain/mute" carries a 16-bit payload */
static void set_amp(uint32_t nid, uint32_t payload)
{
    verb(nid, 0x300 | (payload >> 8), payload & 0xFF);
}

/* unmute at 0 dB. wcaps bits: 1 = input amp, 2 = output amp, 3 = own amp caps */
static void unmute(uint32_t nid, uint32_t wcaps, uint32_t index)
{
    uint32_t caps;
    if (wcaps & 4u) {
        caps = (wcaps & 8u) ? param(nid, 0x12) : g_afg_out_amp;
        set_amp(nid, 0xB000u | (caps & 0x7Fu));
    }
    if (wcaps & 2u) {
        caps = (wcaps & 8u) ? param(nid, 0x0D) : g_afg_in_amp;
        set_amp(nid, 0x7000u | (index << 8) | (caps & 0x7Fu));
    }
}

/* Follow connections from nid down to a DAC; set up every widget on the way. */
static int route(uint32_t nid, int depth)
{
    uint32_t wcaps = param(nid, 0x09), type = (wcaps >> 20) & 0xFu;
    uint32_t len, i, j, entry, prev = 0, n, index = 0;

    if (depth > 5)
        return -1;
    verb(nid, 0x705, 0);                           /* power state D0 */
    if (type == 0) {                               /* audio output = DAC */
        if (wcaps & 0x200u)                        /* digital (HDMI/SPDIF): skip */
            return -1;
        unmute(nid, wcaps, 0);
        g_last_dac = nid;
        for (i = 0; i < g_ndacs; i++)
            if (g_dacs[i] == nid)
                return 0;
        if (g_ndacs < sizeof(g_dacs))
            g_dacs[g_ndacs++] = (uint8_t)nid;
        return 0;
    }
    len = param(nid, 0x0E);
    if (len & 0x80u)                               /* long form: not handled */
        return -1;
    for (i = 0; i < (len & 0x7Fu); i++) {
        entry = (verb(nid, 0xF02, i & ~3u) >> (8 * (i & 3u))) & 0xFFu;
        n = entry & 0x7Fu;
        /* bit 7 set: the entry ends a range that starts after the previous one */
        for (j = ((entry & 0x80u) && prev) ? prev + 1 : n; j <= n; j++, index++)
            if (route(j, depth + 1) == 0) {
                if (type != 2 && (len & 0x7Fu) > 1)    /* a mixer has no selector */
                    verb(nid, 0x701, index);
                unmute(nid, wcaps, index);
                return 0;
            }
        prev = n;
    }
    return -1;
}

static int setup_codec(uint32_t cad)
{
    uint32_t sub, fg, fg_end, nid, end, wcaps, cfg, dev, pincap, found = 0;

    g_cad = cad;
    sub = param(0, 0x04);
    fg = (sub >> 16) & 0xFFu;
    fg_end = fg + (sub & 0xFFu);
    for (; fg < fg_end; fg++)
        if ((param(fg, 0x05) & 0xFFu) == 1u)       /* audio function group */
            break;
    if (fg >= fg_end)
        return -1;
    verb(fg, 0x705, 0);
    delay_us(1000);
    g_afg_out_amp = param(fg, 0x12);
    g_afg_in_amp = param(fg, 0x0D);

    sub = param(fg, 0x04);
    nid = (sub >> 16) & 0xFFu;
    end = nid + (sub & 0xFFu);
    for (; nid < end; nid++) {
        wcaps = param(nid, 0x09);
        if (((wcaps >> 20) & 0xFu) != 4u || (wcaps & 0x200u))
            continue;                              /* analog pins only */
        pincap = param(nid, 0x0C);
        cfg = verb(nid, 0xF1C, 0);
        dev = (cfg >> 20) & 0xFu;                  /* 0 line, 1 speaker, 2 headphone */
        if (!(pincap & 0x10u) || (cfg >> 30) == 1u || dev > 2u)
            continue;
        if (route(nid, 0) != 0)
            continue;
        verb(nid, 0x707, (dev == 2 && (pincap & 0x8u)) ? 0xC0 : 0x40);   /* output on */
        if (pincap & 0x10000u)
            verb(nid, 0x70C, 0x02);                /* EAPD: external amplifier on */
        serial_write("[hda]   output pin "); serial_write_dec(nid);
        serial_write(dev == 1 ? " (speaker)" : dev == 2 ? " (headphone)" : " (line out)");
        serial_write(" -> DAC "); serial_write_dec(g_last_dac);
        serial_write_line("");
        found++;
    }
    return found ? 0 : -1;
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

    if ((id & 0xFFFFu) == 0x8086u)
        cfg_write(bdf, 0x44, cfg_read(bdf, 0x44) & ~7u);   /* TCSEL = traffic class 0 */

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
            /* Get Parameter (0xF00), parameter 0 = vendor id, root node 0 */
            if (codec_command(i, 0, 0xF00, 0x00, &id) == 0) {
                serial_write("[hda]   vendor id "); serial_write_hex(id);
                serial_write_line("");
            } else {
                serial_write_line("[hda]   no answer to vendor id command");
            }
        }
    for (i = 0; i < 15 && !g_ndacs; i++)        /* first codec with an analog output */
        if (codecs & (1u << i))
            (void)setup_codec(i);
    if (codecs && !g_ndacs) {
        serial_write_line("[hda] no analog output path found");
        return -1;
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

/* ---------------- step 5: first sound (one DMA output stream) ---------------- */
#define SD_CTL   0x00
#define SD_STS   0x03
#define SD_LPIB  0x04
#define SD_CBL   0x08
#define SD_LVI   0x0C
#define SD_FMT   0x12
#define SD_BDPL  0x18
#define SD_BDPU  0x1C
#define FMT_48K_16_STEREO 0x0011u
#define STREAM_TAG 1u
#define HALF_BYTES 19200u                  /* 4800 frames = 48 periods, 0.1 s */

typedef struct { uint32_t addr, addr_hi, len, ioc; } bdl_entry_t;
static bdl_entry_t g_bdl[2] __attribute__((aligned(128)));
static int16_t g_pcm[HALF_BYTES] __attribute__((aligned(128)));   /* two halves */

static void wr8(uint32_t r, uint8_t v) { *(volatile uint8_t *)(g_regs + r) = v; }

/* fill one half, pad with silence; returns the bytes of real data */
static uint32_t refill(uint32_t half, hda_fill_t fill, void *ctx, int *eof)
{
    int16_t *dst = g_pcm + half * (HALF_BYTES / 2);
    uint32_t frames = HALF_BYTES / 4, done = 0, n, i;

    while (done < frames && !*eof) {
        n = fill(ctx, dst + 2 * done, frames - done);
        if (n == 0)
            *eof = 1;
        done += n;
    }
    for (i = 2 * done; i < 2 * frames; i++)
        dst[i] = 0;
    return done * 4;
}

static int stream_reset(uint32_t sd)
{
    uint32_t i;
    wr8(sd + SD_CTL, 0);
    wr8(sd + SD_CTL, 1);
    for (i = 0; i < 100000u && !(rd32(sd + SD_CTL) & 1u); i++)
        delay_us(1);
    wr8(sd + SD_CTL, 0);
    for (i = 0; i < 100000u && (rd32(sd + SD_CTL) & 1u); i++)
        delay_us(1);
    return (rd32(sd + SD_CTL) & 1u) ? -1 : 0;
}

/* Play 16-bit stereo at 48000 or 44100 Hz. fill() writes up to `frames` frames
 * and returns how many it wrote; 0 means end of data. Blocks until done. */
int hda_play(uint32_t rate, hda_fill_t fill, void *ctx)
{
    uint32_t sd, i, pos, last = 0, half = 0, idle = 0, played = 0, total = 0;
    uint32_t fmt = rate == 48000u ? 0x0011u : rate == 44100u ? 0x4011u : 0;
    uint16_t gcap;
    int eof = 0;

    if (!g_regs || !g_ndacs || !fmt)
        return -1;
    gcap = rd16(0x00);
    if (!(gcap >> 12))                     /* no output streams */
        return -1;
    sd = 0x80u + ((gcap >> 8) & 0xFu) * 0x20u;   /* first one follows the inputs */

    for (i = 0; i < 2; i++) {
        total += refill(i, fill, ctx, &eof);
        g_bdl[i].addr = (uint32_t)g_pcm + i * HALF_BYTES;   /* identity mapped */
        g_bdl[i].addr_hi = 0;
        g_bdl[i].len = HALF_BYTES;
        g_bdl[i].ioc = 0;
    }
    if (stream_reset(sd) != 0)
        return -1;
    wr32(sd + SD_BDPL, (uint32_t)g_bdl);
    wr32(sd + SD_BDPU, 0);
    wr32(sd + SD_CBL, 2 * HALF_BYTES);
    wr16(sd + SD_LVI, 1);
    wr16(sd + SD_FMT, (uint16_t)fmt);
    for (i = 0; i < g_ndacs; i++) {
        verb(g_dacs[i], 0x706, STREAM_TAG << 4);
        verb(g_dacs[i], 0x200 | (fmt >> 8), fmt & 0xFF);
    }
    __asm__ volatile("" ::: "memory");     /* buffers are written before DMA starts */
    wr8(sd + SD_CTL + 2, STREAM_TAG << 4);
    wr8(sd + SD_CTL, 2);                   /* RUN */

    while ((!eof || played < total) && idle < 2000000u) {
        pos = rd32(sd + SD_LPIB);
        if (pos == last) {
            idle++;
            delay_us(1);
            continue;
        }
        played += (pos + 2 * HALF_BYTES - last) % (2 * HALF_BYTES);
        last = pos;
        idle = 0;
        if (pos / HALF_BYTES != half) {    /* a half just finished: refill it */
            total += refill(half, fill, ctx, &eof);
            half ^= 1u;
        }
    }
    wr8(sd + SD_CTL, 0);                   /* stop */
    wr8(sd + SD_STS, 0x1C);
    return idle < 2000000u ? 0 : -1;
}

/* Stream a PCM WAV file from the filesystem to the HDA driver. */
#include "../include/types.h"
#include "../include/fs.h"
#include "../include/string.h"
#include "../include/hda.h"

typedef struct { int fd; uint32_t left, channels; } wav_t;

static int read_all(int fd, void *buf, uint32_t n)
{
    char *p = buf;
    while (n) {
        int got = fs_read(fd, p, (int)n);
        if (got <= 0)
            return -1;
        p += got;
        n -= (uint32_t)got;
    }
    return 0;
}

static uint32_t le32(const uint8_t *p)
{
    return p[0] | (p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* walk the RIFF chunks up to "data" */
static int wav_header(wav_t *w, uint32_t *rate)
{
    uint8_t h[16];
    uint32_t size, n, skip;
    int have_fmt = 0, tries;

    if (read_all(w->fd, h, 12) || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
        return -1;
    for (tries = 0; tries < 32; tries++) {
        if (read_all(w->fd, h, 8))
            return -1;
        size = le32(h + 4);
        if (!memcmp(h, "data", 4)) {
            w->left = size;
            return have_fmt ? 0 : -1;
        }
        skip = size + (size & 1u);         /* chunks are padded to even size */
        if (!memcmp(h, "fmt ", 4)) {
            if (size < 16 || size > 4096 || read_all(w->fd, h, 16))
                return -1;
            w->channels = h[2] | (h[3] << 8);
            *rate = le32(h + 4);
            if ((h[0] | (h[1] << 8)) != 1 || (h[14] | (h[15] << 8)) != 16 ||
                (w->channels != 1 && w->channels != 2))
                return -1;
            have_fmt = 1;
            skip -= 16;
        }
        if (skip > 0x100000u)
            return -1;
        while (skip) {
            n = skip > sizeof(h) ? sizeof(h) : skip;
            if (read_all(w->fd, h, n))
                return -1;
            skip -= n;
        }
    }
    return -1;
}

#define TAIL_BYTES 192000u                 /* 1 s of silence: margin to stop */
#define MAX_DATA   (64u * 1024u * 1024u)   /* about 6 minutes of stereo */

extern uintptr_t vmm_alloc_pages(uint32_t num_pages);
extern void vmm_free_pages(uintptr_t addr, uint32_t num_pages);

static uintptr_t g_buf;
static uint32_t g_pages;            /* the loaded song */

void wav_stop(void)
{
    hda_stop();                            /* DMA off before freeing */
    if (g_buf)
        vmm_free_pages(g_buf, g_pages);
    g_buf = g_pages = 0;
}

/* read the samples into one contiguous block, expanding mono to stereo */
static int wav_load(wav_t *w, uint32_t rate)
{
    uint32_t in = w->left & ~(w->channels * 2u - 1u), out, data, i, size;
    int16_t *pcm;

    if (!in || in > MAX_DATA / (3u - w->channels))
        return -1;
    out = in * (3u - w->channels);
    data = (out + 127u) & ~127u;
    size = data + TAIL_BYTES;
    g_pages = (size + 4095u) / 4096u;
    g_buf = vmm_alloc_pages(g_pages);
    /* 1-2 GB is user space, not identity mapped in every address space */
    if (!g_buf || g_buf + size > 0x40000000u)
        return -1;
    memset((void *)g_buf, 0, size);
    pcm = (int16_t *)g_buf;
    if (read_all(w->fd, pcm, in))
        return -1;
    if (w->channels == 1)                  /* in place, backwards */
        for (i = in / 2u; i-- > 0;)
            pcm[2 * i] = pcm[2 * i + 1] = pcm[i];
    return hda_start(rate, pcm, data, TAIL_BYTES);
}

int wav_play(const char *path)
{
    wav_t w;
    uint32_t rate = 0;
    int rc = -1;

    w.fd = fs_open(path);
    if (w.fd < 0)
        return -1;
    wav_stop();
    if (wav_header(&w, &rate) == 0)
        rc = wav_load(&w, rate);
    fs_close(w.fd);
    if (rc != 0)
        wav_stop();
    return rc;
}

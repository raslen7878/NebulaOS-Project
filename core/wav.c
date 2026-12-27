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

static uint32_t wav_fill(void *ctx, int16_t *out, uint32_t frames)
{
    wav_t *w = ctx;
    uint32_t bytes = frames * w->channels * 2, i;

    if (bytes > w->left)
        bytes = w->left - (w->left % (w->channels * 2));
    if (!bytes || read_all(w->fd, out, bytes) != 0)
        return 0;
    w->left -= bytes;
    frames = bytes / (w->channels * 2);
    if (w->channels == 1)                  /* mono to stereo, in place, backwards */
        for (i = frames; i-- > 0;)
            out[2 * i] = out[2 * i + 1] = out[i];
    return frames;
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

int wav_play(const char *path)
{
    wav_t w;
    uint32_t rate = 0;
    int rc = -1;

    w.fd = fs_open(path);
    if (w.fd < 0)
        return -1;
    if (wav_header(&w, &rate) == 0)
        rc = hda_play(rate, wav_fill, &w);
    fs_close(w.fd);
    return rc;
}

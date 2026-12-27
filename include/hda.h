#ifndef NEBULA_HDA_H
#define NEBULA_HDA_H
#include "types.h"
typedef uint32_t (*hda_fill_t)(void *ctx, int16_t *stereo, uint32_t frames);
int hda_init(void);   /* 0 = controller out of reset and an output path found */
int hda_play(uint32_t rate, hda_fill_t fill, void *ctx);
int wav_play(const char *path);   /* 16-bit PCM, mono/stereo, 44.1 or 48 kHz */
#endif

#ifndef NEBULA_HDA_H
#define NEBULA_HDA_H
#include "types.h"
enum { HDA_IDLE, HDA_PLAYING, HDA_PAUSED };
int hda_claimed_bdf(void);
int hda_init(void);   /* 0 = controller out of reset and an output path found */
int hda_start(uint32_t rate, const void *pcm, uint32_t data_bytes, uint32_t tail_bytes);
void hda_pause(void);
void hda_resume(void);
void hda_stop(void);
int hda_state(void);
void hda_progress(uint32_t *pos, uint32_t *len);
void hda_set_volume(int percent);
int hda_ready(void);       /* a sound card with an output was found */
/* a short beep; -1 if there is no card or something is already playing */
int hda_test_tone(void);
void hda_seek(uint32_t second);
int player_run(void);     /* -1: no framebuffer */
int wav_play(const char *path);   /* 16-bit PCM, mono/stereo, 44.1 or 48 kHz */
void wav_stop(void);              /* stop and free the song */
#endif

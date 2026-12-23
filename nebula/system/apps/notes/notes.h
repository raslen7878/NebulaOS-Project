#ifndef NEBULA_NOTES_H
#define NEBULA_NOTES_H

#include "../../include/types.h"

/* Full-screen notes app. Every note is a .txt file in /home/Documents/Notes. */
int  notes_open(void);                 /* 0 on success */
int  notes_is_open(void);
void notes_close(void);                /* saves unsaved changes first */
void notes_draw(void);                 /* repaint everything */
void notes_draw_update(void);          /* repaint only what changed */
void notes_handle_key(char key);
void notes_handle_click(uint32_t x, uint32_t y);

#endif

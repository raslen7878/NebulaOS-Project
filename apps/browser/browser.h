#ifndef NEBULA_BROWSER_H
#define NEBULA_BROWSER_H
#define BROWSER_W 760
#define BROWSER_H 520
typedef struct {
    void (*fill)(int x, int y, int w, int h, unsigned rgb, int alpha);
    void (*text)(int x, int y, const char *s, unsigned rgb, int bold);
    int  (*width)(const char *s, int bold);
    /* RGBA picture scaled to w x h; rows outside [top, bottom) are skipped */
    void (*image)(int x, int y, int w, int h, const unsigned char *rgba,
                  int iw, int ih, int top, int bottom);
} browser_gfx_t;
void browser_open(void);
void browser_draw(const browser_gfx_t *g, int x, int y, int w, int h);
void browser_click(int cx, int cy);   /* relative to the window */
int  browser_tick(void);              /* 1: something new to draw */
int  browser_key(char key);           /* 0: not used (Esc closes) */
#endif

#ifndef NEBULA_BROWSER_H
#define NEBULA_BROWSER_H
#define BROWSER_W 760
#define BROWSER_H 520
typedef struct {
    void (*fill)(int x, int y, int w, int h, unsigned rgb, int alpha);
    void (*text)(int x, int y, const char *s, unsigned rgb, int bold);
    int  (*width)(const char *s, int bold);
} browser_gfx_t;
void browser_open(void);
void browser_draw(const browser_gfx_t *g, int x, int y);
void browser_click(int cx, int cy);   /* relative to the window */
int  browser_key(char key);           /* 0: not used (Esc closes) */
#endif

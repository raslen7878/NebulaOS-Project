#ifndef CLOCK_APP_H
#define CLOCK_APP_H
#define CLOCK_W 640
#define CLOCK_H 460

typedef struct { int year, month, day, hour, min, sec; } clock_time_t;

typedef struct {
    void (*fill)(int x, int y, int w, int h, unsigned rgb, int alpha);
    void (*text)(int x, int y, const char *s, unsigned rgb, int bold);
    int  (*width)(const char *s, int bold);
} clock_gfx_t;

typedef struct {
    int tab, view_year, view_month;
    int al_hour, al_min, al_on, ringing, al_done;
    unsigned timer_set, timer_left, sw_total, last;  /* left/total: ticks */
    int timer_run, sw_run;
} clock_app_t;

void clock_init(clock_app_t *a, const clock_time_t *now);
void clock_change_month(clock_app_t *a, int delta);
/* call often (100 Hz ticks); returns 1 when the alarm or timer fires */
int  clock_tick(clock_app_t *a, const clock_time_t *now, unsigned ticks);
void clock_draw(const clock_app_t *a, const clock_time_t *now,
                const clock_gfx_t *g, int x, int y);
/* cx, cy are relative to the window */
void clock_click(clock_app_t *a, const clock_time_t *now, int cx, int cy);
#endif

#include "clock.h"

#define WHITE  0xF2EFFF
#define MUTED  0x9691AA
#define VIOLET 0xB57CF6
#define ACCENT 0x8B3FE8
#define CARD   0x2A2742

static const char *const wdays[] = {"Sunday","Monday","Tuesday","Wednesday",
    "Thursday","Friday","Saturday"};
static const char *const months[] = {"January","February","March","April","May",
    "June","July","August","September","October","November","December"};
static const char *const tabs[] = {"Calendar","World Clock","Alarm","Timer","Stopwatch"};

static int leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static int mdays(int y, int m) {
    static const int d[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    return d[m - 1] + (m == 2 && leap(y));
}
static int weekday(int y, int m, int d) {
    static const int t[] = {0,3,2,5,0,3,5,1,4,6,2,4};
    if (m < 3) y--;
    return (y + y/4 - y/100 + y/400 + t[m - 1] + d) % 7;
}

/* tiny string builder */
static char *cat(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *num(char *p, int v, int digits) {
    char t[12]; int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n < digits) t[n++] = '0';
    while (n) *p++ = t[--n];
    *p = 0; return p;
}
static void hms(char *b, int h, int m, int s) {
    b = cat(num(b, h, 2), ":"); b = cat(num(b, m, 2), ":"); num(b, s, 2);
}

static void box(const clock_gfx_t *g, int x, int y, int w, int h, unsigned c, int al) {
    /* rounded corners, radius 6 */
    static const int in[6] = {4,2,1,1,0,0};
    for (int i = 0; i < 6; i++) {
        g->fill(x + in[i], y + i, w - 2 * in[i], 1, c, al);
        g->fill(x + in[i], y + h - 1 - i, w - 2 * in[i], 1, c, al);
    }
    g->fill(x, y + 6, w, h - 12, c, al);
}
static void center(const clock_gfx_t *g, int x, int w, int y, const char *s, unsigned c, int b) {
    g->text(x + (w - g->width(s, b)) / 2, y, s, c, b);
}
static void button(const clock_gfx_t *g, int x, int y, int w, const char *s, int on) {
    box(g, x, y, w, 30, on ? ACCENT : CARD, 235);
    center(g, x, w, y + 8, s, WHITE, 1);
}

/* large seven-segment digits and colons */
static void big(const clock_gfx_t *g, int x, int y, const char *s, int k) {
    static const unsigned char seg[10] = {0x3F,0x06,0x5B,0x4F,0x66,0x6D,0x7D,0x07,0x7F,0x6F};
    for (; *s; s++) {
        if (*s == ':') {
            g->fill(x + k, y + 3 * k, k, k, WHITE, 255);
            g->fill(x + k, y + 7 * k, k, k, WHITE, 255);
            x += 4 * k; continue;
        }
        int m = seg[*s - '0'];
        if (m & 1)  g->fill(x + k, y, 3 * k, k, WHITE, 255);
        if (m & 2)  g->fill(x + 4 * k, y + k, k, 4 * k, WHITE, 255);
        if (m & 4)  g->fill(x + 4 * k, y + 6 * k, k, 4 * k, WHITE, 255);
        if (m & 8)  g->fill(x + k, y + 10 * k, 3 * k, k, WHITE, 255);
        if (m & 16) g->fill(x, y + 6 * k, k, 4 * k, WHITE, 255);
        if (m & 32) g->fill(x, y + k, k, 4 * k, WHITE, 255);
        if (m & 64) g->fill(x + k, y + 5 * k, 3 * k, k, WHITE, 255);
        x += 7 * k;
    }
}

/* age of the moon in hundredths of a day, 0 = new moon */
static int moon_age(int y, int m, int d) {
    int a = (14 - m) / 12, yy = y + 4800 - a, mm = m + 12 * a - 3;
    int jdn = d + (153 * mm + 2) / 5 + 365 * yy + yy/4 - yy/100 + yy/400 - 32045;
    return ((jdn - 2451550) * 100 - 26) % 2953;
}

void clock_change_month(clock_app_t *a, int delta) {
    a->view_month += delta;
    if (a->view_month < 1)  { a->view_month = 12; a->view_year--; }
    if (a->view_month > 12) { a->view_month = 1;  a->view_year++; }
}

void clock_init(clock_app_t *a, const clock_time_t *now) {
    a->view_year = now->year;
    a->view_month = now->month;
    if (!a->timer_set) {             /* first run */
        a->timer_set = a->timer_left = 5 * 6000;
        a->al_hour = 7;
    }
}

int clock_tick(clock_app_t *a, const clock_time_t *now, unsigned ticks) {
    unsigned d = ticks - a->last;
    int fired = 0;
    a->last = ticks;
    if (a->sw_run) a->sw_total += d;
    if (a->timer_run) {
        if (d >= a->timer_left) {
            a->timer_left = a->timer_set; a->timer_run = 0;
            a->ringing = 2; a->tab = 3; fired = 1;
        } else a->timer_left -= d;
    }
    if (a->al_on && now->hour == a->al_hour && now->min == a->al_min) {
        if (!a->al_done) { a->al_done = 1; a->ringing = 1; a->tab = 2; fired = 1; }
    } else a->al_done = 0;
    return fired;
}

static void draw_calendar(const clock_app_t *a, const clock_time_t *now,
                          const clock_gfx_t *g, int x, int y) {
    static const char *const moons[] = {"New Moon","Waxing Crescent","First Quarter",
        "Waxing Gibbous","Full Moon","Waning Gibbous","Last Quarter","Waning Crescent"};
    char s[64], *p;
    int h12 = now->hour % 12 ? now->hour % 12 : 12, i;

    box(g, x + 12, y + 96, 272, 154, CARD, 190);
    hms(s, now->hour, now->min, now->sec);
    big(g, x + 30, y + 112, s, 5);
    hms(s, h12, now->min, now->sec);
    cat(s + 8, now->hour < 12 ? " AM" : " PM");
    g->text(x + 30, y + 182, s, MUTED, 0);
    p = cat(s, wdays[weekday(now->year, now->month, now->day)]);
    p = cat(p, ", ");
    for (i = 0; i < 3; i++) *p++ = months[now->month - 1][i];
    p = cat(p, " "); p = num(p, now->day, 1); p = cat(p, ", "); num(p, now->year, 4);
    g->text(x + 30, y + 218, s, WHITE, 1);

    box(g, x + 12, y + 260, 272, 40, CARD, 190);
    g->text(x + 30, y + 273, "Local Time - UTC+1 (Tunis)", WHITE, 0);

    int age = moon_age(now->year, now->month, now->day);
    int doy = now->day;
    for (i = 1; i < now->month; i++) doy += mdays(now->year, i);
    box(g, x + 12, y + 308, 272, 56, CARD, 190);
    for (i = -14; i <= 14; i++) {          /* moon disc, one row at a time */
        int w = 0; while ((w + 1) * (w + 1) + i * i <= 196) w++;
        g->fill(x + 40 - w, y + 336 + i, 2 * w + 1, 1, 0x4A4660, 255);
        int t = w * (age < 1476 ? 1476 - 2 * age : 2 * age - 4429) / 1476;
        int from = age < 1476 ? t : -w, to = age < 1476 ? w : -t;
        if (to >= from) g->fill(x + 40 + from, y + 336 + i, to - from + 1, 1, 0xD8D4EA, 255);
    }
    g->text(x + 66, y + 319, moons[(age * 8 + 1476) / 2953 % 8], WHITE, 0);
    p = cat(s, "Day "); p = num(p, doy, 1); p = cat(p, " of "); num(p, 365 + leap(now->year), 1);
    g->text(x + 66, y + 339, s, MUTED, 0);

    box(g, x + 12, y + 372, 272, 40, CARD, 190);
    if (a->al_on) {
        p = cat(s, "Next Alarm: "); p = num(p, a->al_hour, 2); p = cat(p, ":");
        p = num(p, a->al_min, 2); cat(p, " (Daily)");
    } else cat(s, "Next Alarm: Off");
    g->text(x + 30, y + 385, s, WHITE, 0);

    /* month grid */
    p = cat(s, months[a->view_month - 1]); p = cat(p, " "); num(p, a->view_year, 4);
    g->text(x + 312, y + 108, s, VIOLET, 1);
    button(g, x + 480, y + 100, 28, "<", 0);
    button(g, x + 512, y + 100, 28, ">", 0);
    button(g, x + 552, y + 100, 68, "Today", 0);
    for (i = 0; i < 7; i++) {
        char wd[3] = {wdays[i][0], wdays[i][1], 0};
        center(g, x + 308 + i * 45, 42, y + 144, wd, MUTED, 1);
    }
    int col = weekday(a->view_year, a->view_month, 1), row = 0;
    for (i = 1; i <= mdays(a->view_year, a->view_month); i++) {
        int cx = x + 308 + col * 45, cy = y + 170 + row * 36;
        int today = i == now->day && a->view_month == now->month && a->view_year == now->year;
        if (today) box(g, cx + 3, cy - 2, 36, 32, ACCENT, 255);
        num(s, i, 1);
        center(g, cx, 42, cy + 7, s, today || (col > 0 && col < 6) ? WHITE : MUTED, today);
        if (++col == 7) { col = 0; row++; }
    }
    box(g, x + 308, y + 392, 316, 44, CARD, 190);
    g->text(x + 324, y + 407, "No events", MUTED, 0);
}

void clock_draw(const clock_app_t *a, const clock_time_t *now,
                const clock_gfx_t *g, int x, int y) {
    char s[32];
    int i;
    box(g, x, y, CLOCK_W, CLOCK_H, 0x141128, 205);     /* see-through background */
    g->text(x + 46, y + 12, "Clock & Calendar", WHITE, 1);
    g->text(x + CLOCK_W - 64, y + 12, "_", MUTED, 1);
    g->text(x + CLOCK_W - 24, y + 12, "X", WHITE, 1);
    g->fill(x, y + 40, CLOCK_W, 1, VIOLET, 90);
    for (i = 0; i < 5; i++)
        button(g, x + 12 + i * 110, y + 50, 104, tabs[i], a->tab == i);

    if (a->tab == 0) draw_calendar(a, now, g, x, y);
    else if (a->tab == 1) {
        static const char *const city[] = {"New York","London","Tunis","Cairo","Dubai","Tokyo"};
        static const int off[] = {-6,-1,0,1,3,8};      /* hours from Tunis, no DST */
        for (i = 0; i < 6; i++) {
            box(g, x + 120, y + 100 + i * 54, 400, 46, CARD, 190);
            g->text(x + 140, y + 116 + i * 54, city[i], WHITE, 1);
            hms(s, (now->hour + off[i] + 24) % 24, now->min, now->sec);
            g->text(x + 430, y + 116 + i * 54, s, VIOLET, 1);
        }
    } else if (a->tab == 2) {
        char *p = cat(num(s, a->al_hour, 2), ":"); num(p, a->al_min, 2);
        big(g, x + 224, y + 130, s, 8);
        button(g, x + 150, y + 250, 80, "Hour -", 0);
        button(g, x + 236, y + 250, 80, "Hour +", 0);
        button(g, x + 322, y + 250, 80, "Min -", 0);
        button(g, x + 408, y + 250, 80, "Min +", 0);
        button(g, x + 260, y + 300, 120, a->al_on ? "Alarm: On" : "Alarm: Off", a->al_on);
    } else {
        unsigned sec = a->tab == 3 ? (a->timer_left + 99) / 100 : a->sw_total / 100;
        hms(s, (int)(sec / 3600 % 100), (int)(sec / 60 % 60), (int)(sec % 60));
        big(g, x + 152, y + 130, s, 8);
        int run = a->tab == 3 ? a->timer_run : a->sw_run;
        button(g, x + 210, y + 260, 100, run ? "Pause" : "Start", 1);
        button(g, x + 330, y + 260, 100, "Reset", 0);
        if (a->tab == 3) {
            button(g, x + 210, y + 300, 100, "-1 min", 0);
            button(g, x + 330, y + 300, 100, "+1 min", 0);
        }
    }
    if (a->ringing)
        button(g, x + 170, y + 414, 300,
               a->ringing == 1 ? "ALARM! Click to stop" : "TIME IS UP! Click to stop", 1);
}

#define HIT(X, Y, W) (cx >= (X) && cx < (X) + (W) && cy >= (Y) && cy < (Y) + 30)

void clock_click(clock_app_t *a, const clock_time_t *now, int cx, int cy) {
    int i;
    if (a->ringing && HIT(170, 414, 300)) { a->ringing = 0; return; }
    for (i = 0; i < 5; i++)
        if (HIT(12 + i * 110, 50, 104)) { a->tab = i; return; }
    if (a->tab == 0) {
        if (HIT(480, 100, 28)) clock_change_month(a, -1);
        if (HIT(512, 100, 28)) clock_change_month(a, 1);
        if (HIT(552, 100, 68)) clock_init(a, now);
    } else if (a->tab == 2) {
        if (HIT(150, 250, 80)) a->al_hour = (a->al_hour + 23) % 24;
        if (HIT(236, 250, 80)) a->al_hour = (a->al_hour + 1) % 24;
        if (HIT(322, 250, 80)) a->al_min = (a->al_min + 59) % 60;
        if (HIT(408, 250, 80)) a->al_min = (a->al_min + 1) % 60;
        if (HIT(260, 300, 120)) a->al_on = !a->al_on;
    } else if (a->tab == 3) {
        if (HIT(210, 260, 100)) a->timer_run = !a->timer_run;
        if (HIT(330, 260, 100)) { a->timer_run = 0; a->timer_left = a->timer_set; }
        if (HIT(210, 300, 100) && a->timer_set > 6000)
            { a->timer_set -= 6000; a->timer_left = a->timer_set; a->timer_run = 0; }
        if (HIT(330, 300, 100) && a->timer_set < 99 * 6000)
            { a->timer_set += 6000; a->timer_left = a->timer_set; a->timer_run = 0; }
    } else if (a->tab == 4) {
        if (HIT(210, 260, 100)) a->sw_run = !a->sw_run;
        if (HIT(330, 260, 100)) { a->sw_run = 0; a->sw_total = 0; }
    }
}

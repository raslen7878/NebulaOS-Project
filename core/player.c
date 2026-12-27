/* Nebula Player: framebuffer UI. Keys: space n p s +/- q */
#include "../include/types.h"
#include "../include/framebuffer.h"
#include "../include/keyboard.h"
#include "../include/fs.h"
#include "../include/string.h"
#include "../include/vgacon.h"
#include "../include/hda.h"
#include "../include/mouse.h"
#include "../include/settings.h"

#define MAX_SONGS 16
static fs_dirent_t g_ents[64];
static char g_songs[MAX_SONGS][64];
static int g_n, g_cur;
#define g_vol g_settings.volume         /* shared with Settings */
static uint32_t OX, OY;
static int g_want;                 /* 1: go on to the next song when this one ends */
static int g_shuffle, g_repeat;    /* repeat: 0 off, 1 all, 2 one */

#define C(r,g,b) framebuffer_rgb(r,g,b)
#define BG    C(14,6,40)
#define PANEL C(24,11,62)
#define ACC   C(128,30,255)
#define DIM   C(56,34,110)
#define INK C(240,236,255)
#define GREY  C(160,145,200)

static void rect(int x, int y, int w, int h, uint32_t c) { framebuffer_fill_rect(OX + x, OY + y, w, h, c); }
static void text(int x, int y, const char *s, int scale, uint32_t c)
{
    char up[96];                               /* the font has no lowercase */
    int i;
    for (i = 0; s[i] && i < 95; i++)
        up[i] = (s[i] >= 'a' && s[i] <= 'z') ? s[i] - 32 : s[i];
    up[i] = 0;
    framebuffer_draw_text(OX + x, OY + y, up, scale, c);
}

/* triangle pointing right (dir 1) or left (dir -1), 16 px high */
static void tri(int x, int y, int dir)
{
    int i;
    for (i = 0; i < 16; i++) {
        int w = i < 8 ? i + 1 : 16 - i;
        rect(dir > 0 ? x : x + 12 - w * 3 / 2, y + i, w * 3 / 2, 1, C(240,236,255));
    }
}

static void disc(int cx, int cy, int r, uint32_t c)
{
    int x, y;
    for (y = -r; y <= r; y++) {
        for (x = 0; (x + 1) * (x + 1) + y * y <= r * r; x++) ;
        rect(cx - x, cy + y, 2 * x + 1, 1, c);
    }
}

/* rectangle with rounded corners, window coordinates */
static void round_rect(int x, int y, int w, int h, int r, uint32_t c)
{
    int i, dx;
    for (i = 0; i < r; i++) {
        for (dx = 0; (r - dx) * (r - dx) + (r - i) * (r - i) > r * r; dx++) ;
        rect(x + dx, y + i, w - 2 * dx, 1, c);
        rect(x + dx, y + h - 1 - i, w - 2 * dx, 1, c);
    }
    rect(x, y + r, w, h - 2 * r, c);
}

/* gradient and stars behind the window */
static void backdrop(void)
{
    int w = framebuffer_get_width(), h = framebuffer_get_height(), y, i;
    for (y = 0; y < h; y += 4)
        framebuffer_fill_rect(0, y, w, 4, C(4 + y * 40 / h, 2, 24 + y * 90 / h));
    for (i = 0; i < 180; i++)
        framebuffer_fill_rect((i * 7919u) % w, (i * 4013u + i * i * 31u) % h,
                              1 + (i % 9 == 0), 1 + (i % 9 == 0), C(190, 170, 255));
}

static void mmss(uint32_t sec, char *o)
{
    o[0] = '0' + sec / 600 % 10; o[1] = '0' + sec / 60 % 10; o[2] = ':';
    o[3] = '0' + sec % 60 / 10;  o[4] = '0' + sec % 10;      o[5] = 0;
}

static void scan(void)
{
    int i, n = fs_readdir("/", g_ents, 64), len;
    g_n = 0;
    for (i = 0; i < n && g_n < MAX_SONGS; i++) {
        len = (int)strlen(g_ents[i].name);
        if (len < 5 || len > 60 || g_ents[i].name[len - 4] != '.' ||
            (g_ents[i].name[len - 3] | 32) != 'w' || (g_ents[i].name[len - 2] | 32) != 'a' ||
            (g_ents[i].name[len - 1] | 32) != 'v')
            continue;
        g_songs[g_n][0] = '/';
        memcpy(g_songs[g_n] + 1, g_ents[i].name, len + 1);
        g_n++;
    }
}

static void draw_frame(void)
{
    int i, y;
    backdrop();
    round_rect(-2, -2, 964, 604, 18, ACC);
    round_rect(0, 0, 960, 600, 16, BG);
    text(24, 18, "Nebula Player", 2, INK);
    rect(2, 52, 956, 1, DIM);
    round_rect(14, 70, 150, 40, 10, ACC);
    text(28, 82, "Now Playing", 1, INK);
    text(28, 134, "Library", 1, GREY);
    text(24, 520, "NebulaOS", 2, INK);
    text(24, 546, "Beyond Limits", 1, GREY);
    /* cover art: planet with a ring */
    round_rect(190, 74, 220, 220, 14, PANEL);
    disc(300, 180, 62, C(70,25,170));
    disc(286, 166, 40, C(92,40,205));
    rect(214, 184, 172, 5, C(200,120,255));
    /* playlist */
    round_rect(694, 70, 250, 430, 14, PANEL);
    text(710, 86, "Playlist", 2, INK);
    for (i = 0; i < g_n; i++) {
        y = 122 + i * 23;
        if (i == g_cur) round_rect(700, y - 5, 238, 22, 6, ACC);
        text(712, y, g_songs[i] + 1, 1, i == g_cur ? INK : GREY);
    }
    text(920, 18, "X", 2, INK);
    if (!g_n) text(712, 122, "No .WAV files in /", 1, GREY);
    text(440, 110, g_n ? g_songs[g_cur] + 1 : "-", 2, INK);
    text(440, 150, "NebulaOS", 1, GREY);
    text(190, 540, "SPACE play/pause  N next  P prev  S stop  X shuffle  R repeat  +/- volume  Q quit", 1, GREY);
}

static void button(int cx, int r)
{
    disc(cx, 420, r, ACC);
    disc(cx, 420, r - 2, PANEL);
}

static void draw_status(void)
{
    uint32_t pos = 0, len = 0;
    int i, fill, st = hda_state();
    char t[6];

    hda_progress(&pos, &len);
    fill = len ? (int)(pos * 480u / len) : 0;
    rect(180, 325, 510, 50, BG);
    rect(190, 336, 480, 6, DIM);
    rect(190, 336, fill, 6, ACC);
    disc(190 + fill, 339, 8, INK);
    mmss(pos, t); text(190, 356, t, 1, INK);
    mmss(len, t); text(630, 356, t, 1, INK);
    button(330, 26); rect(321, 412, 3, 16, INK); tri(326, 412, -1);
    button(530, 26); tri(522, 412, 1); rect(536, 412, 3, 16, INK);
    button(430, 36);
    if (st == HDA_PLAYING) { rect(421, 408, 6, 24, INK); rect(433, 408, 6, 24, INK); }
    else tri(424, 412, 1);
    /* equalizer: decorative, moves only while playing */
    button(240, 22); text(224, 416, "SHF", 1, g_shuffle ? INK : GREY);
    button(620, 22);
    text(604, 416, g_repeat == 2 ? "RP1" : "RPT", 1, g_repeat ? INK : GREY);
    rect(440, 180, 240, 90, BG);
    for (i = 0; i < 24; i++) {
        int h = st == HDA_PLAYING ? 8 + (int)((pos * 37u + i * 29u) % 64u) : 6;
        rect(440 + i * 10, 268 - h, 6, h, ACC);
    }
    round_rect(190, 455, 480, 40, 10, PANEL);
    text(204, 471, "Volume", 1, GREY);
    rect(280, 473, 300, 5, DIM);
    rect(280, 473, g_vol * 3, 5, ACC);
    disc(280 + g_vol * 3, 475, 7, INK);
    mmss(0, t);
    t[0] = g_vol >= 100 ? '1' : ' '; t[1] = '0' + g_vol / 10 % 10; t[2] = '0' + g_vol % 10; t[3] = '%'; t[4] = 0;
    text(604, 471, t, 1, INK);
}

static void start(int i)
{
    if (!g_n) return;
    g_cur = (i + g_n) % g_n;
    g_want = 0;
    draw_frame();
    text(440, 300, "Loading...", 1, GREY);
    text(920, 18, "X", 2, INK);
    if (wav_play(g_songs[g_cur]) != 0) {
        rect(440, 300, 200, 12, BG);
        text(440, 300, "Cannot play this file", 1, C(255,110,130));
    } else {
        rect(440, 300, 200, 12, BG);
        hda_set_volume(settings_volume());
        g_want = 1;
    }
}

static int random_other(void)
{
    static uint32_t seed;
    uint32_t lo, hi;
    if (g_n < 2) return g_cur;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    seed = seed * 1103515245u + 12345u + lo;
    return (g_cur + 1 + (int)((seed >> 16) % (uint32_t)(g_n - 1))) % g_n;
}

/* the song ended by itself: what comes next? */
static void song_ended(void)
{
    g_want = 0;
    if (g_repeat == 2) start(g_cur);
    else if (g_shuffle) start(random_other());      /* shuffle never runs out */
    else if (g_cur + 1 < g_n || g_repeat == 1) start(g_cur + 1);
}

static int inside(int x, int y, int l, int t, int w, int h)
{
    return x >= l && y >= t && x < l + w && y < t + h;
}

/* turn a left click into the matching key, or 0 */
static char click_key(int x, int y)
{
    int i;
    x -= (int)OX; y -= (int)OY;
    if (inside(x, y, 218, 398, 44, 44)) return 'x';
    if (inside(x, y, 598, 398, 44, 44)) return 'r';
    if (inside(x, y, 910, 8, 40, 36)) return 'q';
    if (inside(x, y, 304, 394, 52, 52)) return 'p';
    if (inside(x, y, 394, 384, 72, 72)) return ' ';
    if (inside(x, y, 504, 394, 52, 52)) return 'n';
    if (inside(x, y, 270, 463, 320, 24)) {     /* volume bar */
        g_vol = x < 280 ? 0 : x > 580 ? 100 : (x - 280) / 3;
        g_settings.muted = 0;
        hda_set_volume(g_vol);
        return 'v';
    }
    if (inside(x, y, 190, 328, 480, 22)) {     /* progress bar: seek */
        uint32_t pos, len;
        hda_progress(&pos, &len);
        hda_seek((uint32_t)(x - 190) * len / 480u);
        return 'v';
    }
    for (i = 0; i < g_n; i++)
        if (inside(x, y, 700, 117 + i * 23, 238, 22)) {
            g_cur = i;
            return 'g';                        /* go: play this row */
        }
    return 0;
}

int player_run(void)
{
    char k;
    uint32_t pos, len, shown = ~0u;
    int st, last = -1, dirty = 1, mx, my, ox = -1, oy = -1;

    if (!framebuffer_is_available() || framebuffer_get_width() < 960 || framebuffer_get_height() < 600)
        return -1;
    OX = (framebuffer_get_width() - 960) / 2;
    OY = (framebuffer_get_height() - 600) / 2;
    scan();
    if (g_cur >= g_n) g_cur = 0;
    mouse_clear_cursor();
    draw_frame();
    (void)mouse_take_left_click(&mx, &my);     /* drop an old click */
    for (;;) {
        k = 0;
        mouse_poll();
        if (mouse_take_left_click(&mx, &my))
            k = click_key(mx, my);
        if (k || kbd_getchar_nonblock(&k) > 0) {
            mouse_clear_cursor();              /* lift it while drawing */
            if (k == 'g') start(g_cur);
            if (k == 'q') break;
            if (k == ' ') {
                if (hda_state() == HDA_PLAYING) hda_pause();
                else if (hda_state() == HDA_PAUSED) hda_resume();
                else start(g_cur);
            }
            if (k == 'x') g_shuffle = !g_shuffle;
            if (k == 'r') g_repeat = (g_repeat + 1) % 3;
            if (k == 'n') start(g_shuffle ? random_other() : g_cur + 1);
            if (k == 'p') start(g_cur - 1);
            if (k == 's') { g_want = 0; wav_stop(); }
            if ((k == '+' || k == '=') && g_vol < 100) {
                g_settings.muted = 0;
                hda_set_volume(g_vol = g_vol > 90 ? 100 : g_vol + 10);
            }
            if (k == '-' && g_vol > 0) {
                g_settings.muted = 0;
                hda_set_volume(g_vol = g_vol < 10 ? 0 : g_vol - 10);
            }
            dirty = 1;
        }
        if (g_want && hda_state() == HDA_IDLE) {
            mouse_clear_cursor();
            song_ended();
            dirty = 1;
        }
        hda_progress(&pos, &len);
        st = hda_state();
        mouse_get_position(&mx, &my);
        if (dirty || pos != shown || st != last) {
            mouse_clear_cursor();
            draw_status();
            mouse_draw_cursor();
            shown = pos; last = st; dirty = 0;
        }
        else if (mx != ox || my != oy) {
            mouse_clear_cursor();
            mouse_draw_cursor();
        }
        ox = mx; oy = my;
        __asm__ volatile("hlt");
    }
    settings_save();
    mouse_clear_cursor();
    vgacon_clear();              /* the music keeps playing */
    return 0;
}

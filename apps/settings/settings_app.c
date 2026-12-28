/* The Settings window.  Drawing, hovering and clicking all go through
 * hit(), so they share the same rectangles. */
#include <stddef.h>
#include "settings.h"
#include "../../include/settings.h"

#define BG      0x0C0820
#define SIDE    0x140C34
#define CARD    0x1C1244
#define CARD_HI 0x281A60
#define LINE    0x3E2A80
#define ACCENT  0x8B5CF6
#define SELECT  0x35206E
#define INK     0xF0ECFF
#define MUTED   0xA89CD2

#define TITLE_H 40
#define SIDE_W  190
#define ITEM_Y  54              /* first sidebar item */
#define ITEM_H  44
#define PX      (SIDE_W + 18)   /* page content */
#define PW      (SETTINGS_W - PX - 18)
#define ROW_Y(r) (TITLE_H + 54 + (r) * 60)
#define ROW_H   52
#define CHIP_W  78
#define CHIP_X(i, n) (PX + PW - 14 - ((n) - (i)) * (CHIP_W + 8) + 8)
#define SWITCH_W 52
#define SWITCH_X (PX + PW - 14 - SWITCH_W)
#define VOL_W   250
#define VOL_X   (PX + PW - 16 - VOL_W - 48)
#define RESET_Y (TITLE_H + 54 + 6 * 46 + 8)

/* what is under the pointer */
#define HIT_NONE   -1
#define HIT_NAV    100          /* + page */
#define HIT_CARD   200          /* + page */
#define HIT_ROW    300          /* + row * 10 + choice */
#define HIT_VOLUME 400
#define HIT_RESET  401

static const char *const names[SETTINGS_PAGES] = {
    "Home", "Appearance", "Desktop", "Notifications", "Time & Date",
    "Sound", "Network", "Screenshot", "System"
};
static const char *const icons[SETTINGS_PAGES] = {
    "set_home", "set_look", "set_desk", "set_bell", "set_time",
    "set_sound", "set_net", "pictures", "set_system"
};
static const char *const about[SETTINGS_PAGES] = {
    "", "Wallpaper, windows, motion", "Widgets, icons, dock",
    "Pop-ups and history", "Clock format and alarms", "Volume and test",
    "Cards and cable", "PrintScreen options",
    "Usage and reset"
};

typedef enum { ROW_SWITCH, ROW_CHOICE, ROW_BUTTONS, ROW_VOLUME, ROW_TEXT }
    row_kind_t;

typedef struct {
    row_kind_t kind;
    const char *title, *hint;
    int *value;                 /* switch and choice */
    int n;                      /* choices or buttons */
    const char *labels[3];
    int values[3];              /* what each choice stores */
    settings_action_t actions[2];
} row_t;

#define SWITCH(t, h, v) { ROW_SWITCH, t, h, &g_settings.v, 0, {0}, {0}, {0} }

static const row_t look_rows[] = {
    { ROW_CHOICE, "Window background", "How see-through windows are",
      &g_settings.clarity, 3, { "Glass", "Dim", "Solid" }, { 0, 1, 2 }, {0} },
    SWITCH("Animations", "Windows, menu and this app", animations),
    { ROW_BUTTONS, "Wallpaper", "A BMP, PNG or JPG picture", NULL, 2,
      { "Choose...", "Default" }, {0},
      { SETTINGS_PICK_WALLPAPER, SETTINGS_DEFAULT_WALLPAPER } },
};
static const row_t desk_rows[] = {
    SWITCH("Clock", "The big clock on the right", show_clock),
    SWITCH("System monitor", "CPU, memory and disk", show_stats),
    SWITCH("Notification list", "The card under the monitor", show_card),
    SWITCH("Desktop icons", "Home, Terminal and Trash", show_icons),
    SWITCH("Centre logo", "NebulaOS on the wallpaper", show_logo),
    SWITCH("Dock zoom", "Icons grow under the pointer", dock_zoom),
};
static const row_t notify_rows[] = {
    SWITCH("Pop-ups", "Show new notifications", popups),
    { ROW_CHOICE, "Pop-up time", "How long it stays",
      &g_settings.popup_secs, 3, { "3 s", "5 s", "10 s" }, { 3, 5, 10 }, {0} },
    { ROW_BUTTONS, "History", "Empty the list", NULL, 1, { "Clear" }, {0},
      { SETTINGS_CLEAR_NOTIFY } },
};
static const row_t time_rows[] = {
    { ROW_CHOICE, "Clock format", "Top bar, widget, notifications",
      &g_settings.hour12, 2, { "24 h", "12 h" }, { 0, 1 }, {0} },
    { ROW_TEXT, "", "", NULL, 0, {0}, {0}, {0} },    /* time and date */
    { ROW_BUTTONS, "Alarm and timer", "In the Clock app", NULL, 1, { "Open" },
      {0}, { SETTINGS_OPEN_CLOCK } },
};
static const row_t sound_rows[] = {
    { ROW_VOLUME, "Volume", "Click the bar", NULL, 0, {0}, {0}, {0} },
    SWITCH("Mute", "Silence all sound", muted),
    { ROW_BUTTONS, "Test sound", "A short beep", NULL, 1, { "Play" }, {0},
      { SETTINGS_TEST_SOUND } },
};

static const row_t shot_rows[] = {
    SWITCH("Ask every time", "Show the options first", shot_ask),
    { ROW_CHOICE, "Capture", "What to take",
      &g_settings.shot_mode, 3, { "Screen", "Window", "Region" }, { 0, 1, 2 },
      {0} },
    { ROW_CHOICE, "Delay", "Wait before taking it",
      &g_settings.shot_delay, 3, { "None", "3 s", "5 s" }, { 0, 1, 2 }, {0} },
    SWITCH("Mouse pointer", "Show it in the picture", shot_pointer),
};

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

static const row_t *rows_of(int page, int *count)
{
    switch (page) {
    case SETTINGS_LOOK:   *count = COUNT(look_rows);   return look_rows;
    case SETTINGS_DESK:   *count = COUNT(desk_rows);   return desk_rows;
    case SETTINGS_NOTIFY: *count = COUNT(notify_rows); return notify_rows;
    case SETTINGS_TIME:   *count = COUNT(time_rows);   return time_rows;
    case SETTINGS_SOUND:  *count = COUNT(sound_rows);  return sound_rows;
    case SETTINGS_SHOT:   *count = COUNT(shot_rows);   return shot_rows;
    default:              *count = 0;                  return NULL;
    }
}

/* ---------- animation state ---------- */

#define ROWS_MAX 6
static struct {
    int page;                   /* the page being shown */
    int hover;
    int shown;                  /* 0..256: how far the page has slid in */
    int pill;                   /* y of the sidebar highlight */
    int knob[ROWS_MAX];         /* 0..256: switch positions */
    uint32_t tick;
} st = { 0, HIT_NONE, 256, ITEM_Y, {0}, 0u };

static void snap_switches(int page)
{
    int n, i;
    const row_t *r = rows_of(page, &n);
    for (i = 0; i < n; ++i)
        if (r[i].kind == ROW_SWITCH)
            st.knob[i] = *r[i].value ? 256 : 0;
}

void settings_app_reset(int page, uint32_t now)
{
    st.page = page;
    st.hover = HIT_NONE;
    st.shown = 256;
    st.pill = ITEM_Y + page * ITEM_H;
    st.tick = now;
    snap_switches(page);
}

static int towards(int value, int target, int step)
{
    if (value < target)
        return value + step < target ? value + step : target;
    return value - step > target ? value - step : target;
}

static void home_card(int page, int *x, int *y, int *w, int *h)
{
    int i = page - 1;
    *w = (PW - 10) / 2;
    *h = 78;
    *x = PX + (i % 2) * (*w + 10);
    *y = TITLE_H + 126 + (i / 2) * (*h + 8);
}

static int inside(int cx, int cy, int x, int y, int w, int h)
{
    return cx >= x && cx < x + w && cy >= y && cy < y + h;
}

static int hit(int page, int cx, int cy)
{
    const row_t *r;
    int i, c, n, x, y, w, h;

    for (i = 0; i < SETTINGS_PAGES; ++i)
        if (inside(cx, cy, 16, ITEM_Y + i * ITEM_H, SIDE_W - 24, ITEM_H - 6))
            return HIT_NAV + i;
    if (page == SETTINGS_HOME) {
        for (i = 1; i < SETTINGS_PAGES; ++i) {
            home_card(i, &x, &y, &w, &h);
            if (inside(cx, cy, x, y, w, h))
                return HIT_CARD + i;
        }
        return HIT_NONE;
    }
    if (page == SETTINGS_SYSTEM &&
        inside(cx, cy, CHIP_X(0, 1) - 60, RESET_Y, CHIP_W + 60, 32))
        return HIT_RESET;
    r = rows_of(page, &n);
    for (i = 0; i < n; ++i) {
        y = ROW_Y(i);
        if (r[i].kind == ROW_SWITCH) {
            if (inside(cx, cy, PX, y, PW, ROW_H))      /* the whole row */
                return HIT_ROW + i * 10;
        } else if (r[i].kind == ROW_VOLUME) {
            if (inside(cx, cy, VOL_X - 10, y + 8, VOL_W + 20, ROW_H - 16))
                return HIT_VOLUME;
        } else {
            for (c = 0; c < r[i].n; ++c)
                if (inside(cx, cy, CHIP_X(c, r[i].n), y + 11, CHIP_W, 30))
                    return HIT_ROW + i * 10 + c;
        }
    }
    return HIT_NONE;
}

int settings_app_tick(int page, int cx, int cy, uint32_t now, int animate)
{
    int changed = 0, n, i, step, pill, hover;
    const row_t *r;
    uint32_t passed = now - st.tick;

    st.tick = now;
    step = passed > 16u ? 16 : (int)passed;
    if (page != st.page) {
        st.page = page;
        st.shown = animate ? 0 : 256;
        snap_switches(page);
        step = 0;
        changed = 1;
    }
    if (st.shown < 256 && step) {
        st.shown = towards(st.shown, 256, step * 16);
        changed = 1;
    }
    pill = ITEM_Y + page * ITEM_H;
    if (st.pill != pill && (step || !animate)) {
        int gap = st.pill > pill ? st.pill - pill : pill - st.pill;
        int move = gap * step / 8;
        st.pill = animate ? towards(st.pill, pill, move < 2 ? 2 : move) : pill;
        changed = 1;
    }
    r = rows_of(page, &n);
    for (i = 0; i < n; ++i) {
        int target;
        if (r[i].kind != ROW_SWITCH)
            continue;
        target = *r[i].value ? 256 : 0;
        if (st.knob[i] != target && (step || !animate)) {
            st.knob[i] = animate ? towards(st.knob[i], target, step * 32)
                                 : target;
            changed = 1;
        }
    }
    hover = hit(page, cx, cy);
    if (hover != st.hover) {
        st.hover = hover;
        changed = 1;
    }
    return changed;
}

/* ---------- drawing ---------- */

static void panel(const settings_gfx_t *g, int x, int y, int w, int h,
                  unsigned fill, unsigned edge)
{
    g->fill(x, y, w, h, 12, edge, 255);
    g->fill(x + 1, y + 1, w - 2, h - 2, 11, fill, 255);
}

static void chip(const settings_gfx_t *g, int x, int y, const char *s, int on,
                 int hover)
{
    g->fill(x, y, CHIP_W, 30, 15, on || hover ? ACCENT : LINE, 255);
    g->fill(x + 1, y + 1, CHIP_W - 2, 28, 14,
            on ? ACCENT : hover ? SELECT : BG, 255);
    g->text(x + (CHIP_W - g->width(s, on)) / 2, y + 8, CHIP_W, s,
            on || hover ? INK : MUTED, on);
}

/* between two colours, at t / 256 */
static unsigned mix(unsigned a, unsigned b, int t)
{
    unsigned out = 0u, shift;
    for (shift = 0u; shift <= 16u; shift += 8u) {
        int x = (int)((a >> shift) & 255u), y = (int)((b >> shift) & 255u);
        out |= (unsigned)(x + (y - x) * t / 256) << shift;
    }
    return out;
}

static void toggle(const settings_gfx_t *g, int x, int y, int t)
{
    g->fill(x, y, SWITCH_W, 28, 14, mix(LINE, ACCENT, t), 255);
    g->fill(x + 3 + (SWITCH_W - 28) * t / 256, y + 3, 22, 22, 11,
            mix(MUTED, INK, t), 255);
}

static void number(char *out, int v, const char *suffix)
{
    char tmp[12];
    int n = 0, k = 0;
    if (v < 0) {
        out[0] = '-';
        out[1] = '-';
        out[2] = '\0';
        return;
    }
    do { tmp[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 11);
    while (n)
        out[k++] = tmp[--n];
    while (*suffix)
        out[k++] = *suffix++;
    out[k] = '\0';
}

/* one line of the System and Network pages */
static void fact(const settings_gfx_t *g, int ox, int oy, int n,
                 const char *name, const char *value)
{
    int y = oy + TITLE_H + 54 + n * 46;
    panel(g, ox + PX, y, PW, 40, CARD, LINE);
    g->text(ox + PX + 16, y + 13, 200, name, MUTED, 0);
    g->text(ox + PX + PW - 16 - g->width(value, 1), y + 13, 300, value,
            INK, 1);
}

static void draw_row(const settings_gfx_t *g, int ox, int oy, int i,
                     const row_t *r, const settings_info_t *info)
{
    int y = oy + ROW_Y(i), c, x, w;
    int over = st.hover >= HIT_ROW + i * 10 && st.hover < HIT_ROW + i * 10 + 10;
    const char *title = r->title, *hint = r->hint;
    char text[16];

    if (r->kind == ROW_TEXT) {
        title = info->time;
        hint = info->date;
    }
    if (r->actions[0] == SETTINGS_TEST_SOUND && !info->sound_card)
        hint = "No sound card found";
    over = over && r->kind == ROW_SWITCH;
    panel(g, ox + PX, y, PW, ROW_H, over ? CARD_HI : CARD,
          over ? ACCENT : LINE);
    g->text(ox + PX + 16, y + 8, 250, title, INK, 1);
    g->text(ox + PX + 16, y + 29, 250, hint, MUTED, 0);

    if (r->kind == ROW_SWITCH) {
        toggle(g, ox + SWITCH_X, y + 12, st.knob[i]);
    } else if (r->kind == ROW_VOLUME) {
        x = ox + VOL_X;
        w = VOL_W * g_settings.volume / 100;
        g->fill(x, y + 23, VOL_W, 6, 3, LINE, 255);
        if (w >= 6)
            g->fill(x, y + 23, w, 6, 3, g_settings.muted ? MUTED : ACCENT, 255);
        c = st.hover == HIT_VOLUME ? 18 : 14;
        g->fill(x + w - c / 2, y + 26 - c / 2, c, c, c / 2, INK, 255);
        number(text, g_settings.volume, "%");
        g->text(x + VOL_W + 14, y + 18, 44, text, INK, 1);
    } else {
        for (c = 0; c < r->n; ++c)
            chip(g, ox + CHIP_X(c, r->n), y + 11, r->labels[c],
                 r->kind == ROW_CHOICE && *r->value == r->values[c],
                 st.hover == HIT_ROW + i * 10 + c);
    }
}

static void draw_home(const settings_gfx_t *g, int ox, int oy)
{
    int i, x, y, w, h;

    panel(g, ox + PX, oy + TITLE_H + 8, PW, 110, SIDE, LINE);
    g->icon("brand", ox + PX + (PW - 144) / 2, oy + TITLE_H + 12, 144, 102);
    for (i = 1; i < SETTINGS_PAGES; ++i) {
        int over = st.hover == HIT_CARD + i;
        home_card(i, &x, &y, &w, &h);
        x += ox;
        y += oy - (over ? 2 : 0);               /* lifts under the pointer */
        panel(g, x, y, w, h, over ? CARD_HI : CARD, over ? ACCENT : LINE);
        g->icon(icons[i], x + 14, y + 22, 34, 34);
        g->text(x + 60, y + 20, w - 84, names[i], INK, 1);
        g->text(x + 60, y + 44, w - 70, about[i], MUTED, 0);
        g->text(x + w - 22, y + 20, 14, ">", over ? INK : ACCENT, 1);
    }
}

static void draw_page(int page, const settings_info_t *info,
                      const settings_gfx_t *g, int ox, int oy)
{
    char text[40];
    const row_t *r;
    int i, n;

    if (page == SETTINGS_HOME) {
        draw_home(g, ox, oy);
        return;
    }
    g->text(ox + PX, oy + TITLE_H + 20, PW, names[page], INK, 1);
    r = rows_of(page, &n);
    for (i = 0; i < n; ++i)
        draw_row(g, ox, oy, i, &r[i], info);

    if (page == SETTINGS_NOTIFY) {
        number(text, info->notifications, " in the list");
        g->text(ox + PX, oy + ROW_Y(3) + 8, PW, text, MUTED, 0);
    } else if (page == SETTINGS_NETWORK) {
        fact(g, ox, oy, 0, "Wired card", info->net_card);
        fact(g, ox, oy, 1, "MAC address", info->net_mac);
        fact(g, ox, oy, 2, "Cable", info->net_cable);
        fact(g, ox, oy, 3, "Wi-Fi", info->wifi);
        g->text(ox + PX, oy + TITLE_H + 250, PW,
                "Sending and receiving data is not supported yet.", MUTED, 0);
    } else if (page == SETTINGS_SYSTEM) {
        fact(g, ox, oy, 0, "System", "NebulaOS, x86 32-bit");
        fact(g, ox, oy, 1, "User", info->user);
        number(text, info->screen_w, " x ");
        for (i = 0; text[i]; ++i)
            ;
        number(text + i, info->screen_h, "");
        fact(g, ox, oy, 2, "Screen", text);
        number(text, info->cpu, " %");
        fact(g, ox, oy, 3, "CPU in use", text);
        number(text, info->ram, " %");
        fact(g, ox, oy, 4, "Memory in use", text);
        number(text, info->disk, " %");
        fact(g, ox, oy, 5, info->disk_in_ram ? "RAM disk in use"
                                             : "Disk in use", text);
        g->text(ox + PX, oy + RESET_Y + 9, 300, "Back to the first settings",
                MUTED, 0);
        chip(g, ox + CHIP_X(0, 1), oy + RESET_Y, "Reset", 0,
             st.hover == HIT_RESET);
    }
}

void settings_app_draw(int page, const settings_info_t *info,
                       const settings_gfx_t *g, int ox, int oy)
{
    int i, y, rest = 256 - st.shown, slide;

    g->fill(ox, oy, SETTINGS_W, SETTINGS_H, 12, LINE, 255);
    g->fill(ox + 1, oy + 1, SETTINGS_W - 2, SETTINGS_H - 2, 11, BG, 255);

    /* the page first: while it slides up, the title bar stays on top */
    slide = 28 * rest / 256 * rest / 256;
    draw_page(page, info, g, ox, oy + slide);
    if (rest)                               /* and it fades in */
        g->fill(ox + PX - 4, oy + TITLE_H, PW + 8, SETTINGS_H - TITLE_H - 2,
                0, BG, rest * 255 / 256);

    g->icon("settings", ox + 12, oy + 8, 24, 24);
    g->text(ox + 46, oy + 12, 200, "Settings", INK, 1);
    g->fill(ox + 1, oy + TITLE_H - 1, SETTINGS_W - 2, 1, 0, LINE, 255);

    panel(g, ox + 8, oy + TITLE_H + 6, SIDE_W - 8, SETTINGS_H - TITLE_H - 14,
          SIDE, LINE);
    if (st.hover >= HIT_NAV && st.hover < HIT_NAV + SETTINGS_PAGES &&
        st.hover - HIT_NAV != page)
        g->fill(ox + 16, oy + ITEM_Y + (st.hover - HIT_NAV) * ITEM_H,
                SIDE_W - 24, ITEM_H - 6, 10, CARD_HI, 255);
    g->fill(ox + 16, oy + st.pill, SIDE_W - 24, ITEM_H - 6, 10, SELECT, 255);
    g->fill(ox + 16, oy + st.pill + 9, 3, ITEM_H - 24, 1, ACCENT, 255);
    for (i = 0; i < SETTINGS_PAGES; ++i) {
        y = oy + ITEM_Y + i * ITEM_H;
        g->icon(icons[i], ox + 28, y + 7, 24, 24);
        g->text(ox + 62, y + 12, SIDE_W - 70, names[i],
                i == page ? INK : MUTED, i == page);
    }
    g->icon("launcher", ox + 34, oy + SETTINGS_H - 54, 30, 30);
    g->text(ox + 72, oy + SETTINGS_H - 47, 100, "NebulaOS", INK, 1);
}

/* ---------- clicks ---------- */

settings_action_t settings_app_click(int *page, int cx, int cy)
{
    const row_t *r;
    int h = hit(*page, cx, cy), n, i, c;

    if (h == HIT_NONE)
        return SETTINGS_NONE;
    if (h >= HIT_NAV && h < HIT_NAV + SETTINGS_PAGES) {
        *page = h - HIT_NAV;
        return SETTINGS_REDRAW;
    }
    if (h >= HIT_CARD && h < HIT_CARD + SETTINGS_PAGES) {
        *page = h - HIT_CARD;
        return SETTINGS_REDRAW;
    }
    if (h == HIT_RESET)
        return SETTINGS_RESET;
    if (h == HIT_VOLUME) {
        c = ((cx - VOL_X) * 20 + VOL_W / 2) / VOL_W * 5;
        g_settings.volume = c < 0 ? 0 : c > 100 ? 100 : c;
        g_settings.muted = 0;
        return SETTINGS_VOLUME;
    }
    r = rows_of(*page, &n);
    i = (h - HIT_ROW) / 10;
    c = (h - HIT_ROW) % 10;
    if (i < 0 || i >= n)
        return SETTINGS_NONE;
    if (r[i].kind == ROW_BUTTONS)
        return r[i].actions[c];
    if (r[i].kind == ROW_SWITCH)
        *r[i].value = !*r[i].value;
    else if (*r[i].value != r[i].values[c])
        *r[i].value = r[i].values[c];
    else
        return SETTINGS_NONE;
    return r[i].value == &g_settings.muted ? SETTINGS_VOLUME
                                           : SETTINGS_CHANGED;
}

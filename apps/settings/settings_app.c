/* The Settings window. Drawing and hit testing share the same numbers. */
#include "settings.h"
#include "../../include/settings.h"

#define BG      0x0C0820
#define SIDE    0x140C34
#define CARD    0x1C1244
#define LINE    0x3E2A80
#define ACCENT  0x8B5CF6
#define SELECT  0x35206E
#define INK   0xF0ECFF
#define MUTED   0xA89CD2

#define TITLE_H 40
#define SIDE_W  190
#define ITEM_Y  56              /* first sidebar item */
#define ITEM_H  46
#define PX      (SIDE_W + 18)   /* page content */
#define PW      (SETTINGS_W - PX - 18)

static const char *const names[SETTINGS_PAGES] = {
    "Home", "Appearance", "Notifications", "Time & Date", "System",
    "Network", "Sound"
};
static const char *const icons[SETTINGS_PAGES] = {
    "set_home", "set_look", "set_bell", "set_time", "set_system",
    "set_net", "set_sound"
};
static const char *const about[SETTINGS_PAGES] = {
    "", "Wallpaper, windows, motion", "Pop-ups and history",
    "Clock format and alarms", "Usage and system details", "Cards and cable",
    "Volume and test"
};

/* the choices of an option row: CHIP_W wide each, right aligned */
#define CHIP_W 78
#define CHIP_X(i, n) (PX + PW - 14 - ((n) - (i)) * (CHIP_W + 8) + 8)
#define ROW_Y(row) (TITLE_H + 56 + (row) * 70)
/* the volume bar, in the first row of the Sound page */
#define VOL_W 250
#define VOL_X (PX + PW - 16 - VOL_W - 48)

static void panel(const settings_gfx_t *g, int x, int y, int w, int h,
                  unsigned fill)
{
    g->fill(x, y, w, h, 12, LINE, 255);
    g->fill(x + 1, y + 1, w - 2, h - 2, 11, fill, 255);
}

static void centered(const settings_gfx_t *g, int x, int y, int w,
                     const char *s, unsigned color, int bold)
{
    g->text(x + (w - g->width(s, bold)) / 2, y, w, s, color, bold);
}

static void chip(const settings_gfx_t *g, int x, int y, const char *s, int on)
{
    g->fill(x, y, CHIP_W, 30, 15, on ? ACCENT : LINE, 255);
    g->fill(x + 1, y + 1, CHIP_W - 2, 28, 14, on ? ACCENT : BG, 255);
    centered(g, x, y + 8, CHIP_W, s, on ? INK : MUTED, on);
}

static void row(const settings_gfx_t *g, int ox, int oy, int n,
                const char *title, const char *hint)
{
    panel(g, ox + PX, oy + ROW_Y(n), PW, 60, CARD);
    g->text(ox + PX + 16, oy + ROW_Y(n) + 12, 250, title, INK, 1);
    g->text(ox + PX + 16, oy + ROW_Y(n) + 34, 250, hint, MUTED, 0);
}

static void choices(const settings_gfx_t *g, int ox, int oy, int r,
                    const char *const *labels, int n, int chosen)
{
    int i;
    for (i = 0; i < n; ++i)
        chip(g, ox + CHIP_X(i, n), oy + ROW_Y(r) + 15, labels[i], i == chosen);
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

/* one line of the System page */
static void fact(const settings_gfx_t *g, int ox, int oy, int n,
                 const char *name, const char *value)
{
    int y = oy + TITLE_H + 56 + n * 46;
    panel(g, ox + PX, y, PW, 40, CARD);
    g->text(ox + PX + 16, y + 13, 200, name, MUTED, 0);
    g->text(ox + PX + PW - 16 - g->width(value, 1), y + 13, 300, value,
            INK, 1);
}

/* the four cards of the Home page, two by two */
static void home_card(int i, int *x, int *y, int *w, int *h)
{
    *w = (PW - 12) / 2;
    *h = 110;
    *x = PX + (i % 2) * (*w + 12);
    *y = TITLE_H + 214 + (i / 2) * (*h + 12);
}

void settings_app_draw(int page, const settings_info_t *info,
                       const settings_gfx_t *g, int ox, int oy)
{
    static const char *const clarity[] = { "Glass", "Dim", "Solid" };
    static const char *const onoff[] = { "Off", "On" };
    static const char *const secs[] = { "3 s", "5 s", "10 s" };
    static const char *const format[] = { "24 h", "12 h" };
    char text[40];
    int i, x, y, w, h;

    g->fill(ox, oy, SETTINGS_W, SETTINGS_H, 12, LINE, 255);
    g->fill(ox + 1, oy + 1, SETTINGS_W - 2, SETTINGS_H - 2, 11, BG, 255);
    g->icon("settings", ox + 12, oy + 8, 24, 24);
    g->text(ox + 46, oy + 12, 200, "Settings", INK, 1);
    g->fill(ox + 1, oy + TITLE_H - 1, SETTINGS_W - 2, 1, 0, LINE, 255);

    panel(g, ox + 8, oy + TITLE_H + 6, SIDE_W - 8, SETTINGS_H - TITLE_H - 14,
          SIDE);
    for (i = 0; i < SETTINGS_PAGES; ++i) {
        y = oy + ITEM_Y + i * ITEM_H;
        if (i == page)
            g->fill(ox + 16, y, SIDE_W - 24, ITEM_H - 8, 10, SELECT, 255);
        g->icon(icons[i], ox + 26, y + 7, 24, 24);
        g->text(ox + 60, y + 12, SIDE_W - 68, names[i],
                i == page ? INK : MUTED, i == page);
    }
    g->icon("launcher", ox + 34, oy + SETTINGS_H - 58, 34, 34);
    g->text(ox + 76, oy + SETTINGS_H - 50, 100, "NebulaOS", INK, 1);

    if (page == SETTINGS_HOME) {
        panel(g, ox + PX, oy + TITLE_H + 6, PW, 194, SIDE);
        g->icon("brand", ox + PX + (PW - 240) / 2, oy + TITLE_H + 18, 240, 170);
        for (i = 0; i < 4; ++i) {
            home_card(i, &x, &y, &w, &h);
            x += ox;
            y += oy;
            panel(g, x, y, w, h, CARD);
            g->icon(icons[i + 1], x + 16, y + 20, 34, 34);
            g->text(x + 62, y + 30, w - 90, names[i + 1], INK, 1);
            g->text(x + w - 26, y + 30, 14, ">", ACCENT, 1);
            g->text(x + 16, y + 74, w - 28, about[i + 1], MUTED, 0);
        }
        return;
    }

    g->text(ox + PX, oy + TITLE_H + 22, PW, names[page], INK, 1);

    if (page == SETTINGS_LOOK) {
        row(g, ox, oy, 0, "Window background", "How see-through windows are");
        choices(g, ox, oy, 0, clarity, 3, g_settings.clarity);
        row(g, ox, oy, 1, "Animations", "Windows and start menu");
        choices(g, ox, oy, 1, onoff, 2, g_settings.animations);
        row(g, ox, oy, 2, "Wallpaper", "A BMP, PNG or JPG picture");
        chip(g, ox + CHIP_X(0, 2), oy + ROW_Y(2) + 15, "Choose...", 0);
        chip(g, ox + CHIP_X(1, 2), oy + ROW_Y(2) + 15, "Default", 0);
    } else if (page == SETTINGS_NOTIFY) {
        row(g, ox, oy, 0, "Pop-ups", "Show new notifications");
        choices(g, ox, oy, 0, onoff, 2, g_settings.popups);
        row(g, ox, oy, 1, "Pop-up time", "How long it stays");
        choices(g, ox, oy, 1, secs, 3, g_settings.popup_secs == 3 ? 0 :
                g_settings.popup_secs == 10 ? 2 : 1);
        number(text, info->notifications, " in the list");
        row(g, ox, oy, 2, "History", text);
        chip(g, ox + CHIP_X(0, 1), oy + ROW_Y(2) + 15, "Clear", 0);
    } else if (page == SETTINGS_TIME) {
        row(g, ox, oy, 0, "Clock format", "Top bar, widget, notifications");
        choices(g, ox, oy, 0, format, 2, g_settings.hour12);
        row(g, ox, oy, 1, info->time, info->date);
        row(g, ox, oy, 2, "Alarm and timer", "In the Clock app");
        chip(g, ox + CHIP_X(0, 1), oy + ROW_Y(2) + 15, "Open", 0);
    } else if (page == SETTINGS_SOUND) {
        row(g, ox, oy, 0, "Volume", "Click the bar");
        x = ox + VOL_X;
        y = oy + ROW_Y(0) + 27;
        w = VOL_W * g_settings.volume / 100;
        g->fill(x, y, VOL_W, 6, 3, LINE, 255);
        if (w >= 6)
            g->fill(x, y, w, 6, 3, g_settings.muted ? MUTED : ACCENT, 255);
        g->fill(x + w - 7, y - 4, 14, 14, 7, INK, 255);
        number(text, g_settings.volume, "%");
        g->text(x + VOL_W + 14, y - 5, 44, text, INK, 1);
        row(g, ox, oy, 1, "Mute", "Silence all sound");
        choices(g, ox, oy, 1, onoff, 2, g_settings.muted);
        row(g, ox, oy, 2, "Test sound",
            info->sound_card ? "A short beep" : "No sound card found");
        if (info->sound_card)
            chip(g, ox + CHIP_X(0, 1), oy + ROW_Y(2) + 15, "Play", 0);
    } else if (page == SETTINGS_NETWORK) {
        fact(g, ox, oy, 0, "Wired card", info->net_card);
        fact(g, ox, oy, 1, "MAC address", info->net_mac);
        fact(g, ox, oy, 2, "Cable", info->net_cable);
        fact(g, ox, oy, 3, "Wi-Fi", info->wifi);
        g->text(ox + PX, oy + TITLE_H + 250, PW,
                "Sending and receiving data is not supported yet.", MUTED, 0);
    } else {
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
    }
}

/* which of `n` chips of row `r` holds the point, or -1 */
static int chip_at(int r, int n, int cx, int cy)
{
    int i;
    if (cy < ROW_Y(r) + 15 || cy >= ROW_Y(r) + 45)
        return -1;
    for (i = 0; i < n; ++i)
        if (cx >= CHIP_X(i, n) && cx < CHIP_X(i, n) + CHIP_W)
            return i;
    return -1;
}

static settings_action_t set(int *field, int value)
{
    if (*field == value)
        return SETTINGS_NONE;
    *field = value;
    return SETTINGS_CHANGED;
}

settings_action_t settings_app_click(int *page, int cx, int cy)
{
    int i, x, y, w, h, c;

    if (cx >= 16 && cx < SIDE_W - 8 && cy >= ITEM_Y &&
        cy < ITEM_Y + SETTINGS_PAGES * ITEM_H) {
        *page = (cy - ITEM_Y) / ITEM_H;
        return SETTINGS_REDRAW;
    }
    switch (*page) {
    case SETTINGS_HOME:
        for (i = 0; i < 4; ++i) {
            home_card(i, &x, &y, &w, &h);
            if (cx >= x && cx < x + w && cy >= y && cy < y + h) {
                *page = i + 1;
                return SETTINGS_REDRAW;
            }
        }
        break;
    case SETTINGS_LOOK:
        if ((c = chip_at(0, 3, cx, cy)) >= 0)
            return set(&g_settings.clarity, c);
        if ((c = chip_at(1, 2, cx, cy)) >= 0)
            return set(&g_settings.animations, c);
        if ((c = chip_at(2, 2, cx, cy)) >= 0)
            return c ? SETTINGS_DEFAULT_WALLPAPER : SETTINGS_PICK_WALLPAPER;
        break;
    case SETTINGS_NOTIFY:
        if ((c = chip_at(0, 2, cx, cy)) >= 0)
            return set(&g_settings.popups, c);
        if ((c = chip_at(1, 3, cx, cy)) >= 0)
            return set(&g_settings.popup_secs, c == 0 ? 3 : c == 2 ? 10 : 5);
        if (chip_at(2, 1, cx, cy) == 0)
            return SETTINGS_CLEAR_NOTIFY;
        break;
    case SETTINGS_SOUND:
        if (cx >= VOL_X - 10 && cx <= VOL_X + VOL_W + 10 &&
            cy >= ROW_Y(0) + 12 && cy < ROW_Y(0) + 48) {
            c = ((cx - VOL_X) * 20 + VOL_W / 2) / VOL_W * 5;
            g_settings.volume = c < 0 ? 0 : c > 100 ? 100 : c;
            g_settings.muted = 0;
            return SETTINGS_VOLUME;
        }
        if ((c = chip_at(1, 2, cx, cy)) >= 0)
            return set(&g_settings.muted, c) ? SETTINGS_VOLUME : SETTINGS_NONE;
        if (chip_at(2, 1, cx, cy) == 0)
            return SETTINGS_TEST_SOUND;
        break;
    case SETTINGS_TIME:
        if ((c = chip_at(0, 2, cx, cy)) >= 0)
            return set(&g_settings.hour12, c);
        if (chip_at(2, 1, cx, cy) == 0)
            return SETTINGS_OPEN_CLOCK;
        break;
    default:
        break;
    }
    return SETTINGS_NONE;
}

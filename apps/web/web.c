/* A very small page renderer: one pass over the HTML, no DOM, one column. */
#include "web.h"
#include "js.h"
#include "../../include/framebuffer.h"
#include "../../include/ui_font.h"
#include "../../include/keyboard.h"

#define MARGIN 32
#define TOP    48
enum { BODY, H1, H2, P, A, STYLES };
static const char *const names[STYLES] = { "body", "h1", "h2", "p", "a" };
static uint32_t color[STYLES], back;
static char links[9][256];
static const char *buttons[9];      /* set when entry n runs JavaScript */
static int nlinks, x, y, line_h, scroll, space;
static char field[9];               /* set when entry n is a text field */
static int editing = -1;            /* the field being typed in */
#define FIELD_W 240
#define VALUE_MAX 200

static char low(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
/* does s start with the lower case word w? */
static int starts(const char *s, const char *w)
{
    while (*w)
        if (low(*s++) != *w++)
            return 0;
    return 1;
}
static int is_tag(const char *t, const char *w)
{
    int n = 0;
    while (w[n]) ++n;
    return starts(t, w) && (t[n] == '>' || t[n] == ' ' || t[n] == '/' ||
                            t[n] == '\n' || t[n] == '\r');
}
static int hex(char c)
{
    c = low(c);
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}
static void parse_color(const char *s, uint32_t *out)
{
    static const struct { const char *n; uint8_t r, g, b; } known[] = {
        {"white",255,255,255}, {"black",0,0,0}, {"red",200,30,30},
        {"green",20,130,50}, {"blue",30,70,200}, {"gray",110,110,110} };
    int v[6], n = 0, i;
    while (*s == ' ') ++s;
    if (*s == '#') {
        for (++s; n < 6 && hex(*s) >= 0; ++s) v[n++] = hex(*s);
        if (n == 6)
            *out = framebuffer_rgb(v[0]*16+v[1], v[2]*16+v[3], v[4]*16+v[5]);
        else if (n == 3)
            *out = framebuffer_rgb(v[0]*17, v[1]*17, v[2]*17);
        return;
    }
    for (i = 0; i < 6; ++i)
        if (starts(s, known[i].n))
            *out = framebuffer_rgb(known[i].r, known[i].g, known[i].b);
}
/* only "tag { color: ..; background: .. }" rules are understood */
static void parse_css(const char *s)
{
    int i, st;
    while (*s && !starts(s, "</style")) {
        st = -1;
        for (i = 0; i < STYLES; ++i) {
            const char *n = names[i], *p = s;
            while (*n && low(*p) == *n) { ++p; ++n; }
            while (*p == ' ') ++p;
            if (!*n && *p == '{') st = i;
        }
        if (st < 0) { ++s; continue; }
        while (*s && *s != '{') ++s;
        while (*s && *s != '}') {
            ++s;
            while (*s == ' ' || *s == '\n' || *s == '\r') ++s;
            if (starts(s, "color:")) parse_color(s + 6, &color[st]);
            if (starts(s, "background:")) parse_color(s + 11, &back);
            if (starts(s, "background-color:")) parse_color(s + 17, &back);
            while (*s && *s != ';' && *s != '}') ++s;
        }
    }
}
static void newline(int gap)
{
    if (x > MARGIN) y += line_h;
    y += gap;
    x = MARGIN;
    space = 0;
}
/* one glyph of the UI font; returns its width */
static int glyph(int gx0, int gy0, char ch, int scale, uint32_t c)
{
    int g = ch - 32, gw = ui_regular_width[g], gx, gy;
    for (gy = 0; gy < (int)UI_FONT_HEIGHT; ++gy)
        for (gx = 0; gx < gw; ++gx)
            if (ui_regular_alpha[ui_regular_offset[g] + gy * gw + gx] > 110)
                framebuffer_fill_rect(gx0 + gx * scale, gy0 + gy * scale,
                                      scale, scale, c);
    return gw * scale;
}
static void label(int lx, const char *s, uint32_t c)
{
    int right = (int)framebuffer_get_width() - 16;
    for (; *s >= 32 && *s < 127 && lx + ui_regular_width[*s - 32] <= right; ++s)
        lx += glyph(lx, 14, *s, 1, c);
}
static void word(const char *w, int len, int scale, uint32_t c)
{
    int i, width = 0, py;
    int right = (int)framebuffer_get_width() - MARGIN;
    for (i = 0; i < len; ++i) width += ui_regular_width[w[i] - 32] * scale;
    if (space && x > MARGIN) x += ui_regular_width[0] * scale;
    if (x + width > right && x > MARGIN) { x = MARGIN; y += line_h; }
    py = y - scroll;
    for (i = 0; i < len; ++i) {
        int gw = ui_regular_width[w[i] - 32] * scale;
        if (x + gw <= right && py >= TOP &&
            py + (int)UI_FONT_HEIGHT * scale < (int)framebuffer_get_height())
            glyph(x, py, w[i], scale, c);
        x += gw;
    }
    space = 0;
}
static int number(const char *t, int is_field, uint32_t c, int scale)
{
    char mark[3] = { '[', (char)('1' + nlinks), ']' };
    word(mark, 3, scale, c);
    links[nlinks][0] = '\0';
    buttons[nlinks] = t;
    field[nlinks] = (char)is_field;
    space = 1;
    return nlinks++;
}
/* <input>: a button, or a box holding the value */
static void input(const char *t, uint32_t text)
{
    char type[12], value[VALUE_MAX];
    int i, len, first, width, n = -1, py;
    int right = (int)framebuffer_get_width() - MARGIN;
    uint32_t edge;

    html_attr(t, "type", type, sizeof(type));
    if (starts(type, "hidden"))
        return;
    html_attr(t, "value", value, sizeof(value));
    for (len = 0; value[len]; ++len)
        if (value[len] < 32 || value[len] >= 127) value[len] = '?';
    if (starts(type, "button") || starts(type, "submit") || starts(type, "reset")) {
        if (nlinks < 9 && js_clickable(t))
            number(t, 0, color[A], 1);
        word("[", 1, 1, text);
        word(value, len, 1, text);
        word("]", 1, 1, text);
        space = 1;
        return;
    }
    if (starts(type, "password"))
        for (i = 0; i < len; ++i) value[i] = '*';
    if (nlinks < 9)
        n = number(t, 1, color[A], 1);
    x += ui_regular_width[0];
    if (x + FIELD_W > right) { x = MARGIN; y += line_h; }
    py = y - scroll;
    edge = n >= 0 && n == editing ? color[A] : framebuffer_rgb(150, 150, 160);
    if (py >= TOP + 2 && py + (int)UI_FONT_HEIGHT + 2 < (int)framebuffer_get_height()) {
        framebuffer_fill_rect(x, py - 2, FIELD_W, UI_FONT_HEIGHT + 4, edge);
        framebuffer_fill_rect(x + 2, py, FIELD_W - 4, UI_FONT_HEIGHT,
                              framebuffer_rgb(255, 255, 255));
        /* show the end of a long value */
        for (first = len, width = 0; first > 0 &&
             width + ui_regular_width[value[first - 1] - 32] < FIELD_W - 24; --first)
            width += ui_regular_width[value[first - 1] - 32];
        for (i = first, width = x + 6; i < len; ++i)
            width += glyph(width, py, value[i], 1, framebuffer_rgb(20, 20, 25));
        if (n >= 0 && n == editing)
            glyph(width, py, '_', 1, color[A]);
    }
    x += FIELD_W;
    space = 1;
}
static void read_href(const char *t, char *out)
{
    int n = 0;
    char quote = 0;
    out[0] = '\0';
    while (*t && *t != '>' && !starts(t, "href=")) ++t;
    if (!*t || *t == '>') return;
    t += 5;
    if (*t == '"' || *t == '\'') quote = *t++;
    while (*t && n < 255 && (quote ? *t != quote : *t != ' ' && *t != '>'))
        out[n++] = *t++;
    out[n] = '\0';
}
static void render(const char *s)
{
    int st = BODY, in_a = 0, scale = 1, len = 0;
    char w[96];
    const char *p;

    x = MARGIN; y = TOP + 12; line_h = 24; nlinks = 0; space = 0;
    for (p = s; *p; ++p) {
        unsigned char c = *p;
        if (c == '<' || c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            if (len) word(w, len, scale, color[in_a ? A : st]);
            len = 0;
            if (c != '<') { space = 1; continue; }
        } else {
            if (c == '&') {
                if (starts(p, "&amp;"))       { c = '&'; p += 4; }
                else if (starts(p, "&lt;"))   { c = '<'; p += 3; }
                else if (starts(p, "&gt;"))   { c = '>'; p += 3; }
                else if (starts(p, "&nbsp;")) { c = ' '; p += 5; }
            }
            if (c >= 0x80 && c < 0xC0) continue;     /* rest of a UTF-8 char */
            w[len++] = c >= 32 && c < 127 ? c : '?';
            if (len == (int)sizeof(w)) { word(w, len, scale, color[in_a ? A : st]); len = 0; }
            continue;
        }
        ++p;                                         /* inside a tag */
        if (starts(p, "!--")) {
            while (*p && !starts(p, "-->")) ++p;
            if (*p) p += 2;
        } else if (is_tag(p, "script") || is_tag(p, "style") || is_tag(p, "title")) {
            const char *end = is_tag(p, "script") ? "</script" :
                              is_tag(p, "style") ? "</style" : "</title";
            while (*p && !starts(p, end)) ++p;
        } else if (is_tag(p, "h1")) { newline(16); st = H1; scale = 2; line_h = 42; }
        else if (is_tag(p, "h2") || is_tag(p, "h3")) { newline(12); st = H2; line_h = 28; }
        else if (is_tag(p, "/h1") || is_tag(p, "/h2") || is_tag(p, "/h3")) {
            newline(8); st = BODY; scale = 1; line_h = 24;
        } else if (is_tag(p, "p")) { newline(10); st = P; }
        else if (is_tag(p, "/p")) { newline(6); st = BODY; }
        else if (is_tag(p, "br")) { if (x == MARGIN) y += line_h; else newline(0); }
        else if (is_tag(p, "div") || is_tag(p, "/div") || is_tag(p, "tr") ||
                 is_tag(p, "ul") || is_tag(p, "/ul")) newline(0);
        else if (is_tag(p, "li")) { newline(2); word("-", 1, scale, color[st]); space = 1; }
        else if (is_tag(p, "input")) input(p - 1, color[st]);
        else if (*p != '/' && nlinks < 9 && js_clickable(p - 1)) {
            number(p - 1, 0, color[A], scale);
            if (is_tag(p, "a")) in_a = 1;
        } else if (is_tag(p, "a") && nlinks < 9) {
            read_href(p, links[nlinks]);
            if (links[nlinks][0]) {
                char tag[3] = { '[', (char)('1' + nlinks), ']' };
                word(tag, 3, scale, color[A]);
                field[nlinks] = 0;
                buttons[nlinks++] = 0;
                in_a = 1;
            }
        } else if (is_tag(p, "/a")) in_a = 0;
        p = html_tag_end(p);
        if (!*p) break;
    }
    if (len) word(w, len, scale, color[in_a ? A : st]);
}
static void draw(const char *html, const char *url)
{
    uint32_t w = framebuffer_get_width();
    framebuffer_fill_rect(0, 0, w, framebuffer_get_height(), back);
    render(html);
    framebuffer_fill_rect(0, 0, w, TOP, framebuffer_rgb(45, 30, 80));
    label(16, url, framebuffer_rgb(255, 255, 255));
    label((int)w - 260, editing >= 0 ? "Enter: ok   Esc: cancel"
                                     : "j/k scroll  1-9 open  q quit",
          framebuffer_rgb(190, 180, 230));
}
/* typing into field n: keys edit the value until Enter or Esc */
static void edit(const char *html, const char *url, int n)
{
    const char *t = buttons[n];          /* the tag's start does not move */
    char value[VALUE_MAX], old[VALUE_MAX], key;
    int len, changed = 0;

    html_attr(t, "value", value, sizeof(value));
    for (len = 0; value[len]; ++len) old[len] = value[len];
    old[len] = '\0';
    editing = n;
    draw(html, url);
    for (;;) {
        if (!kbd_getchar_nonblock(&key)) {
            __asm__ volatile("hlt");
            continue;
        }
        if (key == '\n' || key == '\r') break;
        if (key == 0x1B) { js_set_value(t, old); changed = 0; break; }
        if (key == '\b' && len) --len;
        else if (key >= 32 && key < 127 && len < VALUE_MAX - 1) value[len++] = key;
        else continue;
        value[len] = '\0';
        changed = 1;
        js_set_value(t, value);
        draw(html, url);
    }
    editing = -1;
    if (changed)
        js_change(t);
    draw(html, url);
}
int web_view(const char *html, const char *url, char *link)
{
    const char *p;
    char key;
    int i;

    html = js_open(html);                       /* run the scripts first */
    back = framebuffer_rgb(250, 250, 252);
    for (i = 0; i < STYLES; ++i) color[i] = framebuffer_rgb(35, 35, 40);
    color[A] = framebuffer_rgb(30, 70, 200);
    for (p = html; *p; ++p)
        if (*p == '<' && is_tag(p + 1, "style")) {
            while (*p && *p != '>') ++p;
            if (!*p) break;
            parse_css(p + 1);
        }
    scroll = 0;
    draw(html, url);
    for (;;) {
        if (!kbd_getchar_nonblock(&key)) {
            __asm__ volatile("hlt");            /* wake on the next interrupt */
            continue;
        }
        if (key == 'q' || key == 0x1B) { js_close(); return 0; }
        if (key >= '1' && key < '1' + nlinks) {
            int n = key - '1';
            const char *href = links[n], *c;
            if (field[n]) {
                edit(html, url, n);
                continue;
            }
            if (buttons[n]) {                   /* run it, then show the result */
                js_click(buttons[n]);
                draw(html, url);
                continue;
            }
            /* a relative link stays on this host (resolved from its root) */
            for (c = href; *c && !starts(c, "://"); ++c) ;
            i = 0;
            if (!*c && href[0] != '/') link[i++] = '/';
            while (*href && i < 255) link[i++] = *href++;
            link[i] = '\0';
            js_close();
            return 1;
        }
        if (key == 'j' || key == 'k' || key == ' ') {
            scroll += key == 'j' ? 48 : key == 'k' ? -48 : 400;
            if (scroll > y - 200) scroll = y - 200;
            if (scroll < 0) scroll = 0;
            draw(html, url);
        }
    }
}

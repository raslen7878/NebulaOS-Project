/* A very small page renderer: one pass over the HTML, no DOM, one column. */
#include "web.h"
#include "../../include/framebuffer.h"
#include "../../include/ui_font.h"
#include "../../include/keyboard.h"

#define MARGIN 32
#define TOP    48
enum { BODY, H1, H2, P, A, STYLES };
static const char *const names[STYLES] = { "body", "h1", "h2", "p", "a" };
static uint32_t color[STYLES], back;
static char links[9][256];
static int nlinks, x, y, line_h, scroll, space, clip = TOP;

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
static struct { short x, w; uint8_t scale, len; uint32_t color; char text[96]; } line[64];
static int nline, centered, align[STYLES], cur;
static char action[160], field[32], hidden[256], query[64];
static int typing;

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
            if (starts(s, "text-align:")) {
                const char *v = s + 11;
                while (*v == ' ') ++v;
                align[st] = starts(v, "center");
                if (st == BODY) { align[H1] = align[H2] = align[P] = align[st]; }
            }
            if (starts(s, "background:")) parse_color(s + 11, &back);
            if (starts(s, "background-color:")) parse_color(s + 17, &back);
            while (*s && *s != ';' && *s != '}') ++s;
        }
    }
}
static void put_word(int at, int py, const char *w, int len, int scale, uint32_t c)
{
    int i, gx, gy;
    for (i = 0; i < len; ++i) {
        int g = w[i] - 32, gw = ui_regular_width[g];
        if (at + gw * scale <= (int)framebuffer_get_width() - MARGIN && py >= clip &&
            py + (int)UI_FONT_HEIGHT * scale < (int)framebuffer_get_height())
            for (gy = 0; gy < (int)UI_FONT_HEIGHT; ++gy)
                for (gx = 0; gx < gw; ++gx)
                    if (ui_regular_alpha[ui_regular_offset[g] + gy * gw + gx] > 110)
                        framebuffer_fill_rect(at + gx * scale, py + gy * scale,
                                              scale, scale, c);
        at += gw * scale;
    }
}
static void flush(void)
{
    int i, shift = 0;
    if (nline && (centered || align[cur]))
        shift = ((int)framebuffer_get_width() - MARGIN - line[nline-1].x - line[nline-1].w) / 2;
    if (shift < 0) shift = 0;
    for (i = 0; i < nline; ++i)
        put_word(line[i].x + shift, y - scroll, line[i].text, line[i].len,
                 line[i].scale, line[i].color);
    nline = 0;
}
static void newline(int gap)
{
    flush();
    if (x > MARGIN) y += line_h;
    y += gap;
    x = MARGIN;
    space = 0;
}
static void word(const char *w, int len, int scale, uint32_t c)
{
    int i, width = 0;
    int right = (int)framebuffer_get_width() - MARGIN;
    for (i = 0; i < len; ++i) width += ui_regular_width[w[i] - 32] * scale;
    if (space && x > MARGIN) x += ui_regular_width[0] * scale;
    if (x + width > right && x > MARGIN) { flush(); x = MARGIN; y += line_h; }
    if (nline == 64) flush();
    line[nline].x = x; line[nline].w = width; line[nline].scale = scale;
    line[nline].len = len; line[nline].color = c;
    for (i = 0; i < len; ++i) line[nline].text[i] = w[i];
    ++nline;
    x += width;
    space = 0;
}
/* the value of attribute `name` ("href=") of the tag at t */
static void attr(const char *t, const char *name, char *out, int max)
{
    int n = 0, len = 0;
    char quote = 0;
    out[0] = '\0';
    while (name[len]) ++len;
    while (*t && *t != '>' && !(starts(t, name) && (t[-1] == ' ' || t[-1] == '\n'))) {
        if (*t == '"' || *t == '\'') {          /* skip other values */
            char q = *t++;
            while (*t && *t != q) ++t;
        }
        if (*t) ++t;
    }
    if (!*t || *t == '>') return;
    t += len;
    if (*t == '"' || *t == '\'') quote = *t++;
    while (*t && n < max - 1 && (quote ? *t != quote : *t != ' ' && *t != '>')) {
        if (starts(t, "&amp;")) { out[n++] = '&'; t += 5; }
        else out[n++] = *t++;
    }
    out[n] = '\0';
}
static void append(char *to, const char *from, int max)
{
    int n = 0;
    while (to[n]) ++n;
    while (*from && n < max - 1) to[n++] = *from++;
    to[n] = '\0';
}
static void input_box(const char *tag)
{
    char type[16], name[32], value[48];
    uint32_t edge = framebuffer_rgb(120, 110, 160);
    int bx, by, w = 420;

    attr(tag, "type=", type, sizeof(type));
    attr(tag, "name=", name, sizeof(name));
    attr(tag, "value=", value, sizeof(value));
    if (starts(type, "hidden")) {
        if (name[0] && value[0]) {
            append(hidden, name, sizeof(hidden));
            append(hidden, "=", sizeof(hidden));
            append(hidden, value, sizeof(hidden));
            append(hidden, "&", sizeof(hidden));
        }
        return;
    }
    if (field[0] || !name[0] || (type[0] && !starts(type, "text") && !starts(type, "search")))
        return;
    append(field, name, sizeof(field));
    newline(8);
    bx = centered ? ((int)framebuffer_get_width() - w) / 2 : MARGIN;
    by = y - scroll;
    if (by >= TOP && by + 30 < (int)framebuffer_get_height()) {
        framebuffer_fill_rect(bx, by, w, 30, edge);
        framebuffer_fill_rect(bx + 2, by + 2, w - 4, 26, framebuffer_rgb(255, 255, 255));
    }
    {
        const char *t = query[0] || typing ? query : "press s to search";
        int at = bx + 10;
        for (; *t && at < bx + w - 24; ++t) {
            if (*t > ' ' && *t < 127) put_word(at, by + 7, t, 1, 1, edge);
            at += ui_regular_width[(*t >= 32 && *t < 127 ? *t : '?') - 32];
        }
        if (typing) put_word(at, by + 7, "_", 1, 1, edge);
    }
    y += 42; x = MARGIN;
}
/* one character the font can show for a Unicode code point */
static void plain(uint32_t cp, char *out)
{
    static const char latin[] =
        "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    out[0] = cp == 160u ? ' ' : cp >= 32u && cp < 127u ? (char)cp :
             cp >= 192u && cp < 256u ? latin[cp - 192u] : '?';
    out[1] = '\0';
    if (cp == 169u) { out[0] = '('; out[1] = 'c'; out[2] = ')'; out[3] = '\0'; }
}
/* decodes &...; and UTF-8 at *p, leaving *p on the last byte used */
static void decode(const char **p, char *out)
{
    const unsigned char *s = (const unsigned char *)*p;
    uint32_t cp = s[0];
    int n = 0;

    if (cp == '&') {
        if (s[1] == '#') {
            int base = low(s[2]) == 'x' ? 16 : 10;
            n = base == 16 ? 3 : 2;
            for (cp = 0; hex(s[n]) >= 0 && hex(s[n]) < base && n < 10; ++n)
                cp = cp * base + hex(s[n]);
            if (s[n] != ';') { cp = '&'; n = 0; }
        } else if (starts(*p, "&amp;"))  { n = 4; }
        else if (starts(*p, "&lt;"))     { cp = '<'; n = 3; }
        else if (starts(*p, "&gt;"))     { cp = '>'; n = 3; }
        else if (starts(*p, "&quot;"))   { cp = '"'; n = 5; }
        else if (starts(*p, "&nbsp;"))   { cp = ' '; n = 5; }
        else if (starts(*p, "&copy;"))   { cp = 169; n = 5; }
    } else if (cp >= 0xC0u) {
        cp &= cp >= 0xF0u ? 7u : cp >= 0xE0u ? 15u : 31u;
        while ((s[n + 1] & 0xC0u) == 0x80u && n < 3)
            cp = (cp << 6) | (s[++n] & 63u);
    }
    *p += n;
    plain(cp, out);
}
static void render(const char *s)
{
    int st = BODY, in_a = 0, scale = 1, len = 0;
    char w[96];
    const char *p;

    x = MARGIN; y = TOP + 12; line_h = 24; nlinks = 0; space = 0;
    nline = centered = cur = 0;
    action[0] = field[0] = hidden[0] = '\0';
    for (p = s; *p; ++p) {
        unsigned char c = *p;
        if (c == '<' || c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            if (len) word(w, len, scale, color[in_a ? A : st]);
            len = 0;
            if (c != '<') { space = 1; continue; }
        } else {
            char out[4];
            int i;
            decode(&p, out);
            if (out[0] == ' ') {
                if (len) word(w, len, scale, color[in_a ? A : st]);
                len = 0; space = 1;
                continue;
            }
            for (i = 0; out[i]; ++i) {
                w[len++] = out[i];
                if (len == (int)sizeof(w) - 1) { word(w, len, scale, color[in_a ? A : st]); len = 0; }
            }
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
        } else if (is_tag(p, "h1")) { newline(16); st = cur = H1; scale = 2; line_h = 42; }
        else if (is_tag(p, "h2") || is_tag(p, "h3")) { newline(12); st = cur = H2; line_h = 28; }
        else if (is_tag(p, "/h1") || is_tag(p, "/h2") || is_tag(p, "/h3")) {
            newline(8); st = cur = BODY; scale = 1; line_h = 24;
        } else if (is_tag(p, "p")) { newline(10); st = cur = P; }
        else if (is_tag(p, "/p")) { newline(6); st = cur = BODY; }
        else if (is_tag(p, "center")) { newline(0); centered = 1; }
        else if (is_tag(p, "/center")) { newline(0); centered = 0; }
        else if (is_tag(p, "hr")) {
            newline(8);
            if (y - scroll >= TOP)
                framebuffer_fill_rect(MARGIN, y - scroll, framebuffer_get_width() - 2 * MARGIN,
                                      2, framebuffer_rgb(200, 200, 210));
            y += 10;
        } else if (is_tag(p, "form")) attr(p, "action=", action, sizeof(action));
        else if (is_tag(p, "input")) input_box(p);
        else if (is_tag(p, "br")) { if (x == MARGIN) y += line_h; else newline(0); }
        else if (is_tag(p, "div") || is_tag(p, "/div") || is_tag(p, "tr") ||
                 is_tag(p, "ul") || is_tag(p, "/ul")) newline(0);
        else if (is_tag(p, "li")) { newline(2); word("-", 1, scale, color[st]); space = 1; }
        else if (is_tag(p, "a") && nlinks < 9) {
            attr(p, "href=", links[nlinks], 256);
            if (links[nlinks][0]) {
                char tag[3] = { '[', (char)('1' + nlinks), ']' };
                word(tag, 3, scale, color[A]);
                ++nlinks;
                in_a = 1;
            }
        } else if (is_tag(p, "/a")) in_a = 0;
        while (*p && *p != '>') ++p;
        if (!*p) break;
    }
    if (len) word(w, len, scale, color[in_a ? A : st]);
    flush();
}
/* header text with the UI font: framebuffer_draw_text has no lower case */
static void label(int at, const char *s, uint32_t c)
{
    int old = scroll;
    x = at; y = 16; scroll = 0; clip = 0; space = 0;
    for (; *s; ++s) {
        if (*s == ' ') x += ui_regular_width[0];
        else if (*s > ' ' && *s < 127) { put_word(x, 16, s, 1, 1, c); x += ui_regular_width[*s - 32]; }
    }
    scroll = old; clip = TOP;
}
static void draw(const char *html, const char *url)
{
    uint32_t w = framebuffer_get_width();
    int i;
    framebuffer_fill_rect(0, 0, w, framebuffer_get_height(), back);
    render(html);
    i = y;                                      /* the height of the page */
    framebuffer_fill_rect(0, 0, w, TOP, framebuffer_rgb(45, 30, 80));
    label(16, url, framebuffer_rgb(255, 255, 255));
    label(w - 330, "j/k scroll  1-9 link  s search  q quit", framebuffer_rgb(190, 180, 230));
    y = i;
}
/* builds action?hidden&field=query */
static void submit(const char *host, char *link)
{
    static const char hx[] = "0123456789ABCDEF";
    const char *q;
    char enc[4];

    link[0] = '\0';
    if (starts(action, "http")) append(link, action, 256);
    else {
        append(link, "http://", 256);
        append(link, host, 256);
        if (action[0] != '/') append(link, "/", 256);
        append(link, action, 256);
    }
    append(link, "?", 256);
    append(link, hidden, 256);
    append(link, field, 256);
    append(link, "=", 256);
    for (q = query; *q; ++q) {
        enc[0] = *q; enc[1] = '\0';
        if (*q == ' ') enc[0] = '+';
        else if (!((low(*q) >= 'a' && low(*q) <= 'z') || (*q >= '0' && *q <= '9'))) {
            enc[0] = '%'; enc[1] = hx[(*q >> 4) & 15]; enc[2] = hx[*q & 15]; enc[3] = '\0';
        }
        append(link, enc, 256);
    }
}
int web_view(const char *html, const char *url, char *link)
{
    const char *p;
    char key;
    int i;

    back = framebuffer_rgb(250, 250, 252);
    for (i = 0; i < STYLES; ++i) { color[i] = framebuffer_rgb(35, 35, 40); align[i] = 0; }
    color[A] = framebuffer_rgb(30, 70, 200);
    for (p = html; *p; ++p)
        if (*p == '<' && is_tag(p + 1, "style")) {
            while (*p && *p != '>') ++p;
            if (!*p) break;
            parse_css(p + 1);
        }
    scroll = 0; typing = 0; query[0] = '\0';
    draw(html, url);
    for (;;) {
        if (!kbd_getchar_nonblock(&key)) {
            __asm__ volatile("hlt");            /* wake on the next interrupt */
            continue;
        }
        if (typing) {
            for (i = 0; query[i]; ++i) ;
            if (key == 0x1B) typing = 0;
            else if (key == '\b' || key == 0x7F) { if (i) query[i - 1] = '\0'; }
            else if (key >= 32 && key < 127 && i < 63) { query[i] = key; query[i + 1] = '\0'; }
            else if ((key == '\n' || key == '\r') && i) { submit(url, link); return 1; }
            draw(html, url);
            continue;
        }
        if (key == 's' && field[0]) { typing = 1; draw(html, url); continue; }
        if (key == 'q' || key == 0x1B) return 0;
        if (key >= '1' && key < '1' + nlinks) {
            const char *to = links[key - '1'];
            link[0] = '\0';
            if (*to != '/' && !starts(to, "http:") && !starts(to, "https:"))
                append(link, "/", 256);         /* relative to this host */
            append(link, to, 256);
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

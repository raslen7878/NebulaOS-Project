/* A very small page renderer: one pass over the HTML, no DOM, one column. */
#include "web.h"
#include "js.h"
#include "../../include/framebuffer.h"
#include "../../include/ui_font.h"
#include "../../include/keyboard.h"

#define MARGIN 32
#define TOP    48
#define ITEMS  99
enum { BODY, H1, H2, P, A, STYLES };
static uint32_t color[STYLES], back;
static const char *items[ITEMS];    /* the tag of each numbered element */
static int nlinks, x, y, line_h, scroll, space;
static int editing = -1;            /* the field being typed in */
static int pending;                 /* first digit of a two digit number */
#define FIELD_W 240
#define VALUE_MAX 1024

/* pictures of the current page, kept so that scrolling does not reload them */
#define IMAGES 8
static struct { char src[256]; image_t img; int ok; } images[IMAGES];
static int nimages;
static int bold, under, strike, mark, indent;
#define LEFT   (MARGIN + indent)
#define INDENT 32
#define LISTS  8
/* <table>: equal columns, no tables inside tables */
static int cols, col, cell, row_top, row_bottom, base, edge;
static int pre, code;               /* inside <pre> / <code> */
static int depth, count[LISTS];     /* open lists; count 0 means <ul> */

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
#define NO_COLOR 0x01000000u
enum { F_BOLD = 1, F_UNDER = 2, F_STRIKE = 4 };
struct style { uint32_t color; uint8_t scale, gap, display, flags; };   /* display: 1 none */   /* 0 = not set */
static struct { char up[24], sel[24]; struct style st; } rules[48];
/* the elements that are open right now, for selectors such as "div p" */
static struct { char tag[10], classes[48], id[24]; } chain[32];
static int nchain;
static struct { char tag[10]; struct style st; int same; } stack[16];
static int nrules, sdepth;

static void parse_color(const char *s, uint32_t *out)
{
    static const struct { const char *n; uint8_t r, g, b; } known[] = {
        {"white",255,255,255}, {"black",0,0,0}, {"red",200,30,30},
        {"green",20,130,50}, {"blue",30,70,200}, {"gray",110,110,110},
        {"grey",110,110,110}, {"yellow",230,190,0}, {"orange",230,120,0},
        {"purple",120,40,150}, {"navy",0,0,128}, {"teal",0,128,128},
        {"pink",230,100,150}, {"silver",192,192,192}, {"maroon",128,0,0} };
    int v[6], n = 0, i;
    while (*s == ' ') ++s;
    if (starts(s, "rgb")) {                     /* rgb() and rgba(), alpha ignored */
        while (*s && *s != '(' && *s != ';' && *s != '<') ++s;
        if (*s != '(') return;
        for (++s; n < 3; ++n) {
            while (*s == ' ' || *s == ',') ++s;
            if (*s < '0' || *s > '9') return;
            for (v[n] = 0; *s >= '0' && *s <= '9'; ++s)
                if (v[n] < 1000) v[n] = v[n] * 10 + *s - '0';
            if (v[n] > 255) v[n] = 255;
        }
        *out = framebuffer_rgb(v[0], v[1], v[2]);
        return;
    }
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
static const char *blank(const char *s)
{
    for (;;) {
        while (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t') ++s;
        if (s[0] != '/' || s[1] != '*') return s;
        for (s += 2; *s && !(s[0] == '*' && s[1] == '/'); ++s) ;
        if (*s) s += 2;
    }
}
static int pixels(const char *s)
{
    int v = 0;
    for (s = blank(s); *s >= '0' && *s <= '9' && v < 1000; ++s) v = v * 10 + *s - '0';
    return v;
}
/* "name: value; ..." up to one of the characters that end the block */
static void declarations(const char *s, char end, struct style *st)
{
    while (*s && *s != end && *s != '<') {
        s = blank(s);
        if (starts(s, "color:")) parse_color(s + 6, &st->color);
        else if (starts(s, "background:")) parse_color(s + 11, &back);
        else if (starts(s, "background-color:")) parse_color(s + 17, &back);
        else if (starts(s, "font-weight:")) {
            const char *v = blank(s + 12);
            if (starts(v, "bold") || (*v >= '6' && *v <= '9')) st->flags |= F_BOLD;
        } else if (starts(s, "text-decoration:")) {
            const char *v = blank(s + 16);
            if (starts(v, "underline")) st->flags |= F_UNDER;
            else if (starts(v, "line-through")) st->flags |= F_STRIKE;
        }
        else if (starts(s, "display:"))
            st->display = starts(blank(s + 8), "none") ? 1 : 2;
        else if (starts(s, "font-size:")) st->scale = pixels(s + 10) >= 20 ? 2 : 1;
        else if (starts(s, "margin:") || starts(s, "margin-top:")) {
            int v = pixels(s + (low(s[6]) == ':' ? 7 : 11));
            st->gap = v > 64 ? 64 : v;
        }
        while (*s && *s != ';' && *s != end && *s != '<') ++s;
        if (*s == ';') ++s;
    }
}
/* selectors: tag, .class, #id and lists of them; anything else is ignored.
 * A background colour is only meant for the page, so only body may set it. */
static void parse_css(const char *s)
{
    while (*(s = blank(s)) && !starts(s, "</style")) {
        const char *sel = s, *body;
        int level = 0;
        while (*s && *s != '{' && *s != '<') ++s;
        if (*s != '{') return;
        body = s + 1;
        do {                                    /* also skips @media {{}} */
            if (*s == '{') ++level;
            else if (*s == '}') --level;
            ++s;
        } while (*s && level);
        if (*sel == '@') continue;
        while (sel < body - 1) {
            char name[24], up[24];
            int n = 0, simple = 1;
            uint32_t keep = back;
            struct style st = { NO_COLOR, 0, 0, 0, 0 };
            sel = blank(sel);
            up[0] = 0;
            while (sel < body - 1 && *sel != ',') {
                if (*sel == ' ' || *sel == '\n') {
                    sel = blank(sel);
                    if (*sel != ',' && *sel != '{') {   /* "up name" */
                        if (up[0] || !n) simple = 0;
                        else {
                            for (name[n] = '\0'; n >= 0; --n) up[n] = name[n];
                            n = 0;
                        }
                    }
                    continue;
                }
                if (*sel == ':' || *sel == '>' || *sel == '[' || (n && (*sel == '.' || *sel == '#')))
                    simple = 0;
                if (n < 23) name[n++] = low(*sel);
                ++sel;
            }
            if (*sel == ',') ++sel;
            name[n] = '\0';
            if (!simple || !n || nrules == 48) continue;
            declarations(body, '}', &st);
            if (!(n == 4 && starts(name, "body"))) back = keep;
            for (n = 0; n < 24; ++n) {
                rules[nrules].sel[n] = name[n];
                rules[nrules].up[n] = up[n];
            }
            rules[nrules++].st = st;
        }
    }
}
static void merge(struct style *to, const struct style *from)
{
    if (from->color != NO_COLOR) to->color = from->color;
    if (from->scale) to->scale = from->scale;
    if (from->gap) to->gap = from->gap;
    if (from->display) to->display = from->display;
    to->flags |= from->flags;
}
/* does rule selector `sel` name this tag, one of its classes or its id? */
static int matches(const char *sel, const char *tag, const char *classes, const char *id)
{
    const char *want = sel + (*sel == '.' || *sel == '#'), *have;
    have = *sel == '.' ? classes : *sel == '#' ? id : tag;
    while (*have) {
        const char *w = want;
        while (*w && low(*have) == *w) { ++w; ++have; }
        if (!*w && (!*have || *have == ' ')) return 1;
        while (*have && *have != ' ') ++have;
        while (*have == ' ') ++have;
    }
    return 0;
}
/* is some open element named by the selector `sel`? */
static int inside(const char *sel)
{
    int i;
    for (i = nchain - 1; i >= 0; --i)
        if (matches(sel, chain[i].tag, chain[i].classes, chain[i].id))
            return 1;
    return 0;
}
static void enter(const char *tag, const char *classes, const char *id)
{
    int i;
    if (nchain == 32) return;
    for (i = 0; i < 9 && tag[i]; ++i) chain[nchain].tag[i] = tag[i];
    chain[nchain].tag[i] = '\0';
    for (i = 0; i < 47 && classes[i]; ++i) chain[nchain].classes[i] = classes[i];
    chain[nchain].classes[i] = '\0';
    for (i = 0; i < 23 && id[i]; ++i) chain[nchain].id[i] = id[i];
    chain[nchain++].id[i] = '\0';
}
/* closes the nearest open element with this name, and all inside it */
static void leave(const char *t)
{
    int i;
    for (i = nchain - 1; i >= 0; --i)
        if (is_tag(t, chain[i].tag)) { nchain = i; return; }
}
/* the style of an opening tag (t points at '<'); returns its gap */
static int open_tag(const char *t)
{
    char tag[10], classes[96], id[32], inline_css[160];
    struct style st = { NO_COLOR, 0, 0, 0, 0 }, own = { NO_COLOR, 0, 0, 0, 0 };
    uint32_t keep = back;
    int n = 0, i, pass;

    for (++t; n < 9 && ((low(*t) >= 'a' && low(*t) <= 'z') || (n && *t >= '0' && *t <= '9')); ++t)
        tag[n++] = low(*t);
    tag[n] = '\0';
    while (*t != '<') --t;
    if (!n || is_tag(t + 1, "br") || is_tag(t + 1, "hr") || is_tag(t + 1, "img") ||
        is_tag(t + 1, "input") || is_tag(t + 1, "meta") || is_tag(t + 1, "link"))
        return 0;
    html_attr(t, "class", classes, sizeof(classes));
    html_attr(t, "id", id, sizeof(id));
    html_attr(t, "style", inline_css, sizeof(inline_css));
    /* a new <p> or <li> ends the one before it */
    if (nchain && (tag[0] == 'p' || (tag[0] == 'l' && tag[1] == 'i')) &&
        matches(chain[nchain - 1].tag, tag, "", ""))
        --nchain;
    for (pass = 0; pass < 6; ++pass)    /* tag, class, id; "a b" after "b" */
        for (i = 0; i < nrules; ++i)
            if ((rules[i].sel[0] == '.' ? 1 : rules[i].sel[0] == '#' ? 2 : 0) * 2 +
                    (rules[i].up[0] != 0) == pass &&
                matches(rules[i].sel, tag, classes, id) &&
                (!rules[i].up[0] || inside(rules[i].up)))
                merge(&own, &rules[i].st);
    declarations(inline_css, '\0', &own);
    back = keep;
    if (own.display == 1)
        return -1;                              /* not shown at all */
    enter(tag, classes, id);

    /* a new <p> or <li> ends the one before it */
    if (sdepth && (tag[0] == 'p' || (tag[0] == 'l' && tag[1] == 'i')) &&
        matches(stack[sdepth - 1].tag, tag, "", ""))
        --sdepth;
    if (own.color == NO_COLOR && !own.scale && !own.gap && !own.flags) {
        if (sdepth && matches(stack[sdepth - 1].tag, tag, "", ""))
            ++stack[sdepth - 1].same;            /* its end tag is not ours */
        return 0;
    }
    if (sdepth == 16) return own.gap;
    if (sdepth) { st = stack[sdepth - 1].st; st.gap = 0; }
    merge(&st, &own);
    for (i = 0; i <= n; ++i) stack[sdepth].tag[i] = tag[i];
    stack[sdepth].st = st;
    stack[sdepth++].same = 0;
    return own.gap;
}
/* p points at the name of a hidden element: returns the '>' of its end tag */
static const char *skip_element(const char *p)
{
    char name[10];
    int n = 0, level = 1;

    while (n < 9 && ((low(p[n]) >= 'a' && low(p[n]) <= 'z') || (p[n] >= '0' && p[n] <= '9'))) {
        name[n] = low(p[n]);
        ++n;
    }
    name[n] = '\0';
    for (p = html_tag_end(p); *p && level; ++p)
        if (*p == '<') {
            if (p[1] == '/' && is_tag(p + 2, name)) --level;
            else if (is_tag(p + 1, name)) ++level;
        }
    return html_tag_end(p);
}
/* t points at the name after "</" */
static void close_tag(const char *t)
{
    if (!sdepth || !is_tag(t, stack[sdepth - 1].tag)) return;
    if (stack[sdepth - 1].same) --stack[sdepth - 1].same;
    else --sdepth;
}
static uint32_t ink(int st, int in_a)
{
    if (sdepth && stack[sdepth - 1].st.color != NO_COLOR &&
        (!in_a || (stack[sdepth - 1].tag[0] == 'a' && !stack[sdepth - 1].tag[1])))
        return stack[sdepth - 1].st.color;
    return color[in_a ? A : st];
}
static int size(int scale)
{
    return sdepth && stack[sdepth - 1].st.scale ? stack[sdepth - 1].st.scale : scale;
}
static void newline(int gap)
{
    if (x > LEFT) y += line_h;
    y += gap;
    x = LEFT;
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
    int right = edge;
    int flags = sdepth ? stack[sdepth - 1].st.flags : 0;   /* from CSS */
    for (i = 0; i < len; ++i) width += ui_regular_width[w[i] - 32] * scale;
    int gap = space && x > LEFT ? ui_regular_width[0] * scale : 0;
    int h = (int)UI_FONT_HEIGHT * scale;

    if (x + gap + width > right && x > LEFT) { x = LEFT; y += line_h; gap = 0; }
    py = y - scroll;
    if ((pre || code) && py >= TOP && py + h < (int)framebuffer_get_height() &&
        x + gap + width <= right)
        framebuffer_fill_rect(x, py, gap + width, h,
                              framebuffer_rgb(228, 228, 234));
    if (mark && py >= TOP && py + h < (int)framebuffer_get_height() &&
        x + gap + width <= right)
        framebuffer_fill_rect(x, py, gap + width, h,
                              framebuffer_rgb(255, 230, 90));
    /* underline and strike also cover the space before the word */
    if (py >= TOP && py + h < (int)framebuffer_get_height() &&
        x + gap + width <= right) {
        if (under || (flags & F_UNDER)) framebuffer_fill_rect(x, py + h - 2 * scale, gap + width, scale, c);
        if (strike || (flags & F_STRIKE)) framebuffer_fill_rect(x, py + h / 2, gap + width, scale, c);
    }
    x += gap;
    for (i = 0; i < len; ++i) {
        int gw = ui_regular_width[w[i] - 32] * scale;
        if (x + gw <= right && py >= TOP &&
            py + (int)UI_FONT_HEIGHT * scale < (int)framebuffer_get_height())
        {
            glyph(x, py, w[i], scale, c);
            if (bold || (flags & F_BOLD)) glyph(x + 1, py, w[i], scale, c);
        }
        x += gw;
    }
    space = 0;
}
/* prints the [n] mark of the next element; returns n, or -1 when full */
static int number(const char *t, uint32_t c, int scale)
{
    char mark[4];
    int n = nlinks, len = 0;

    if (n >= ITEMS)
        return -1;
    mark[len++] = '[';
    if (n >= 9) mark[len++] = (char)('0' + (n + 1) / 10);
    mark[len++] = (char)('0' + (n + 1) % 10);
    mark[len++] = ']';
    word(mark, len, scale, c);
    items[n] = t;
    space = 1;
    return nlinks++;
}
static int type_is(const char *t, const char *w)
{
    char type[12];
    html_attr(t, "type", type, sizeof(type));
    return starts(type, w);
}
static int is_button_input(const char *t)
{
    return type_is(t, "button") || type_is(t, "submit") || type_is(t, "reset");
}
/* does activating this button submit the form around it? */
static int submits(const char *t)
{
    if (is_tag(t + 1, "input") ? !type_is(t, "submit")
        : !is_tag(t + 1, "button") || type_is(t, "button") || type_is(t, "reset"))
        return 0;
    return js_form_of(t) != 0;
}
static void box(int bx, int by, int w, int h, int active)
{
    uint32_t edge = active ? color[A] : framebuffer_rgb(150, 150, 160);
    int top = by < TOP ? TOP : by, end = by + h;

    if (end > (int)framebuffer_get_height()) end = framebuffer_get_height();
    if (end - top < 4) return;
    framebuffer_fill_rect(bx, top, w, end - top, edge);
    framebuffer_fill_rect(bx + 2, top + 2, w - 4, end - top - 4,
                          framebuffer_rgb(255, 255, 255));
}
static int visible(int py)
{
    return py >= TOP && py + (int)UI_FONT_HEIGHT < (int)framebuffer_get_height();
}
/* <input>: a button, or a box holding the value */
static void input(const char *t, uint32_t text)
{
    static char value[VALUE_MAX];
    int i, len, first, width, n, py;
    int right = (int)framebuffer_get_width() - MARGIN;
    uint32_t ink = framebuffer_rgb(20, 20, 25);

    if (type_is(t, "hidden"))
        return;
    js_field(t, value, sizeof(value));
    for (len = 0; value[len]; ++len)
        if (value[len] < 32 || value[len] >= 127) value[len] = '?';
    if (is_button_input(t)) {
        if (js_clickable(t) || submits(t))
            number(t, color[A], 1);
        word("[", 1, 1, text);
        word(value, len, 1, text);
        word("]", 1, 1, text);
        space = 1;
        return;
    }
    if (type_is(t, "password"))
        for (i = 0; i < len; ++i) value[i] = '*';
    n = number(t, color[A], 1);
    x += ui_regular_width[0];
    if (x + FIELD_W > right) { x = LEFT; y += line_h; }
    py = y - scroll;
    box(x, py - 2, FIELD_W, UI_FONT_HEIGHT + 4, n >= 0 && n == editing);
    if (visible(py)) {
        /* show the end of a long value */
        for (first = len, width = 0; first > 0 &&
             width + ui_regular_width[value[first - 1] - 32] < FIELD_W - 24; --first)
            width += ui_regular_width[value[first - 1] - 32];
        for (i = first, width = x + 6; i < len; ++i)
            width += glyph(width, py, value[i], 1, ink);
        if (n >= 0 && n == editing)
            glyph(width, py, '_', 1, color[A]);
    }
    x += FIELD_W;
    space = 1;
}
/* <textarea>: a box showing the last lines of its text */
static void textarea(const char *t)
{
    static char value[VALUE_MAX];
    char rows_attr[8];
    int width = (int)framebuffer_get_width() - MARGIN - LEFT, rows = 3;
    int pass, i, n, line = 0, lines = 1, w, py;

    if (html_attr(t, "rows", rows_attr, sizeof(rows_attr)) && rows_attr[0] >= '1' &&
        rows_attr[0] <= '9')
        rows = rows_attr[0] == '1' && rows_attr[1] == '0' ? 10 : rows_attr[0] - '0';
    if (width > 480) width = 480;
    js_field(t, value, sizeof(value));
    newline(4);
    n = number(t, color[A], 1);
    y += line_h;
    x = LEFT;
    space = 0;
    py = y - scroll;
    box(LEFT, py - 4, width, rows * 18 + 8, n >= 0 && n == editing);
    /* first pass counts the wrapped lines, second draws the last `rows` */
    for (pass = 0; pass < 2; ++pass) {
        line = 0;
        w = LEFT + 6;
        for (i = 0; value[i]; ++i) {
            char c = value[i] == '\n' ? '\n' :
                     value[i] >= 32 && value[i] < 127 ? value[i] : '?';
            if (c == '\n' || w + ui_regular_width[c - 32] > LEFT + width - 16) {
                ++line;
                w = LEFT + 6;
                if (c == '\n') continue;
            }
            if (pass && line >= lines - rows && visible(py + (line - (lines > rows ? lines - rows : 0)) * 18))
                w += glyph(w, py + (line - (lines > rows ? lines - rows : 0)) * 18, c,
                           1, framebuffer_rgb(20, 20, 25));
            else
                w += ui_regular_width[c - 32];
        }
        lines = line + 1;
    }
    line = lines > rows ? rows - 1 : lines - 1;
    if (n >= 0 && n == editing && visible(py + line * 18))
        glyph(w, py + line * 18, '_', 1, color[A]);
    y += rows * 18 + 10;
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
/* value of src="..." of the tag at t */
static void read_src(const char *t, char *out)
{
    int n = 0;
    char quote = 0;
    const char *end = html_tag_end(t);

    while (t < end && !((*t == ' ' || *t == '\n' || *t == '\r' || *t == '\t') &&
                        starts(t + 1, "src="))) ++t;
    if (t < end) {
        t += 5;
        if (*t == '"' || *t == '\'') quote = *t++;
        while (*t && n < 255 &&
               (quote ? *t != quote : *t != ' ' && *t != '>'))
            out[n++] = *t++;
    }
    out[n] = '\0';
}
static image_t *get_image(const char *src)
{
    int i, n;
    for (i = 0; i < nimages; ++i) {
        for (n = 0; src[n] && src[n] == images[i].src[n]; ++n) ;
        if (src[n] == images[i].src[n])
            return images[i].ok ? &images[i].img : 0;
    }
    if (nimages == IMAGES) return 0;
    for (n = 0; src[n] && n < 255; ++n) images[nimages].src[n] = src[n];
    images[nimages].src[n] = '\0';
    images[nimages].ok = web_load_image(src, &images[nimages].img) == 0;
    ++nimages;
    return images[i].ok ? &images[i].img : 0;
}
static void free_images(void)
{
    while (nimages > 0)
        if (images[--nimages].ok)
            image_free(&images[nimages].img);
}
/* draws on its own line, shrunk to fit the width, blended over the background */
static void picture(const image_t *im)
{
    uint32_t maxw = framebuffer_get_width() - MARGIN - LEFT;
    uint32_t dw = im->w < maxw ? im->w : maxw;
    uint32_t dh = im->h * dw / im->w, dx, dy;
    int sh = (int)framebuffer_get_height();

    newline(4);
    for (dy = 0; dy < dh; ++dy) {
        int py = y - scroll + (int)dy;
        if (py < TOP || py >= sh) continue;
        for (dx = 0; dx < dw; ++dx) {
            const uint8_t *s = im->rgba +
                ((dy * im->h / dh) * im->w + dx * im->w / dw) * 4;
            uint32_t a = s[3];
            /* back is a packed colour: assumes 8 bits per channel, XRGB */
            uint32_t r = (s[0] * a + ((back >> 16) & 255) * (255 - a)) / 255;
            uint32_t g = (s[1] * a + ((back >> 8) & 255) * (255 - a)) / 255;
            uint32_t b = (s[2] * a + (back & 255) * (255 - a)) / 255;
            framebuffer_put_pixel(LEFT + dx, py, framebuffer_rgb(r, g, b));
        }
    }
    y += (int)dh + 4;
}
/* most cells found in one row of the table starting at s */
static int columns(const char *s)
{
    int n = 0, most = 1;
    for (; *s && !starts(s, "</table"); ++s) {
        if (*s != '<') continue;
        if (is_tag(s + 1, "tr")) n = 0;
        else if (is_tag(s + 1, "td") || is_tag(s + 1, "th")) {
            if (++n > most) most = n;
        }
    }
    return most > 8 ? 8 : most;
}
static void end_cell(void)
{
    int end;
    if (!cell) return;
    end = y + (x > LEFT ? line_h : 0);
    if (end > row_bottom) row_bottom = end;
    if (cell == 2 && bold) bold--;
    cell = 0;
}
static void end_row(void)
{
    int py;
    end_cell();
    if (!col) return;
    col = 0;
    indent = base;
    edge = (int)framebuffer_get_width() - MARGIN;
    y = row_bottom + 4;
    x = LEFT; space = 0;
    py = y - scroll - 3;
    if (py >= TOP && py < (int)framebuffer_get_height())
        framebuffer_fill_rect(LEFT, py, edge - LEFT, 1,
                              framebuffer_rgb(190, 190, 200));
}
static void begin_cell(int head)
{
    int width = ((int)framebuffer_get_width() - MARGIN - MARGIN - base) / cols;
    end_cell();
    if (!col) row_top = row_bottom = y;
    if (col >= cols) return;
    indent = base + col * width;
    edge = LEFT + width - 12;
    ++col;
    y = row_top; x = LEFT; space = 0;
    cell = head ? 2 : 1;
    if (head) bold++;
}
static void render(const char *s)
{
    int st = BODY, in_a = 0, scale = 1, len = 0;
    char w[96];
    const char *p;

    bold = under = strike = mark = indent = 0;
    pre = code = depth = 0;
    cols = col = cell = 0;
    edge = (int)framebuffer_get_width() - MARGIN;
    x = MARGIN; y = TOP + 12; line_h = 24; nlinks = 0; space = 0; sdepth = 0; nchain = 0;
    for (p = s; *p; ++p) {
        unsigned char c = *p;
        if (c == '<' || c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            if (len) word(w, len, size(scale), ink(st, in_a));
            len = 0;
            if (c != '<') {
                if (!pre) space = 1;
                else if (c == '\n') { x = LEFT; y += line_h; }
                else if (c == ' ') word(" ", 1, size(scale), ink(st, 0));
                else if (c == '\t') word("    ", 4, size(scale), ink(st, 0));
                continue;
            }
        } else {
            if (c == '&') {
                if (starts(p, "&amp;"))       { c = '&'; p += 4; }
                else if (starts(p, "&lt;"))   { c = '<'; p += 3; }
                else if (starts(p, "&gt;"))   { c = '>'; p += 3; }
                else if (starts(p, "&nbsp;")) { c = ' '; p += 5; }
                else if (starts(p, "&quot;")) { c = '"'; p += 5; }
                else if (starts(p, "&apos;")) { c = '\''; p += 5; }
                else if (starts(p, "&#39;"))  { c = '\''; p += 4; }
                else if (starts(p, "&copy;")) {
                    if (len + 3 > (int)sizeof(w)) {
                        word(w, len, size(scale), ink(st, in_a));
                        len = 0;
                    }
                    w[len++] = '('; w[len++] = 'c'; c = ')'; p += 5;
                }
            }
            if (c >= 0x80 && c < 0xC0) continue;     /* rest of a UTF-8 char */
            w[len++] = c >= 32 && c < 127 ? c : '?';
            if (len == (int)sizeof(w)) { word(w, len, size(scale), ink(st, in_a)); len = 0; }
            continue;
        }
        ++p;                                         /* inside a tag */
        int gap = 0, closing = *p == '/', was = sdepth;
        if (closing) { close_tag(p + 1); leave(p + 1); }
        else if (*p != '!' && !is_tag(p, "script") && !is_tag(p, "style") && !is_tag(p, "title"))
            gap = open_tag(p - 1);
        if (gap < 0) {
            p = skip_element(p);
            if (!*p) break;
            continue;
        }
        if (starts(p, "!--")) {
            while (*p && !starts(p, "-->")) ++p;
            if (*p) p += 2;
        } else if (is_tag(p, "script") || is_tag(p, "style") || is_tag(p, "title")) {
            const char *end = is_tag(p, "script") ? "</script" :
                              is_tag(p, "style") ? "</style" : "</title";
            while (*p && !starts(p, end)) ++p;
        } else if (is_tag(p, "img")) {
            char src[256];
            image_t *im;
            read_src(p, src);
            im = src[0] ? get_image(src) : 0;
            if (im) picture(im);
            else { word("[img]", 5, size(scale), ink(st, 0)); space = 1; }
        } else if (is_tag(p, "h1")) { newline(16); st = H1; scale = 2; line_h = 42; }
        else if (is_tag(p, "h2") || is_tag(p, "h3")) { newline(12); st = H2; line_h = 28; }
        else if (is_tag(p, "/h1") || is_tag(p, "/h2") || is_tag(p, "/h3")) {
            newline(8); st = BODY; scale = 1; line_h = 24;
        } else if (is_tag(p, "p")) { newline(10); st = P; }
        else if (is_tag(p, "/p")) { newline(6); st = BODY; }
        else if (is_tag(p, "br")) { if (x == LEFT) y += line_h; else newline(0); }
        else if (is_tag(p, "div") || is_tag(p, "/div")) newline(0);
        else if (is_tag(p, "ul") || is_tag(p, "ol")) {
            newline(2);
            if (depth < LISTS) {
                count[depth++] = is_tag(p, "ol");
                indent += INDENT; x = LEFT;
            }
        } else if (is_tag(p, "/ul") || is_tag(p, "/ol")) {
            newline(2);
            if (depth) { --depth; indent -= INDENT; x = LEFT; }
        } else if (is_tag(p, "li")) {
            int n = depth ? count[depth - 1] : 0;
            newline(2);
            if (n) {
                char num[4];
                int k = 0;
                if (n >= 10) num[k++] = (char)('0' + n / 10 % 10);
                num[k++] = (char)('0' + n % 10);
                num[k++] = '.';
                word(num, k, size(scale), ink(st, 0));
                count[depth - 1]++;
            } else
                word("-", 1, size(scale), ink(st, 0));
            space = 1;
        }
        else if (is_tag(p, "input")) input(p - 1, ink(st, 0));
        else if (is_tag(p, "textarea")) {
            textarea(p - 1);
            while (*p && !starts(p, "</textarea")) ++p;
        } else if (*p != '/' && (js_clickable(p - 1) ||
                                 (is_tag(p, "button") && submits(p - 1)))) {
            number(p - 1, color[A], scale);
            if (is_tag(p, "a")) in_a = 1;
        } else if (is_tag(p, "a")) {
            static char href[256];
            read_href(p, href);
            if (href[0] && number(p - 1, color[A], scale) >= 0) {
                space = 0;
                in_a = 1;
            }
        } else if (is_tag(p, "/a")) in_a = 0;
        else if (is_tag(p, "table")) {
            end_row(); newline(8);
            cols = columns(p); base = indent;
        } else if (is_tag(p, "/table")) {
            end_row(); cols = 0; newline(8);
        } else if (cols && (is_tag(p, "tr") || is_tag(p, "/tr"))) end_row();
        else if (cols && (is_tag(p, "td") || is_tag(p, "th")))
            begin_cell(is_tag(p, "th"));
        else if (cols && (is_tag(p, "/td") || is_tag(p, "/th"))) end_cell();
        else if (is_tag(p, "pre")) {
            newline(8); pre = 1;
            /* the newline right after <pre> is not part of the text */
            p = html_tag_end(p);
            if (p[0] && p[1] == '\r') ++p;
            if (p[0] && p[1] == '\n') ++p;
            if (!*p) break;
            continue;
        }
        else if (is_tag(p, "/pre")) { pre = 0; newline(8); }
        else if (is_tag(p, "code")) code = 1;
        else if (is_tag(p, "/code")) code = 0;
        else if (is_tag(p, "b") || is_tag(p, "strong")) bold++;
        else if (is_tag(p, "/b") || is_tag(p, "/strong")) { if (bold) bold--; }
        else if (is_tag(p, "u")) under = 1;
        else if (is_tag(p, "/u")) under = 0;
        else if (is_tag(p, "s")) strike = 1;
        else if (is_tag(p, "/s")) strike = 0;
        else if (is_tag(p, "mark")) mark = 1;
        else if (is_tag(p, "/mark")) mark = 0;
        else if (is_tag(p, "h4") || is_tag(p, "h5") || is_tag(p, "h6")) {
            newline(8); st = BODY; bold++;
        } else if (is_tag(p, "/h4") || is_tag(p, "/h5") || is_tag(p, "/h6")) {
            newline(6); if (bold) bold--;
        } else if (is_tag(p, "hr")) {
            int hy;
            newline(8);
            hy = y - scroll;
            if (hy >= TOP && hy + 2 < (int)framebuffer_get_height())
                framebuffer_fill_rect(LEFT, hy,
                    (int)framebuffer_get_width() - MARGIN - LEFT, 2, color[BODY]);
            y += 10;
        } else if (is_tag(p, "blockquote")) {
            newline(6); indent += INDENT; x = LEFT;
        } else if (is_tag(p, "/blockquote")) {
            newline(6); if (indent) indent -= INDENT; x = LEFT;
        } else if (is_tag(p, "header") || is_tag(p, "/header") ||
                   is_tag(p, "footer") || is_tag(p, "/footer") ||
                   is_tag(p, "nav") || is_tag(p, "/nav") ||
                   is_tag(p, "section") || is_tag(p, "/section") ||
                   is_tag(p, "article") || is_tag(p, "/article") ||
                   is_tag(p, "main") || is_tag(p, "/main"))
            newline(4);
        if (gap) newline(gap);
        if (size(scale) == 2) line_h = 42;
        else if (closing && sdepth < was && line_h == 42) { newline(0); line_h = 24; }
        p = html_tag_end(p);
        if (!*p) break;
    }
    if (len) word(w, len, size(scale), ink(st, in_a));
}
static void draw(const char *html, const char *url)
{
    uint32_t w = framebuffer_get_width();
    char go[] = "open number: _   Enter: ok";
    framebuffer_fill_rect(0, 0, w, framebuffer_get_height(), back);
    render(html);
    framebuffer_fill_rect(0, 0, w, TOP, framebuffer_rgb(45, 30, 80));
    label(16, url, framebuffer_rgb(255, 255, 255));
    if (pending) go[13] = (char)('0' + pending);
    label((int)w - 260,
          pending ? go :
          editing < 0 ? "j/k scroll  1-9 open  q quit" :
          is_tag(items[editing] + 1, "textarea") ? "Esc: done" : "Enter: ok   Esc: cancel",
          framebuffer_rgb(190, 180, 230));
}
/* the next key; runs timers (and redraws) while waiting */
static char wait_key(const char *html, const char *url, const char *field_id)
{
    char key;
    for (;;) {
        if (kbd_getchar_nonblock(&key))
            return key;
        if (js_tick()) {
            draw(html, url);
            /* a script removed the field being typed in */
            if (field_id && !js_find(field_id))
                return 0x1B;
            continue;
        }
        __asm__ volatile("hlt");            /* wake on the next interrupt */
    }
}
/* turns a link or form address into what the shell expects */
static int go_to(const char *href, char *link)
{
    const char *c;
    int i = 0;
    /* a relative link stays on this host (resolved from its root) */
    for (c = href; *c && !starts(c, "://"); ++c) ;
    if (!*c && href[0] != '/') link[i++] = '/';
    while (*href && i < 255) link[i++] = *href++;
    link[i] = '\0';
    js_close();
    return 1;
}
static int submit_form(const char *form, char *link)
{
    static char url[256];
    return form && js_submit(form, url, sizeof(url)) ? go_to(url, link) : 0;
}
/* typing into item n until Enter (Esc in a textarea); 1: a form was sent */
static int edit(const char *html, const char *url, int n, char *link)
{
    static char value[VALUE_MAX], old[VALUE_MAX];
    char id[64], key;
    const char *t;
    int len, area = is_tag(items[n] + 1, "textarea"), changed = 0, enter = 0;

    js_id(items[n], id);
    if (!(t = js_find(id)))
        return 0;
    js_field(t, old, sizeof(old));
    editing = n;
    draw(html, url);
    for (;;) {
        key = wait_key(html, url, id);
        if (!(t = js_find(id)))
            break;
        if (!area && (key == '\n' || key == '\r')) { enter = 1; break; }
        if (key == 0x1B) {
            if (!area) { js_set_field(t, old); changed = 0; }
            break;
        }
        js_field(t, value, sizeof(value));   /* a timer may have changed it */
        for (len = 0; value[len]; ++len) ;
        if (key == '\b' && len) --len;
        else if (((key >= 32 && key < 127) || (area && key == '\n')) &&
                 len < (area ? VALUE_MAX - 1 : 200))
            value[len++] = key;
        else continue;
        value[len] = '\0';
        changed = 1;
        js_set_field(t, value);
        draw(html, url);
    }
    editing = -1;
    if (changed && (t = js_find(id)))
        js_change(t);
    if (enter && (t = js_find(id)) && submit_form(js_form_of(t), link))
        return 1;
    draw(html, url);
    return 0;
}
/* the user chose item n: 1 if the viewer must open `link` */
static int activate(const char *html, const char *url, int n, char *link)
{
    static char href[256];
    const char *t = items[n], *name = t + 1;
    char id[64];
    int send;

    if (is_tag(name, "textarea") || (is_tag(name, "input") && !is_button_input(t)))
        return edit(html, url, n, link);
    href[0] = '\0';
    if (is_tag(name, "a"))
        read_href(name, href);
    if (js_clickable(t) || submits(t)) {
        send = submits(t);
        js_id(t, id);
        if (js_click(t)) {                   /* not cancelled: default action */
            if (send && (t = js_find(id)) && submit_form(js_form_of(t), link))
                return 1;
            if (href[0] && href[0] != '#' && !starts(href, "javascript:"))
                return go_to(href, link);
        }
        draw(html, url);
        return 0;
    }
    return href[0] ? go_to(href, link) : 0;
}
int web_view(const char *html, const char *url, char *link)
{
    const char *p;
    char key;
    int i, n;

    html = js_open(html);                       /* run the scripts first */
    back = framebuffer_rgb(250, 250, 252);
    nrules = 0;
    for (i = 0; i < STYLES; ++i) color[i] = framebuffer_rgb(35, 35, 40);
    color[A] = framebuffer_rgb(30, 70, 200);
    for (p = html; *p; ++p)
        if (*p == '<' && is_tag(p + 1, "style")) {
            while (*p && *p != '>') ++p;
            if (!*p) break;
            parse_css(p + 1);
        }
    scroll = 0;
    pending = 0;
    draw(html, url);
    for (;;) {
        key = wait_key(html, url, 0);
        n = 0;
        if (pending) {                          /* second digit, or Enter */
            if (key >= '0' && key <= '9') n = pending * 10 + key - '0';
            else if (key == '\n' || key == '\r') n = pending;
            pending = 0;
            if (n < 1 || n > nlinks) { draw(html, url); continue; }
        } else if (key >= '1' && key <= '9' && key - '0' <= nlinks) {
            n = key - '0';
            if (n * 10 <= nlinks) {             /* could be the start of 12 */
                pending = n;
                draw(html, url);
                continue;
            }
        }
        if (n) {
            if (activate(html, url, n - 1, link)) {
                free_images();
                return 1;
            }
            draw(html, url);
            continue;
        }
        if (key == 'q' || key == 0x1B) { js_close(); free_images(); return 0; }
        if (key == 'j' || key == 'k' || key == ' ') {
            scroll += key == 'j' ? 48 : key == 'k' ? -48 : 400;
            if (scroll > y - 200) scroll = y - 200;
            if (scroll < 0) scroll = 0;
            draw(html, url);
        }
    }
}

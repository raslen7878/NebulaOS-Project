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
static int scroll_now(void) { return scroll; }
static int editing = -1;            /* the field being typed in */
static int pending;                 /* first digit of a two digit number */
#define FIELD_W 240
#define VALUE_MAX 1024

/* pictures of the current page, kept so that scrolling does not reload them */
#define IMAGES 8
static struct { char src[256]; image_t img; int ok; } images[IMAGES];
static int nimages;
static int bold, under, strike, mark, indent, italic, slant;
#define LEFT   (MARGIN + indent)
#define INDENT 32
#define LISTS  8
/* <table>: equal columns, no tables inside tables */
static int cols, col, cell, row_top, row_bottom, base, edge, table_edge;
static int cell_below, row_line, row_id;
static int pre, code;               /* inside <pre> / <code> */
static int depth, count[LISTS];     /* open lists; count: next number */
static uint8_t ordered[LISTS];      /* <ol> or <ul> */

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
enum { WIDTH, MAX_WIDTH, MIN_WIDTH };
enum { TOP_SIDE, RIGHT_SIDE, BOTTOM_SIDE, LEFT_SIDE };
#define HAS(set, side) ((set) & (1 << (side)))
enum { F_BOLD = 1, F_UNDER = 2, F_STRIKE = 4, F_ITALIC = 8 };
struct style { uint32_t color; uint8_t scale, display, flags, fmask, caps, set, trans, opacity, align, list;
    uint8_t vis, ws;                        /* visibility, white-space */
    uint8_t spset; int8_t ls, wsp;          /* letter and word spacing */
    uint8_t hset; int16_t h, minh; int cy;  /* heights; cy: where content starts */
    uint8_t oset, ow, os; uint32_t oc;      /* outline */
    uint8_t ovf, ovfset, clipping;          /* overflow: 1 cuts x, 2 cuts y */
    int16_t maxh; int save[4];              /* save: the clip around this one */ int16_t lh, ti; uint8_t has_ti;
    uint8_t has_bg, bg_trans; uint32_t bg;
    /* borders per side: wset, cset say which sides were given */
    uint8_t wset, cset, bw[4], bs[4]; uint32_t bc[4];
    uint8_t pset, sizing; int16_t pad[4];   /* sizing: 2 is border-box */
    int16_t box, bx0, bx1;                  /* box number + 1 and its sides */ int16_t m[4]; uint8_t autos, sized; int16_t size[3], dl, dr;
    uint8_t radius, shadow; int8_t shx, shy; uint32_t shc; };   /* corners, box-shadow */   /* size < 0: percent; dl, dr: what was applied */   /* caps: 1 upper, 2 lower, 3 none; set: which m[] were given */   /* display: 1 none, 2 inline, 3 block; fmask: which flags were given */   /* 0 = not set */
#define RULES 96
#define SELECTOR 64
static struct { char sel[SELECTOR]; int spec; struct style st, imp; } rules[RULES];
static uint8_t order[RULES];        /* rules from the weakest to the strongest */
/* every element seen so far, for sibling selectors; t points at its '<' */
#define NODES 1024
static struct { const char *t; short parent, prev, index; } nodes[NODES];
static int nnodes, root_last = -1;
/* the elements that are open right now, for selectors such as "div p" */
static struct { char tag[10], classes[48], id[24]; int node, last; } chain[32];   /* last: its newest child */
static int nchain;
static struct { char tag[10]; struct style st; int same; } stack[32];
static int nrules, sdepth;
static int closed;                  /* margin sides set by the element just closed */
static int pushed;                 /* this tag added a style */
static int closed_display, closed_pad;   /* closed_pad: padding sides it set */
static int flows(const char *tag, int display);
enum { ALIGN_LEFT = 1, ALIGN_CENTER, ALIGN_RIGHT, ALIGN_JUSTIFY };
/* text-align needs the length of a line before drawing it, so the page is laid
 * out once to measure. A line is known by its y and left edge (table cells). */
#define LINES 600
static struct { int y; short left, free, gaps, seen; uint8_t align, wrapped; } lines[LINES];
static int nlines, measuring;
static int first_line;              /* the next word starts a block: text-indent */
#define LH_NORMAL 32767
enum { B_UNSET, B_SOLID, B_DASHED, B_DOTTED, B_NONE };
#define BOXES 512
static struct { int y0, y1; } boxes[BOXES];
static int nboxes;
static void pop(void);
struct style;
static int fixed_height(const struct style *st, int px);
#define NO_CLIP (1 << 25)
/* the window of overflow:hidden, in page coordinates */
static int clip_x0, clip_x1 = NO_CLIP, clip_y0, clip_y1 = NO_CLIP;
static int scroll_now(void);
static void paint(int px, int py, int w, int h, uint32_t c)
{
    int end = px + w, bottom = py + h, top = clip_y0 - scroll_now(), low = clip_y1 - scroll_now();
    if (px < clip_x0) px = clip_x0;
    if (end > clip_x1) end = clip_x1;
    if (py < top) py = top;
    if (bottom > low) bottom = low;
    if (end > px && bottom > py) framebuffer_fill_rect(px, py, end - px, bottom - py, c);
}
enum { WS_UNSET, WS_NORMAL, WS_PRE, WS_PRE_WRAP, WS_NOWRAP, WS_PRE_LINE };
enum { L_UNSET, L_DISC, L_CIRCLE, L_SQUARE, L_DECIMAL, L_ZERO, L_LOWER_ALPHA,
       L_UPPER_ALPHA, L_LOWER_ROMAN, L_UPPER_ROMAN, L_NONE };
/* rows and cells are placed by the table code, not as ordinary blocks */
static int is_part(const char *t)
{
    return t[0] == 't' && (t[1] == 'd' || t[1] == 'h' || t[1] == 'r') && !t[2];
}
#define ROWS 512
static int row_end[ROWS], nrows;
static int table_border, table_pad;     /* <table border= cellpadding=> */
static int last_trans;              /* 255 - alpha of the colour just parsed */
static int below;                   /* its margin-bottom */
static int mark_y = -1, mark_m;     /* last vertical margin, for collapsing */
static int dd;                      /* inside <dd> */
static void newline(int gap);

static const char *blank(const char *s);
/* a number with an optional fraction or %, for rgb() and hsl() */
static const char *channel(const char *s, int *v, int full)
{
    while (*s == ' ' || *s == ',') ++s;
    if (*s < '0' || *s > '9') return 0;
    for (*v = 0; *s >= '0' && *s <= '9'; ++s) if (*v < 10000) *v = *v * 10 + *s - '0';
    if (*s == '.') for (++s; *s >= '0' && *s <= '9'; ++s) ;
    if (*s == '%') { *v = (*v > 100 ? 100 : *v) * full / 100; ++s; }
    return s;
}
static int hue(int p, int q, int h)
{
    h = (h + 360) % 360;
    if (h < 60) return p + (q - p) * h / 60;
    if (h < 180) return q;
    if (h < 240) return p + (q - p) * (240 - h) / 60;
    return p;
}
/* "0.5", ".5" or "50%" as 0..255; -1 if s is not a number */
static int fraction(const char *s)
{
    int v = 0, div = 1, digits = 0;
    while (*s == ' ' || *s == ',' || *s == '/') ++s;
    for (; *s >= '0' && *s <= '9'; ++s, ++digits) if (v < 1000) v = v * 10 + *s - '0';
    if (*s == '%') return digits ? (v > 100 ? 100 : v) * 255 / 100 : -1;
    v *= 1000;
    if (*s == '.') {
        int f = 0;
        for (++s; *s >= '0' && *s <= '9'; ++s, ++digits)
            if (div < 1000) { f = f * 10 + *s - '0'; div *= 10; }
        v += f * (1000 / div);
        if (*s == '%') return v / 1000 * 255 / 100;
    }
    if (!digits) return -1;
    return v >= 1000 ? 255 : v * 255 / 1000;
}
/* a over b; trans 0 is all a, 255 is all b. Assumes XRGB, 8 bits per channel */
static uint32_t mix(uint32_t a, uint32_t b, int trans)
{
    uint32_t out = 0;
    int k;
    for (k = 0; k < 24; k += 8)
        out |= ((((a >> k) & 255) * (255 - trans) + ((b >> k) & 255) * trans) / 255) << k;
    return out;
}
static int align_value(const char *v)
{
    v = blank(v);
    return starts(v, "center") || starts(v, "-webkit-center") ? ALIGN_CENTER :
           starts(v, "right") || starts(v, "end") ? ALIGN_RIGHT :
           starts(v, "justify") ? ALIGN_JUSTIFY :
           starts(v, "left") || starts(v, "start") ? ALIGN_LEFT : 0;
}
static const char *length(const char *s, int16_t *out);
/* > 0: pixels, < 0: hundredths of the font size (1.5, 150%, 1.5em) */
static int line_height(const char *s)
{
    int v = 0, frac = 0, div = 1, digits = 0;
    int16_t px;
    const char *e;
    s = blank(s);
    if (starts(s, "normal")) return LH_NORMAL;
    for (e = s; *e >= '0' && *e <= '9'; ++e, ++digits) if (v < 1000) v = v * 10 + *e - '0';
    if (*e == '.')
        for (++e; *e >= '0' && *e <= '9'; ++e, ++digits)
            if (div < 100) { frac = frac * 10 + *e - '0'; div *= 10; }
    if (!digits) return 0;
    v = v * 100 + frac * (100 / div);
    if (*e == '%') return -(v / 100);
    if (starts(e, "em")) return -v;
    if (starts(e, "px") || starts(e, "pt") || starts(e, "rem"))
        return length(s, &px) ? px : 0;
    return -v;                                          /* a plain number */
}
static int is_block_tag(const char *tag)
{
    static const char *names[] = { "p", "div", "h1", "h2", "h3", "h4", "h5", "h6",
        "li", "td", "th", "dd", "dt", "blockquote", "section", "article", "center",
        "header", "footer", "nav", "main", "aside", "figcaption" };
    unsigned i, n;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        for (n = 0; names[i][n] && tag[n] == names[i][n]; ++n) ;
        if (!names[i][n] && !tag[n]) return 1;
    }
    return 0;
}
static const char *length(const char *s, int16_t *out);
static int parse_color(const char *s, uint32_t *out);
/* the next word of a value, keeping "rgb(1, 2, 3)" together */
static const char *next_value(const char *s, char end)
{
    int open = 0;
    while (*s && *s != ';' && *s != end && *s != '<' && (open || *s != ' ')) {
        if (*s == '(') ++open;
        if (*s == ')') --open;
        ++s;
    }
    return blank(s);
}
static int more(const char *s, char end) { return *s && *s != ';' && *s != end && *s != '<' && *s != '!'; }
/* one word of a border value: which is 0 width, 1 style, 2 colour, -1 unknown */
static int border_word(const char *s, int *n, uint32_t *c)
{
    int16_t px;
    if (starts(s, "thin")) { *n = 1; return 0; }
    if (starts(s, "medium")) { *n = 3; return 0; }
    if (starts(s, "thick")) { *n = 5; return 0; }
    if (starts(s, "none") || starts(s, "hidden")) { *n = B_NONE; return 1; }
    if (starts(s, "dashed")) { *n = B_DASHED; return 1; }
    if (starts(s, "dotted")) { *n = B_DOTTED; return 1; }
    if (starts(s, "solid") || starts(s, "double") || starts(s, "groove") ||
        starts(s, "ridge") || starts(s, "inset") || starts(s, "outset")) {
        *n = B_SOLID; return 1;
    }
    if ((*s >= '0' && *s <= '9') || *s == '.') {
        if (!length(s, &px)) return -1;
        *n = px > 32 ? 32 : px; return 0;
    }
    if (starts(s, "currentcolor")) { *c = NO_COLOR; return 2; }
    return parse_color(s, c) ? 2 : -1;
}
static void set_side(struct style *st, int side, int which, int n, uint32_t c)
{
    if (which == 0) { st->bw[side] = n; st->wset |= 1 << side; }
    if (which == 1) st->bs[side] = n;
    if (which == 2) { st->bc[side] = c; st->cset |= 1 << side; }
}
/* every border property; s points after "border" */
static void border(const char *s, char end, struct style *st)
{
    static const char *sides[4] = { "-top", "-right", "-bottom", "-left" };
    static const char *parts[3] = { "-width:", "-style:", "-color:" };
    int side = -1, only = -1, i, k, n = 0, count = 0, v[4];
    uint32_t c = NO_COLOR, cs[4];
    for (i = 0; i < 4; ++i)
        if (starts(s, sides[i])) { side = i; while (*s && *s != ':' && *s != '-') ++s;
            ++s; while (*s && *s != ':' && *s != '-') ++s; break; }
    for (i = 0; i < 3; ++i)
        if (starts(s, parts[i])) only = i;
    if (only >= 0) s += 7;
    else if (*s == ':') ++s;
    else return;                                /* border-radius and friends */
    s = blank(s);
    if (only < 0) {                             /* "2px solid red" */
        int width = 3, style = B_NONE;
        uint32_t colour = NO_COLOR;
        for (; more(s, end); s = next_value(s, end)) {
            k = border_word(s, &n, &c);
            if (k == 0) width = n;
            if (k == 1) style = n;
            if (k == 2) colour = c;
        }
        for (i = 0; i < 4; ++i)
            if (side < 0 || side == i) {
                set_side(st, i, 0, width, 0);
                set_side(st, i, 1, style, 0);
                set_side(st, i, 2, 0, colour);
            }
        return;
    }
    for (; count < 4 && more(s, end); s = next_value(s, end)) {
        k = border_word(s, &n, &c);
        if (k != only) return;
        v[count] = n; cs[count++] = c;
    }
    if (!count) return;
    for (i = 0; i < 4; ++i) {                   /* 1 to 4 values, as for margin */
        int from = i < count ? i : i == 3 && count > 1 ? 1 : i == 2 ? 0 : count > 1 ? 1 : 0;
        if (side < 0) set_side(st, i, only, v[from], cs[from]);
    }
    if (side >= 0) set_side(st, side, only, v[0], cs[0]);
}
static int border_size(const struct style *st, int side)
{
    if (st->bs[side] == B_UNSET || st->bs[side] == B_NONE) return 0;
    return HAS(st->wset, side) ? st->bw[side] : 3;
}
static int outline_size(const struct style *st)
{
    if (st->os == B_UNSET || st->os == B_NONE) return 0;
    return st->oset & 1 ? st->ow : 3;
}
static int hidden(void)
{
    return sdepth && stack[sdepth - 1].st.vis == 2;
}
static int has_box(const struct style *st)
{
    return st->has_bg || st->shadow == 1 || st->ovf || (st->hset & 4 && st->maxh >= 0) || st->h || st->minh || outline_size(st) || st->pad[0] || st->pad[1] || st->pad[2] || st->pad[3] ||
           border_size(st, 0) || border_size(st, 1) ||
           border_size(st, 2) || border_size(st, 3);
}
/* one keyword of list-style-type; 0 if it is something else */
static int list_value(const char *s)
{
    static const struct { const char *n; int type; } names[] = {
        {"disc",L_DISC}, {"circle",L_CIRCLE}, {"square",L_SQUARE}, {"none",L_NONE},
        {"decimal-leading-zero",L_ZERO}, {"decimal",L_DECIMAL},
        {"lower-alpha",L_LOWER_ALPHA}, {"lower-latin",L_LOWER_ALPHA},
        {"upper-alpha",L_UPPER_ALPHA}, {"upper-latin",L_UPPER_ALPHA},
        {"lower-roman",L_LOWER_ROMAN}, {"upper-roman",L_UPPER_ROMAN} };
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (starts(s, names[i].n)) return names[i].type;
    return L_UNSET;
}
/* returns 0 if s is not a colour we know; its transparency goes to last_trans */
static int parse_color(const char *s, uint32_t *out)
{
    static const struct { const char *n; uint32_t rgb; } known[] = {
        {"white",0xffffff}, {"black",0}, {"red",0xc81e1e}, {"green",0x148232},
        {"blue",0x1e46c8}, {"gray",0x6e6e6e}, {"grey",0x6e6e6e}, {"yellow",0xe6be00},
        {"orange",0xe67800}, {"purple",0x782896}, {"navy",0x000080}, {"teal",0x008080},
        {"pink",0xe66496}, {"silver",0xc0c0c0}, {"maroon",0x800000}, {"lime",0x00ff00},
        {"aqua",0x00ffff}, {"cyan",0x00ffff}, {"fuchsia",0xff00ff}, {"magenta",0xff00ff},
        {"olive",0x808000}, {"brown",0xa52a2a}, {"gold",0xffd700}, {"violet",0xee82ee},
        {"indigo",0x4b0082}, {"crimson",0xdc143c}, {"coral",0xff7f50},
        {"salmon",0xfa8072}, {"khaki",0xf0e68c}, {"beige",0xf5f5dc},
        {"ivory",0xfffff0}, {"lightgray",0xd3d3d3}, {"lightgrey",0xd3d3d3},
        {"darkgray",0xa9a9a9}, {"darkgrey",0xa9a9a9}, {"lightblue",0xadd8e6},
        {"darkblue",0x00008b}, {"darkred",0x8b0000}, {"darkgreen",0x006400},
        {"skyblue",0x87ceeb}, {"tomato",0xff6347}, {"whitesmoke",0xf5f5f5} };
    int v[8], n = 0, i;
    s = blank(s);
    last_trans = 0;
    if (starts(s, "transparent")) { *out = 0; last_trans = 255; return 1; }
    if (*s == '#') {
        for (++s; n < 8 && hex(*s) >= 0; ++s) v[n++] = hex(*s);
        if (n == 6 || n == 8)
            *out = framebuffer_rgb(v[0]*16+v[1], v[2]*16+v[3], v[4]*16+v[5]);
        else if (n == 3 || n == 4)
            *out = framebuffer_rgb(v[0]*17, v[1]*17, v[2]*17);
        else return 0;
        if (n == 8) last_trans = 255 - (v[6]*16 + v[7]);
        if (n == 4) last_trans = 255 - v[3]*17;
        return 1;
    }
    if (starts(s, "rgb") || starts(s, "hsl")) {
        int is_hsl = low(*s) == 'h';
        while (*s && *s != '(' && *s != ';' && *s != '<') ++s;
        if (*s++ != '(') return 0;
        for (n = 0; n < 3; ++n)
            if (!(s = channel(s, &v[n], is_hsl ? 100 : 255))) return 0;
        if (is_hsl) {
            int h = v[0] % 360, sat = v[1] > 100 ? 100 : v[1], l = v[2] > 100 ? 100 : v[2];
            int q = l < 50 ? l * (100 + sat) / 100 : l + sat - l * sat / 100;
            int p = 2 * l - q;
            v[0] = hue(p, q, h + 120) * 255 / 100;
            v[1] = hue(p, q, h) * 255 / 100;
            v[2] = hue(p, q, h - 120) * 255 / 100;
        }
        for (n = 0; n < 3; ++n) if (v[n] > 255) v[n] = 255;
        *out = framebuffer_rgb(v[0], v[1], v[2]);
        n = fraction(s);
        if (n >= 0) last_trans = 255 - n;
        return 1;
    }
    for (i = 0; i < (int)(sizeof(known) / sizeof(known[0])); ++i) {
        for (n = 0; known[i].n[n] && low(s[n]) == known[i].n[n]; ++n) ;
        if (!known[i].n[n] && !(low(s[n]) >= 'a' && low(s[n]) <= 'z')) {
            uint32_t c = known[i].rgb;
            *out = framebuffer_rgb(c >> 16, c >> 8 & 255, c & 255);
            return 1;
        }
    }
    return 0;
}
/* the "background" shorthand: the colour may come after url(), repeat, ... */
static void set_back(const char *s, struct style *st)
{
    uint32_t c;
    if (parse_color(s, &c)) { st->bg = c; st->bg_trans = last_trans; st->has_bg = 1; }
}
static void background(const char *s, char end, struct style *st)
{
    uint32_t c;
    while (*(s = blank(s)) && *s != ';' && *s != end && *s != '<') {
        if (starts(s, "none")) { st->has_bg = 1; st->bg_trans = 255; return; }
        if (parse_color(s, &c)) { set_back(s, st); return; }
        while (*s && *s != ' ' && *s != ';' && *s != end && *s != '<') ++s;
    }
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
/* one margin value in pixels: px, em, rem, pt, % or auto; returns what follows.
 * auto and negative values count as 0. */
static const char *length(const char *s, int16_t *out)
{
    int v = 0, frac = 0, div = 1, minus = 0;
    s = blank(s);
    if (starts(s, "auto")) { *out = 0; return s + 4; }
    if (*s == '-') { minus = 1; ++s; }
    if (!((*s >= '0' && *s <= '9') || *s == '.')) return 0;
    for (; *s >= '0' && *s <= '9'; ++s) if (v < 10000) v = v * 10 + *s - '0';
    if (*s == '.')
        for (++s; *s >= '0' && *s <= '9'; ++s)
            if (div < 100) { frac = frac * 10 + *s - '0'; div *= 10; }
    v = v * 100 + frac * (100 / div);                  /* hundredths */
    if (starts(s, "em")) { v *= 16; s += 2; }
    else if (starts(s, "rem")) { v *= 16; s += 3; }
    else if (starts(s, "pt")) { v = v * 4 / 3; s += 2; }
    else if (starts(s, "%")) {
        v = v / 100 * ((int)framebuffer_get_width() - 2 * MARGIN);
        ++s;
    } else if (starts(s, "px")) s += 2;
    v /= 100;
    *out = minus ? 0 : v > 10000 ? 10000 : v;
    return s;
}
/* margin and margin-top/right/bottom/left; s points after "margin" */
static void margin(const char *s, struct style *st)
{
    static const char *side[4] = { "-top:", "-right:", "-bottom:", "-left:" };
    int16_t v[4];
    int i, n = 0, autos = 0;
    const char *next;
    for (i = 0; i < 4; ++i)
        if (starts(s, side[i])) {
            const char *val = s;
            while (*val++ != ':') ;
            if (length(val, &v[0])) {
                st->m[i] = v[0] > 400 ? 400 : v[0];
                st->set |= 1 << i;
                st->autos &= ~(1 << i);
                if (starts(blank(val), "auto")) st->autos |= 1 << i;
            }
            return;
        }
    if (*s != ':') return;
    for (++s; n < 4 && (next = length(s, &v[n])); s = next) {
        if (starts(blank(s), "auto")) autos |= 1 << n;
        if (v[n] > 400) v[n] = 400;
        ++n;
    }
    if (!n) return;
    st->autos = 0;
    for (i = 0; i < 4; ++i) {   /* 1: all; 2: v h; 3: t h b; 4: t r b l */
        int from = i < n ? i : i == LEFT_SIDE && n > 1 ? 1 : i == BOTTOM_SIDE ? 0 : n > 1 ? 1 : 0;
        st->m[i] = v[from];
        if (autos & (1 << from)) st->autos |= 1 << i;
    }
    st->set = 15;
}
/* width, max-width, min-width; "auto" and "none" give 0 */
static void sizing(const char *s, int which, struct style *st)
{
    int16_t v = 0;
    const char *end;
    s = blank(s);
    if (!starts(s, "auto") && !starts(s, "none")) {
        end = s;
        while ((*end >= '0' && *end <= '9') || *end == '.') ++end;
        if (*end == '%') {                  /* of the parent: resolved later */
            v = pixels(s);
            v = -(v > 100 ? 100 : v);
        } else if (!length(s, &v))
            return;
    }
    st->size[which] = v;
    st->sized |= 1 << which;
}
/* font size in pixels, 8 to 64; 16 is the size of the bitmap font */
static int font_scale(const char *s)
{
    static const struct { const char *n; int px; } words[] = {
        {"xx-small",9}, {"x-small",10}, {"smaller",13}, {"small",13}, {"medium",16},
        {"larger",19}, {"large",18}, {"x-large",24}, {"xx-large",32}, {"xxx-large",48} };
    int16_t px = 0;
    const char *e;
    int i;
    s = blank(s);
    for (i = 0; i < 10; ++i)
        if (starts(s, words[i].n)) return words[i].px;
    for (e = s; (*e >= '0' && *e <= '9') || *e == '.'; ++e) ;
    if (e == s) return 0;
    if (*e == '%') px = pixels(s) * 16 / 100;
    else if (!length(s, &px)) return 0;
    return px > 64 ? 64 : px < 8 ? 8 : px;
}
/* "name: value; ..." up to one of the characters that end the block */
static int is_important(const char *s, char end)
{
    for (; *s && *s != ';' && *s != end && *s != '<'; ++s)
        if (*s == '!' && starts(blank(s + 1), "important")) return 1;
    return 0;
}
static void declarations(const char *s, char end, struct style *st, int important)
{
    while (*s && *s != end && *s != '<') {
        s = blank(s);
        if (is_important(s, end) != important) {
            /* read by the other pass */
        } else if (starts(s, "color:")) {
            if (parse_color(s + 6, &st->color)) st->trans = last_trans;
        } else if (starts(s, "text-align:")) {
            int v = align_value(s + 11);
            if (v) st->align = v;
        } else if (starts(s, "border") && !starts(s, "border-radius")) {
            border(s + 6, end, st);
        } else if (starts(s, "list-style-type:") || starts(s, "list-style:")) {
            const char *v = s;
            while (*v++ != ':') ;
            for (v = blank(v); more(v, end); v = next_value(v, end))
                if (list_value(v)) st->list = list_value(v);
        } else if (starts(s, "line-height:")) {
            int v = line_height(s + 12);
            if (v) st->lh = v;
        } else if (starts(s, "text-indent:")) {
            int16_t v;                          /* negative values count as 0 */
            if (length(s + 12, &v)) { st->ti = v > 400 ? 400 : v; st->has_ti = 1; }
        } else if (starts(s, "opacity:")) {
            int v = fraction(blank(s + 8));
            if (v >= 0) st->opacity = v * 100 / 255 + 1;     /* 0 = not set */
        }
        else if (starts(s, "background:")) background(s + 11, end, st);
        else if (starts(s, "background-color:")) set_back(s + 17, st);
        else if (starts(s, "font-weight:")) {
            const char *v = blank(s + 12);
            int on = starts(v, "bold") || (*v >= '6' && *v <= '9');
            if (on || starts(v, "normal") || starts(v, "lighter") ||
                (*v >= '1' && *v <= '5')) {
                st->fmask |= F_BOLD;
                st->flags = on ? st->flags | F_BOLD : st->flags & ~F_BOLD;
            }
        } else if (starts(s, "font-style:")) {
            const char *v = blank(s + 11);
            st->fmask |= F_ITALIC;
            if (starts(v, "italic") || starts(v, "oblique")) st->flags |= F_ITALIC;
            else st->flags &= ~F_ITALIC;
        } else if (starts(s, "border-radius:")) {
            const char *v = blank(s + 14);
            int n = 0;
            while (*v >= '0' && *v <= '9' && n < 100) n = n * 10 + *v++ - '0';
            st->radius = n > 24 ? 24 : n;
        } else if (starts(s, "box-shadow:")) {
            const char *v = blank(s + 11);
            int at[2] = { 0, 0 }, k;
            uint32_t c = framebuffer_rgb(170, 170, 180);
            st->shadow = !starts(v, "none") ? 1 : 2;
            for (k = 0; k < 3; ++k) {           /* x, y and an ignored blur */
                int sign = *v == '-' ? -1 : 1, n = 0;
                if (*v == '-') ++v;
                if (*v < '0' || *v > '9') break;
                while (*v >= '0' && *v <= '9' && n < 1000) n = n * 10 + *v++ - '0';
                while (*v == 'p' || *v == 'x') ++v;
                if (k < 2) at[k] = sign * (n > 40 ? 40 : n);
                v = blank(v);
            }
            parse_color(v, &c);
            st->shx = at[0]; st->shy = at[1]; st->shc = c;
        } else if (starts(s, "text-decoration:") || starts(s, "text-decoration-line:")) {
            const char *v = s;
            int bits = 0, known = 0;
            while (*v++ != ':') ;
            for (; *v && *v != ';' && *v != end && *v != '<'; ++v) {
                if (starts(v, "underline")) { bits |= F_UNDER; known = 1; }
                else if (starts(v, "line-through")) { bits |= F_STRIKE; known = 1; }
                else if (starts(v, "none")) known = 1;
            }
            if (known) {
                st->fmask |= F_UNDER | F_STRIKE;
                st->flags = (st->flags & (F_BOLD | F_ITALIC)) | bits;
            }
        }
        else if (starts(s, "display:")) {
            const char *v = blank(s + 8);
            st->display = starts(v, "none") ? 1 : starts(v, "inline") ? 2 : 3;
        }
        else if (starts(s, "font-size:")) st->scale = font_scale(s + 10);
        else if (starts(s, "width:")) sizing(s + 6, WIDTH, st);
        else if (starts(s, "max-width:")) sizing(s + 10, MAX_WIDTH, st);
        else if (starts(s, "min-width:")) sizing(s + 10, MIN_WIDTH, st);
        else if (starts(s, "padding")) {          /* same forms as margin */
            struct style t = { .color = NO_COLOR };
            int i;
            margin(s + 7, &t);
            for (i = 0; i < 4; ++i)
                if (HAS(t.set, i)) st->pad[i] = t.m[i];
            st->pset |= t.set;
        } else if (starts(s, "overflow:") || starts(s, "overflow-x:") ||
                   starts(s, "overflow-y:")) {
            char axis = low(s[9]) == 'x' ? 'x' : low(s[9]) == 'y' ? 'y' : 0;
            const char *v = blank(s + (axis ? 11 : 9));
            int n, i;
            for (n = 0; n < 2 && more(v, end); ++n, v = next_value(v, end)) {
                int cut = starts(v, "hidden") || starts(v, "clip") ? 2 :
                          starts(v, "auto") || starts(v, "scroll") ? 1 : 0;
                for (i = 0; i < 2; ++i) {           /* i: 0 is x, 1 is y */
                    if (axis ? (axis == 'x') == (i != 0) : n == 1 && !i) continue;
                    /* there is no scrolling inside a box: auto and scroll
                     * keep all the height, and only cut the width */
                    st->ovf = (st->ovf & ~(1 << i)) | ((i ? cut == 2 : cut != 0) << i);
                    st->ovfset |= 1 << i;
                }
            }
        } else if (starts(s, "max-height:")) {
            const char *v = blank(s + 11), *e = v;
            int16_t px = 0;
            while ((*e >= '0' && *e <= '9') || *e == '.') ++e;
            if (starts(v, "none") || (*e != '%' && length(v, &px))) {
                st->maxh = starts(v, "none") ? -1 : px > 2000 ? 2000 : px;
                st->hset |= 4;
            }
        } else if (starts(s, "visibility:")) {
            const char *v = blank(s + 11);
            st->vis = starts(v, "visible") ? 1 : starts(v, "hidden") ||
                      starts(v, "collapse") ? 2 : st->vis;
        } else if (starts(s, "white-space:")) {
            const char *v = blank(s + 12);
            st->ws = starts(v, "pre-wrap") ? WS_PRE_WRAP :
                     starts(v, "pre-line") ? WS_PRE_LINE :
                     starts(v, "pre") ? WS_PRE :
                     starts(v, "nowrap") ? WS_NOWRAP :
                     starts(v, "normal") ? WS_NORMAL : st->ws;
        } else if (starts(s, "letter-spacing:") || starts(s, "word-spacing:")) {
            int letter = low(*s) == 'l';
            const char *v = blank(s + (letter ? 15 : 13));
            int16_t px = 0;                     /* negative values count as 0 */
            if (starts(v, "normal") || length(v, &px)) {
                if (px > 64) px = 64;
                if (letter) st->ls = px; else st->wsp = px;
                st->spset |= letter ? 1 : 2;
            }
        } else if (starts(s, "height:") || starts(s, "min-height:")) {
            int least = low(*s) == 'm';
            const char *v = blank(s + (least ? 11 : 7));
            const char *e = v;
            int16_t px = 0;                     /* % needs the parent: ignored */
            while ((*e >= '0' && *e <= '9') || *e == '.') ++e;
            if (*e != '%' && length(v, &px)) {
                if (px > 2000) px = 2000;
                if (least) st->minh = px; else st->h = px;
                st->hset |= least ? 2 : 1;
            }
        } else if (starts(s, "outline")) {
            struct style t = { .color = NO_COLOR };
            border(s + 7, end, &t);             /* same words as a border */
            if (HAS(t.wset, 0)) { st->ow = t.bw[0]; st->oset |= 1; }
            if (t.bs[0]) st->os = t.bs[0];
            if (HAS(t.cset, 0)) { st->oc = t.bc[0]; st->oset |= 2; }
        } else if (starts(s, "box-sizing:")) {
            st->sizing = starts(blank(s + 11), "border-box") ? 2 : 1;
        } else if (starts(s, "margin")) {
            margin(s + 6, st);
        } else if (starts(s, "text-transform:")) {
            const char *v = blank(s + 15);
            st->caps = starts(v, "uppercase") ? 1 : starts(v, "lowercase") ? 2 : starts(v, "capitalize") ? 4 : 3;
        }
        while (*s && *s != ';' && *s != end && *s != '<') ++s;
        if (*s == ';') ++s;
    }
}
/* Does the screen satisfy the list of an "@media" rule, which runs from q to
 * end? Only width, orientation and the screen type are known; a query with
 * anything else does not match. */
static int media_matches(const char *q, const char *end)
{
    int width = (int)framebuffer_get_width(), ok = 1, negate = 0;

    for (;; ++q) {
        if (q >= end || *q == ',') {
            if (ok != negate) return 1;
            if (q >= end) return 0;
            ok = 1; negate = 0;
        } else if (starts(q, "not ")) {
            negate = 1; q += 3;
        } else if (starts(q, "print") || starts(q, "speech")) {
            ok = 0;
        } else if (*q == '(') {
            const char *v = blank(q + 1);
            int most = starts(v, "max-width:"), least = starts(v, "min-width:");
            if (most || least) {
                int n = 0;
                v = blank(v + 10);
                while (*v >= '0' && *v <= '9' && n < 100000) n = n * 10 + *v++ - '0';
                while (*v == '.' || (*v >= '0' && *v <= '9')) ++v;
                if (starts(v, "em") || starts(v, "rem")) n *= 16;
                if (most ? width > n : width < n) ok = 0;
            } else if (!starts(v, "orientation: landscape") &&
                       !starts(v, "orientation:landscape")) {
                ok = 0;
            }
            while (q < end && *q != ')') ++q;
            if (q >= end) --q;
        }
    }
}
/* selectors: tag, .class, #id and lists of them; anything else is ignored.
 * A background colour is only meant for the page, so only body may set it. */
static void parse_rules(const char *s, const char *end, int nested)
{
    while (*(s = blank(s)) && (!end || s < end) && !starts(s, "</style")) {
        const char *sel = s, *body;
        int level = 0;
        while (*s && *s != '{' && *s != '<') ++s;
        if (*s != '{') return;
        body = s + 1;
        do {                                    /* over nested {{}} too */
            if (*s == '{') ++level;
            else if (*s == '}') --level;
            ++s;
        } while (*s && level);
        if (*sel == '@') {
            if (starts(sel, "@media") && nested < 4 &&
                media_matches(sel + 6, body - 1))
                parse_rules(body, level ? 0 : s - 1, nested + 1);
            continue;
        }
        while (sel < body - 1) {
            /* one selector of the list, with single spaces and bare '>' */
            char name[SELECTOR];
            int n = 0, k, good = 1, spec = 0, space = 0, in = 0;
            struct style st = { .color = NO_COLOR }, imp = { .color = NO_COLOR };
            for (sel = blank(sel); sel < body - 1 && (in || *sel != ','); ++sel) {
                char ch = low(*sel);
                int comb = !in && (ch == '>' || ch == '+' || ch == '~');
                if (!in && (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t')) { space = 1; continue; }
                if (ch == '[' || ch == '(') ++in;
                if (ch == ']' || ch == ')') --in;
                if (n + 2 >= SELECTOR) { good = 0; continue; }
                if (space && n && !comb && name[n - 1] != '>' && name[n - 1] != '+' &&
                    name[n - 1] != '~') name[n++] = ' ';
                space = 0;
                name[n++] = ch;
            }
            if (*sel == ',') ++sel;
            name[n] = '\0';
            if (!good || !n || nrules == RULES) continue;
            for (k = 0, in = 0; k < n; ++k) {   /* ids, then classes, then tags */
                char ch = name[k];
                if (ch == ']' || ch == ')') --in;
                if (!in) {
                    if (ch == '#') spec += 10000;
                    else if (ch == '.' || ch == '[' || ch == ':') spec += 100;
                    else if (ch >= 'a' && ch <= 'z' &&
                             (!k || name[k - 1] == ' ' || name[k - 1] == '>' ||
                              name[k - 1] == '+' || name[k - 1] == '~')) ++spec;
                }
                if (ch == '[' || ch == '(') ++in;
            }
            declarations(body, '}', &st, 0);
            declarations(body, '}', &imp, 1);
            if (n == 4 && starts(name, "body") && imp.has_bg) {
                st.has_bg = 1; st.bg = imp.bg; st.bg_trans = imp.bg_trans;
                imp.has_bg = 0;
            }
            if (n == 4 && starts(name, "body") && st.has_bg) {
                back = mix(st.bg, framebuffer_rgb(250, 250, 252), st.bg_trans);
                st.has_bg = 0;
            }
            for (k = 0; k <= n; ++k) rules[nrules].sel[k] = name[k];
            rules[nrules].spec = spec;
            rules[nrules].imp = imp;
            rules[nrules].st = st;
            for (k = nrules; k && rules[order[k - 1]].spec > spec; --k)
                order[k] = order[k - 1];        /* equal: the later one wins */
            order[k] = nrules++;
        }
    }
}
static void parse_css(const char *s) { parse_rules(s, 0, 0); }
static void merge(struct style *to, const struct style *from)
{
    if (from->color != NO_COLOR) { to->color = from->color; to->trans = from->trans; }
    if (from->opacity) to->opacity = from->opacity;
    if (from->align) to->align = from->align;
    if (from->list) to->list = from->list;
    if (from->lh) to->lh = from->lh;
    if (from->has_bg) { to->has_bg = 1; to->bg = from->bg; to->bg_trans = from->bg_trans; }
    {
        int i;
        for (i = 0; i < 4; ++i) {
            if (HAS(from->wset, i)) to->bw[i] = from->bw[i];
            if (from->bs[i]) to->bs[i] = from->bs[i];
            if (HAS(from->cset, i)) to->bc[i] = from->bc[i];
        }
        for (i = 0; i < 4; ++i)
            if (HAS(from->pset, i)) to->pad[i] = from->pad[i];
        to->pset |= from->pset;
        if (from->sizing) to->sizing = from->sizing;
        to->wset |= from->wset;
        to->cset |= from->cset;
    }
    if (from->has_ti) { to->ti = from->ti; to->has_ti = 1; }
    if (from->scale) to->scale = from->scale;
    if (from->display) to->display = from->display;
    to->flags = (to->flags & ~from->fmask) | (from->flags & from->fmask);
    if (from->radius) to->radius = from->radius;
    if (from->shadow) {
        to->shadow = from->shadow;
        to->shx = from->shx; to->shy = from->shy; to->shc = from->shc;
    }
    to->fmask |= from->fmask;
    {
        int i;
        for (i = 0; i < 4; ++i)
            if (HAS(from->set, i)) {
                to->m[i] = from->m[i];
                to->autos = (to->autos & ~(1 << i)) | (from->autos & (1 << i));
            }
        to->set |= from->set;
        for (i = 0; i < 3; ++i)
            if (HAS(from->sized, i)) to->size[i] = from->size[i];
        to->sized |= from->sized;
    }
    if (from->caps) to->caps = from->caps;
    if (from->vis) to->vis = from->vis;
    if (from->ws) to->ws = from->ws;
    if (from->spset & 1) to->ls = from->ls;
    if (from->spset & 2) to->wsp = from->wsp;
    to->spset |= from->spset;
    if (from->hset & 1) to->h = from->h;
    if (from->hset & 2) to->minh = from->minh;
    if (from->hset & 4) to->maxh = from->maxh;
    to->hset |= from->hset;
    {
        int i;
        for (i = 0; i < 2; ++i)
            if (HAS(from->ovfset, i))
                to->ovf = (to->ovf & ~(1 << i)) | (from->ovf & (1 << i));
        to->ovfset |= from->ovfset;
    }
    if (from->oset & 1) to->ow = from->ow;
    if (from->os) to->os = from->os;
    if (from->oset & 2) to->oc = from->oc;
    to->oset |= from->oset;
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
/* the tag name of a node */
static void node_tag(int node, char name[10])
{
    const char *t = nodes[node].t + 1;
    int n = 0;
    for (; n < 9 && ((low(*t) >= 'a' && low(*t) <= 'z') || (n && *t >= '0' && *t <= '9')); ++t)
        name[n++] = low(*t);
    name[n] = '\0';
}
static int void_tag(const char *name)
{
    static const char *names[] = { "br", "hr", "img", "input", "meta", "link",
        "source", "wbr", "area", "base", "col", "embed" };
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (matches(names[i], name, "", "")) return 1;
    return 0;
}
/* these end the one before them, so their end tag is often left out */
static int optional_end(const char *name)
{
    static const char *names[] = { "li", "p", "td", "th", "tr", "dt", "dd", "option" };
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (matches(names[i], name, "", "")) return 1;
    return 0;
}
/* no element follows this one inside its parent: looks ahead in the page */
static int last_child(int node)
{
    char own[10], open[16][10];
    const char *p;
    int depth = 0, done;
    node_tag(node, own);
    done = void_tag(own);
    for (p = html_tag_end(nodes[node].t); *p; ++p) {
        int closing, n = 0, i;
        char name[10];
        if (*p != '<') continue;
        if (p[1] == '!') {                      /* comments */
            if (p[2] == '-' && p[3] == '-') {
                for (p += 4; *p && !starts(p, "-->"); ++p) ;
                if (!*p) break;
            }
            continue;
        }
        closing = p[1] == '/';
        for (i = 1 + closing; n < 9 && ((low(p[i]) >= 'a' && low(p[i]) <= 'z') ||
             (n && p[i] >= '0' && p[i] <= '9')); ++i)
            name[n++] = low(p[i]);
        name[n] = '\0';
        if (!n) continue;
        if (closing) {
            for (i = depth - 1; i >= 0 && !matches(open[i], name, "", ""); --i) ;
            if (i >= 0) depth = i;
            else if (!done && matches(own, name, "", "")) { done = 1; depth = 0; }
            else return 1;                      /* the parent closes */
        } else {
            if (depth && optional_end(name) && matches(open[depth - 1], name, "", ""))
                --depth;
            if (!depth && (done || (optional_end(own) && matches(own, name, "", ""))))
                return 0;                       /* a sibling */
            if (!void_tag(name) && depth < 16) {
                for (i = 0; i <= n; ++i) open[depth][i] = name[i];
                ++depth;
            }
        }
        p = html_tag_end(p);
        if (!*p) break;
    }
    return 1;
}
/* the number in :nth-child(an+b), "odd" or "even" */
static int nth(const char *s, int index)
{
    int a = 0, b = 0, sign = 1, v = 0, digits = 0;
    if (starts(s, "odd")) return index % 2 == 1;
    if (starts(s, "even")) return index % 2 == 0;
    if (*s == '-') { sign = -1; ++s; } else if (*s == '+') ++s;
    for (; *s >= '0' && *s <= '9'; ++s, ++digits) if (v < 1000) v = v * 10 + *s - '0';
    if (*s == 'n') {
        a = sign * (digits ? v : 1);
        ++s;
        sign = 1; v = 0;
        if (*s == '-') { sign = -1; ++s; } else if (*s == '+') ++s;
        for (; *s >= '0' && *s <= '9'; ++s) if (v < 1000) v = v * 10 + *s - '0';
        b = sign * v;
    } else
        b = sign * v;
    if (!a) return index == b;
    return (index - b) % a == 0 && (index - b) / a >= 0;
}
/* [name], [name=v], ~= |= ^= $= *=; values are compared ignoring case */
static int attribute(const char *part, const char *t)
{
    char name[24], value[64], have[96];
    int n = 0, len = 0, have_len = 0, i, j;
    char op = 0, quote = 0;
    for (++part; *part && *part != ']' && *part != '=' && n < 23; ++part) {
        if ((part[0] == '~' || part[0] == '|' || part[0] == '^' || part[0] == '$' ||
             part[0] == '*') && part[1] == '=') { op = *part++; break; }
        name[n++] = *part;
    }
    name[n] = '\0';
    if (!html_attr(t, name, have, sizeof(have))) return 0;
    if (*part != '=') return 1;
    ++part;
    if (*part == '"' || *part == '\'') quote = *part++;
    for (; *part && (quote ? *part != quote : *part != ']') && len < 63; ++part)
        value[len++] = *part;
    while (have[have_len]) ++have_len;
    for (i = 0; i + len <= have_len; ++i) {
        for (j = 0; j < len && low(have[i + j]) == value[j]; ++j) ;
        if (j < len) continue;
        if (op == '*') return len > 0;
        if (op == '^') return len > 0 && i == 0;
        if (op == '$') { if (len > 0 && i + len == have_len) return 1; continue; }
        if (op == '~') {
            if (len && (!i || have[i - 1] == ' ') && (!have[i + len] || have[i + len] == ' '))
                return 1;
            continue;
        }
        if (op == '|') return i == 0 && (!have[len] || have[len] == '-');
        return i == 0 && len == have_len;
    }
    return 0;
}
/* ":first-child" and friends; :hover and other states never match */
static int pseudo(const char *part, int node)
{
    char name[10];
    if (node < 0) return 0;
    if (starts(part, ":first-child")) return nodes[node].index == 1;
    if (starts(part, ":last-child")) return last_child(node);
    if (starts(part, ":only-child")) return nodes[node].index == 1 && last_child(node);
    if (starts(part, ":nth-child(")) return nth(part + 11, nodes[node].index);
    if (starts(part, ":link")) {
        node_tag(node, name);
        return matches("a", name, "", "");
    }
    return 0;
}
/* does sel[0..len), such as "a.x[href]:first-child", name this node? */
static int compound(const char *sel, int len, int node)
{
    char tag[10], classes[96], id[32];
    int i = 0;
    if (node < 0 || len <= 0) return 0;
    while (i < len) {
        char part[SELECTOR];
        int n = 0, in = 0;
        do {
            if (sel[i] == '[' || sel[i] == '(') ++in;
            if (sel[i] == ']' || sel[i] == ')') --in;
            part[n++] = sel[i++];
        } while (i < len && (in || (sel[i] != '.' && sel[i] != '#' &&
                                    sel[i] != '[' && sel[i] != ':')));
        part[n] = '\0';
        if (part[0] == '*') continue;
        if (part[0] == '[') { if (!attribute(part, nodes[node].t)) return 0; }
        else if (part[0] == ':') { if (!pseudo(part, node)) return 0; }
        else {
            node_tag(node, tag);
            classes[0] = id[0] = '\0';
            if (part[0] == '.') html_attr(nodes[node].t, "class", classes, sizeof(classes));
            if (part[0] == '#') html_attr(nodes[node].t, "id", id, sizeof(id));
            if (!matches(part, tag, classes, id)) return 0;
        }
    }
    return 1;
}
/* matches right to left: sel[0..len) ends at this node */
static int selects(const char *sel, int len, int node)
{
    int from = len, in = 0, i;
    char comb;
    for (; from; --from) {
        char ch = sel[from - 1];
        if (ch == ']' || ch == ')') ++in;
        if (ch == '[' || ch == '(') --in;
        if (!in && (ch == ' ' || ch == '>' || ch == '+' || ch == '~')) break;
    }
    if (!compound(sel + from, len - from, node)) return 0;
    if (!from) return 1;
    comb = sel[from - 1];
    i = comb == '+' || comb == '~' ? nodes[node].prev : nodes[node].parent;
    for (; i >= 0; i = comb == '~' ? nodes[i].prev : nodes[i].parent) {
        if (selects(sel, from - 1, i)) return 1;
        if (comb == '>' || comb == '+') break;  /* only the nearest */
    }
    return 0;
}
static int selects_here(const char *sel, int node)
{
    int n = 0;
    while (sel[n]) ++n;
    return selects(sel, n, node);
}
/* records an element; returns its number, or -1 when the page has too many */
static int add_node(const char *t)
{
    int parent = nchain ? chain[nchain - 1].node : -1;
    int *last = nchain ? &chain[nchain - 1].last : &root_last;
    if (nnodes == NODES) return -1;
    nodes[nnodes].t = t;
    nodes[nnodes].parent = parent;
    nodes[nnodes].prev = *last;
    nodes[nnodes].index = *last >= 0 ? nodes[*last].index + 1 : 1;
    *last = nnodes;
    return nnodes++;
}
static void enter(const char *tag, const char *classes, const char *id, int node)
{
    int i;
    if (nchain == 32) return;
    for (i = 0; i < 9 && tag[i]; ++i) chain[nchain].tag[i] = tag[i];
    chain[nchain].tag[i] = '\0';
    for (i = 0; i < 47 && classes[i]; ++i) chain[nchain].classes[i] = classes[i];
    chain[nchain].classes[i] = '\0';
    for (i = 0; i < 23 && id[i]; ++i) chain[nchain].id[i] = id[i];
    chain[nchain].id[i] = '\0';
    chain[nchain].node = node;
    chain[nchain++].last = -1;
}
/* closes the nearest open element with this name, and all inside it */
static void leave(const char *t)
{
    int i;
    for (i = nchain - 1; i >= 0; --i)
        if (is_tag(t, chain[i].tag)) { nchain = i; return; }
}
/* margins sideways and around blocks do not apply the same way to these */
static int is_inline(const char *tag)
{
    static const char *names[] = { "span", "a", "b", "strong", "i", "em", "u", "s",
        "code", "mark", "small", "del", "ins", "strike", "font", "label" };
    unsigned i, n;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        for (n = 0; names[i][n] && tag[n] == names[i][n]; ++n) ;
        if (!names[i][n] && !tag[n]) return 1;
    }
    return 0;
}
/* drops the top style and undoes its margins */
static int flows(const char *tag, int display)
{
    return display == 2 || (!display && is_inline(tag));
}
static void pop(void)
{
    struct style *st = &stack[--sdepth].st;
    int full = (int)framebuffer_get_width() - MARGIN;
    closed_display = st->display;
    if (flows(stack[sdepth].tag, st->display)) {
        x += st->pad[RIGHT_SIDE] + st->m[RIGHT_SIDE];
        return;
    }
    if (!is_part(stack[sdepth].tag) &&
        (st->set || st->sized || st->display == 3 || has_box(st))) {
        newline(0);
        if (st->box) {
            int want = fixed_height(st, st->h > st->minh ? st->h : st->minh);
            if (want >= 0 && (y < st->cy + want || (st->ovf & 2 && st->h))) {
                y = st->cy + want;
                mark_y = -1;
            }
            if (st->ovf & 2 && st->hset & 4 && st->maxh >= 0) {
                int most = fixed_height(st, st->maxh ? st->maxh : 1);
                if (y > st->cy + most) { y = st->cy + most; mark_y = -1; }
            }
            if (st->clipping) {
                clip_x0 = st->save[0]; clip_x1 = st->save[1];
                clip_y0 = st->save[2]; clip_y1 = st->save[3];
            }
            y += st->pad[BOTTOM_SIDE] + border_size(st, BOTTOM_SIDE);
            if (measuring) boxes[st->box - 1].y1 = y;
        }
        indent = indent > st->dl ? indent - st->dl : 0;
        edge += st->dr;
        if (edge > full) edge = full;
        x = LEFT;
    }
    closed = st->set;
    closed_pad = st->pset;
    below = st->m[BOTTOM_SIDE];
}
/* narrows the line for a block with margins or a width; auto margins center it */
static void place(struct style *st)
{
    int left = st->m[LEFT_SIDE], right = st->m[RIGHT_SIDE];
    int avail = edge - LEFT - left - right, w, i, v[3], extra;
    if (avail < 16) avail = 16;
    int in_left = border_size(st, LEFT_SIDE) + st->pad[LEFT_SIDE];
    int in_right = border_size(st, RIGHT_SIDE) + st->pad[RIGHT_SIDE];
    for (i = 0; i < 3; ++i) {
        v[i] = st->size[i] < 0 ? avail * -st->size[i] / 100 : st->size[i];
        if (v[i] && st->sizing != 2) v[i] += in_left + in_right;
    }
    w = v[WIDTH] ? v[WIDTH] : avail;        /* w is the border box */
    if (v[MAX_WIDTH] && w > v[MAX_WIDTH]) w = v[MAX_WIDTH];
    if (w < v[MIN_WIDTH]) w = v[MIN_WIDTH];
    if (w < in_left + in_right + 16) w = in_left + in_right + 16;
    if (w > avail) w = avail;           /* there is no horizontal scrolling */
    extra = avail - w;
    if (HAS(st->autos, LEFT_SIDE))
        left += HAS(st->autos, RIGHT_SIDE) ? extra / 2 : extra;
    st->bx0 = LEFT + left;
    st->bx1 = st->bx0 + w;
    st->dl = left + in_left;
    st->dr = right + avail - w - (left - st->m[LEFT_SIDE]) + in_right;
    newline(0);
    indent += st->dl;
    edge -= st->dr;
    x = LEFT;
}
/* adjoining vertical margins collapse: the larger one wins */
static void vmargin(int m)
{
    newline(0);
    if (y == mark_y) {
        if (m > mark_m) { y += m - mark_m; mark_m = m; }
    } else {
        y += m;
        mark_m = m;
    }
    mark_y = y;
}
/* the style of an opening tag (t points at '<'); returns its gap */
static int open_tag(const char *t)
{
    char tag[10], classes[96], id[32], inline_css[160];
    struct style st = { .color = NO_COLOR }, own = { .color = NO_COLOR };
    int n = 0, i, node;

    for (++t; n < 9 && ((low(*t) >= 'a' && low(*t) <= 'z') || (n && *t >= '0' && *t <= '9')); ++t)
        tag[n++] = low(*t);
    tag[n] = '\0';
    while (*t != '<') --t;
    if (!n || is_tag(t + 1, "br") || is_tag(t + 1, "hr") || is_tag(t + 1, "img") ||
        is_tag(t + 1, "input") || is_tag(t + 1, "meta") || is_tag(t + 1, "link")) {
        if (n) add_node(t);
        return 0;
    }
    html_attr(t, "class", classes, sizeof(classes));
    html_attr(t, "id", id, sizeof(id));
    html_attr(t, "style", inline_css, sizeof(inline_css));
    if (is_part(tag))
        while (nchain && is_part(chain[nchain - 1].tag) &&
               (tag[1] == 'r' || chain[nchain - 1].tag[1] != 'r'))
            --nchain;
    /* a new <p> or <li> ends the one before it */
    if (nchain && (tag[0] == 'p' || (tag[0] == 'l' && tag[1] == 'i')) &&
        matches(chain[nchain - 1].tag, tag, "", ""))
        --nchain;
    node = add_node(t);
    for (i = 0; i < nrules; ++i)
        if (selects_here(rules[order[i]].sel, node))
            merge(&own, &rules[order[i]].st);
    {                                   /* <center> and align="..." */
        char attr[16];
        if (is_tag(t + 1, "center")) { own.align = ALIGN_CENTER; own.display = 3; }
        else if (!is_tag(t + 1, "table") && html_attr(t, "align", attr, sizeof(attr)) &&
                 align_value(attr))
            own.align = align_value(attr);
    }
    if (is_tag(t + 1, "ol") || is_tag(t + 1, "ul") || is_tag(t + 1, "li")) {
        char type[10];                                  /* type="..." */
        if (html_attr(t, "type", type, sizeof(type))) {
            int v = !type[1] ? (type[0] == '1' ? L_DECIMAL :
                    type[0] == 'a' ? L_LOWER_ALPHA : type[0] == 'A' ? L_UPPER_ALPHA :
                    type[0] == 'i' ? L_LOWER_ROMAN : type[0] == 'I' ? L_UPPER_ROMAN :
                    L_UNSET) : list_value(type);
            if (v) own.list = v;
        }
    }
    declarations(inline_css, '\0', &own, 0);
    for (i = 0; i < nrules; ++i)
        if (selects_here(rules[order[i]].sel, node))
            merge(&own, &rules[order[i]].imp);
    declarations(inline_css, '\0', &own, 1);
    if (flows(tag, own.display)) own.align = 0;     /* only blocks align */
    if (is_tag(t + 1, "body") && own.has_bg) {
        back = mix(own.bg, framebuffer_rgb(250, 250, 252), own.bg_trans);
        own.has_bg = 0;
    }
    /* a new cell or row ends the one before it, closed or not */
    if (is_part(tag))
        while (sdepth && is_part(stack[sdepth - 1].tag) &&
               (tag[1] == 'r' || stack[sdepth - 1].tag[1] != 'r'))
            pop();
    if (is_tag(t + 1, "table")) {
        char attr[8];
        int i, n = 0;
        if (html_attr(t, "border", attr, sizeof(attr)) && attr[0] >= '1' && attr[0] <= '9')
            n = attr[0] - '0';
        for (i = 0; n && i < 4; ++i)
            if (!own.bs[i]) { set_side(&own, i, 0, n, 0); set_side(&own, i, 1, B_SOLID, 0); }
    }
    if (is_tag(t + 1, "body") || is_tag(t + 1, "html")) own.ovf = own.ovfset = 0;
    if (own.display == 1)
        return -1;                              /* not shown at all */
    enter(tag, classes, id, node);
    if (own.display == 3 || (!own.display && is_block_tag(tag))) first_line = 1;

    /* a new <p> or <li> ends the one before it */
    if (sdepth && (tag[0] == 'p' || (tag[0] == 'l' && tag[1] == 'i')) &&
        matches(stack[sdepth - 1].tag, tag, "", ""))
        pop();
    if (own.color == NO_COLOR && !own.scale && !own.set && !own.sized && !own.fmask && !own.display && !own.opacity && !own.align && !own.lh && !own.has_ti && !has_box(&own) && !own.pset && !own.sizing && !own.list && !own.vis && !own.ws && !own.spset &&
        !own.caps) {
        if (sdepth && matches(stack[sdepth - 1].tag, tag, "", ""))
            ++stack[sdepth - 1].same;            /* its end tag is not ours */
        return 0;
    }
    if (sdepth == 32) return 0;
    if (sdepth) { st = stack[sdepth - 1].st; st.set = st.display = 0; st.m[0] = st.m[1] = st.m[2] = st.m[3] = 0;
        st.autos = st.sized = 0; st.size[0] = st.size[1] = st.size[2] = 0;
        st.dl = st.dr = 0;
        st.has_bg = st.wset = st.cset = 0; st.box = 0;
        st.hset = st.oset = st.os = 0; st.h = st.minh = st.maxh = 0;
        st.ovf = st.ovfset = st.clipping = 0;
        st.pset = st.sizing = 0; st.pad[0] = st.pad[1] = st.pad[2] = st.pad[3] = 0;
        st.bs[0] = st.bs[1] = st.bs[2] = st.bs[3] = B_UNSET; }
    i = st.opacity;                     /* opacity adds up with the parent's */
    merge(&st, &own);
    if (i && own.opacity) st.opacity = (i - 1) * (own.opacity - 1) / 100 + 1;
    for (i = 0; i <= n; ++i) stack[sdepth].tag[i] = tag[i];
    stack[sdepth].st = st;
    stack[sdepth++].same = 0;
    pushed = 1;
    if (flows(tag, own.display)) {
        x += own.m[LEFT_SIDE] + own.pad[LEFT_SIDE];
        return 0;
    }
    if (is_part(tag)) return 0;
    if (own.set || own.sized || own.display == 3 || has_box(&own)) place(&stack[sdepth - 1].st);
    return own.m[TOP_SIDE];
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
    else pop();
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
    return sdepth && stack[sdepth - 1].st.scale ? stack[sdepth - 1].st.scale : scale * 16;
}
static void newline(int gap)
{
    if (x > LEFT) y += line_h;
    y += gap;
    x = LEFT;
    space = 0;
}
/* fills a rectangle given in page coordinates, clipped to the page area */
static void fill(int fx, int fy, int w, int h, uint32_t c)
{
    int top = fy - scroll, end = top + h;
    if (top < TOP) top = TOP;
    if (end > (int)framebuffer_get_height()) end = framebuffer_get_height();
    if (w > 0 && end > top) paint(fx, top, w, end - top, c);
}
/* the colour under the text: the nearest element with a background */
static uint32_t behind(int depth)
{
    int i;
    uint32_t c = back;
    for (i = 0; i < depth; ++i)
        if (stack[i].st.has_bg) c = mix(stack[i].st.bg, c, stack[i].st.bg_trans);
    return c;
}
/* one side of a border, solid, dashed or dotted */
static void edge_line(int fx, int fy, int w, int h, int size, int style, uint32_t c)
{
    int i, dash = style == B_DASHED ? 3 * size : size;
    if (size <= 0) return;                      /* also keeps the loops moving */
    if (style == B_SOLID) { fill(fx, fy, w, h, c); return; }
    if (w >= h)
        for (i = 0; i < w; i += 2 * dash) fill(fx + i, fy, i + dash > w ? w - i : dash, h, c);
    else
        for (i = 0; i < h; i += 2 * dash) fill(fx, fy + i, w, i + dash > h ? h - i : dash, c);
}
/* a filled rectangle with rounded corners of radius r */
static void round_fill(int fx, int fy, int w, int h, int r, uint32_t c)
{
    int i, in;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r < 0) r = 0;
    for (i = 0; i < r; ++i) {
        int d = r - i;
        for (in = 0; (r - in) * (r - in) + d * d > r * r && in < r; ++in) ;
        fill(fx + in, fy + i, w - 2 * in, 1, c);
        fill(fx + in, fy + h - 1 - i, w - 2 * in, 1, c);
    }
    fill(fx, fy + r, w, h - 2 * r, c);
}
/* called for a new block once its top margin is done */
/* the height of the content as CSS gives it, or -1 */
static int fixed_height(const struct style *st, int px)
{
    if (px <= 0) return -1;
    if (st->sizing == 2)                        /* border-box */
        px -= st->pad[TOP_SIDE] + st->pad[BOTTOM_SIDE] +
              border_size(st, TOP_SIDE) + border_size(st, BOTTOM_SIDE);
    return px > 0 ? px : 0;
}
static void start_clip(struct style *st)
{
    int limit = fixed_height(st, st->h > st->minh ? st->h : st->minh);
    if (!st->ovf) return;
    if (st->hset & 4 && st->maxh >= 0) {
        int most = fixed_height(st, st->maxh ? st->maxh : 1);
        if (limit < 0 || limit > most) limit = most;
    }
    st->save[0] = clip_x0; st->save[1] = clip_x1;
    st->save[2] = clip_y0; st->save[3] = clip_y1;
    st->clipping = 1;
    if (st->ovf & 1) {
        int a = st->bx0 + border_size(st, LEFT_SIDE);
        int b = st->bx1 - border_size(st, RIGHT_SIDE);
        if (a > clip_x0) clip_x0 = a;
        if (b < clip_x1) clip_x1 = b;
    }
    if (st->ovf & 2 && limit >= 0 && st->cy + limit + st->pad[BOTTOM_SIDE] < clip_y1)
        clip_y1 = st->cy + limit + st->pad[BOTTOM_SIDE];
}
static void begin_box(void)
{
    struct style *st = &stack[sdepth - 1].st;
    int b[4], i, y0, y1, w;
    uint32_t c[4];
    if (st->box || !has_box(st) || is_part(stack[sdepth - 1].tag) || flows(stack[sdepth - 1].tag, st->display) || nboxes == BOXES)
        return;
    st->box = ++nboxes;
    newline(0);
    y0 = y;
    for (i = 0; i < 4; ++i) {
        b[i] = border_size(st, i);
        c[i] = HAS(st->cset, i) && st->bc[i] != NO_COLOR ? st->bc[i] :
               st->color != NO_COLOR ? st->color : color[BODY];
    }
    y += b[TOP_SIDE] + st->pad[TOP_SIDE];
    st->cy = y;
    if (measuring) {
        boxes[st->box - 1].y0 = y0; boxes[st->box - 1].y1 = y0;
        start_clip(st);
        return;
    }
    if (hidden()) { start_clip(st); return; }
    y1 = boxes[st->box - 1].y1;
    w = st->bx1 - st->bx0;
    if (st->shadow == 1)
        round_fill(st->bx0 + st->shx, y0 + st->shy, w, y1 - y0, st->radius, st->shc);
    if (st->radius || st->shadow == 1) {
        /* one border colour and width all round: the top one */
        int t = st->bs[0] && st->bs[0] != B_NONE && st->bs[0] != B_UNSET ? b[0] : 0;
        if (t) round_fill(st->bx0, y0, w, y1 - y0, st->radius, c[0]);
        round_fill(st->bx0 + t, y0 + t, w - 2 * t, y1 - y0 - 2 * t,
                   st->radius - t, behind(sdepth));
    } else {
    if (st->has_bg) fill(st->bx0, y0, w, y1 - y0, behind(sdepth));
    edge_line(st->bx0, y0, w, b[0], b[0], st->bs[0], c[0]);
    edge_line(st->bx0, y1 - b[2], w, b[2], b[2], st->bs[2], c[2]);
    edge_line(st->bx0, y0, b[3], y1 - y0, b[3], st->bs[3], c[3]);
    edge_line(st->bx1 - b[1], y0, b[1], y1 - y0, b[1], st->bs[1], c[1]);
    }
    {                                   /* the outline takes no room */
        int o = outline_size(st);
        uint32_t oc = st->oset & 2 && st->oc != NO_COLOR ? st->oc :
                      st->color != NO_COLOR ? st->color : color[BODY];
        edge_line(st->bx0 - o, y0 - o, w + 2 * o, o, o, st->os, oc);
        edge_line(st->bx0 - o, y1, w + 2 * o, o, o, st->os, oc);
        edge_line(st->bx0 - o, y0, o, y1 - y0, o, st->os, oc);
        edge_line(st->bx1, y0, o, y1 - y0, o, st->os, oc);
    }
    start_clip(st);
}
static int current_align(void)
{
    return sdepth ? stack[sdepth - 1].st.align : 0;
}
/* the entry of the line at this y, or -1 */
static int find_line(void)
{
    int i;
    for (i = nlines - 1; i >= 0; --i)
        if (lines[i].y == y && lines[i].left == LEFT) return i;
    return -1;
}
/* notes that the line now ends at `end`; returns how far right to draw there */
static int aligned(int end, int gap)
{
    if (y >= clip_y1) return 0;
    int i = find_line(), a = current_align();
    if (i < 0) {
        if (!measuring || a < ALIGN_CENTER || nlines == LINES) return 0;
        i = nlines++;
        lines[i].y = y; lines[i].left = LEFT;
        lines[i].gaps = lines[i].seen = 0;
        lines[i].align = a; lines[i].wrapped = 0;
    }
    if (measuring) {
        lines[i].free = edge > end ? edge - end : 0;
        if (gap) ++lines[i].gaps;
        return 0;
    }
    if (gap) ++lines[i].seen;
    if (lines[i].align == ALIGN_CENTER) return lines[i].free / 2;
    if (lines[i].align == ALIGN_RIGHT) return lines[i].free;
    /* justify: not the last line of a paragraph */
    return lines[i].wrapped && lines[i].gaps ?
           lines[i].free * lines[i].seen / lines[i].gaps : 0;
}
static int advance(char ch, int px)
{
    return (ui_regular_width[ch - 32] * px + 8) / 16;
}
/* one glyph of the UI font at px pixels; returns its width */
static int glyph(int gx0, int gy0, char ch, int px, uint32_t c)
{
    int g = ch - 32, gw = ui_regular_width[g], gh = (int)UI_FONT_HEIGHT;
    int w = advance(ch, px), h = gh * px / 16, dx, dy;
    const uint8_t *a = &ui_regular_alpha[ui_regular_offset[g]];
    for (dy = 0; dy < h; ++dy)
        for (dx = 0; dx < w; ++dx) {
            /* source position in 1/256 pixels, then bilinear sampling */
            int sx = (dx * 2 + 1) * 2048 / px - 128, sy = (dy * 2 + 1) * 2048 / px - 128;
            int x0, y0, x1, y1, fx, fy, v;
            if (px % 16 == 0) { sx = dx * 16 / px * 256; sy = dy * 16 / px * 256; }
            if (sx < 0) sx = 0;
            if (sy < 0) sy = 0;
            x0 = sx >> 8; y0 = sy >> 8; fx = sx & 255; fy = sy & 255;
            if (x0 >= gw) x0 = gw - 1;
            if (y0 >= gh) y0 = gh - 1;
            x1 = x0 + 1 < gw ? x0 + 1 : x0;
            y1 = y0 + 1 < gh ? y0 + 1 : y0;
            v = ((a[y0 * gw + x0] * (256 - fx) + a[y0 * gw + x1] * fx) * (256 - fy) +
                 (a[y1 * gw + x0] * (256 - fx) + a[y1 * gw + x1] * fx) * fy) >> 16;
            if (v > 110)
                paint(gx0 + dx + (slant ? (h - 1 - dy) / 4 : 0), gy0 + dy, 1, 1, c);
        }
    return w;
}
static void label(int lx, const char *s, uint32_t c)
{
    int right = (int)framebuffer_get_width() - 16;
    for (; *s >= 32 && *s < 127 && lx + ui_regular_width[*s - 32] <= right; ++s)
        lx += glyph(lx, 14, *s, 16, c);
}
static void word(const char *w, int len, int scale, uint32_t c)
{
    int i, width = 0, py;
    int right = edge;
    int flags = sdepth ? stack[sdepth - 1].st.flags : 0;   /* from CSS */
    int fmask = sdepth ? stack[sdepth - 1].st.fmask : 0;   /* overrides the tags */
    if (first_line) {                   /* text-indent */
        first_line = 0;
        if (x == LEFT && sdepth && stack[sdepth - 1].st.ti) {
            x += stack[sdepth - 1].st.ti;
            space = 0;
        }
    }
    int b = fmask & F_BOLD ? flags & F_BOLD : bold;
    int u = fmask & F_UNDER ? flags & F_UNDER : under;
    int k = fmask & F_STRIKE ? flags & F_STRIKE : strike;
    int it = fmask & F_ITALIC ? flags & F_ITALIC : italic;
    int caps = sdepth ? stack[sdepth - 1].st.caps : 0;
    char changed[96];
    if ((caps == 1 || caps == 2 || caps == 4) && len <= 96) {
        for (i = 0; i < len; ++i)
            changed[i] = caps == 2 ? low(w[i]) :
                         (caps == 1 || !i) && w[i] >= 'a' && w[i] <= 'z' ?
                         w[i] - 32 : w[i];
        w = changed;
    }
    int ls = sdepth ? stack[sdepth - 1].st.ls : 0;
    for (i = 0; i < len; ++i) width += advance(w[i], scale) + ls;
    int gap = space && x > LEFT ? advance(' ', scale) + ls +
                                  (sdepth ? stack[sdepth - 1].st.wsp : 0) : 0;
    int ws = sdepth ? stack[sdepth - 1].st.ws : 0;
    int h = (int)UI_FONT_HEIGHT * scale / 16;
    int thick = scale >= 32 ? scale / 16 : 1;

    if (x + gap + width > right && x > LEFT && ws != WS_NOWRAP && ws != WS_PRE) {
        int l = find_line();
        if (l >= 0 && measuring) lines[l].wrapped = 1;
        x = LEFT; y += line_h; gap = 0;
    }
    int shift = aligned(x + gap + width, gap);
    x += shift;
    py = hidden() ? -(1 << 20) : y - scroll;
    if ((pre || code) && py >= TOP && py + h < (int)framebuffer_get_height() &&
        x + gap + width <= right)
        paint(x, py, gap + width, h,
                              framebuffer_rgb(228, 228, 234));
    if (mark && py >= TOP && py + h < (int)framebuffer_get_height() &&
        x + gap + width <= right)
        paint(x, py, gap + width, h,
                              framebuffer_rgb(255, 230, 90));
    if (sdepth) {                       /* fade towards what is behind */
        const struct style *t = &stack[sdepth - 1].st;
        uint32_t under_text = behind(sdepth);
        int i2;
        for (i2 = sdepth - 1; i2 >= 0 && flows(stack[i2].tag, stack[i2].st.display); --i2)
            if (stack[i2].st.has_bg) {
                if (py >= TOP && py + h < (int)framebuffer_get_height() && x + gap + width <= right)
                    paint(x, py, gap + width, h, under_text);
                break;
            }
        uint32_t behind_c = mark ? framebuffer_rgb(255, 230, 90) :
                          pre || code ? framebuffer_rgb(228, 228, 234) : under_text;
        if (c == t->color) c = mix(c, behind_c, t->trans);
        if (t->opacity) c = mix(c, behind_c, 255 - (t->opacity - 1) * 255 / 100);
    }
    /* underline and strike also cover the space before the word */
    if (py >= TOP && py + h < (int)framebuffer_get_height() &&
        x + gap + width <= right) {
        if (u) paint(x, py + h - 2 * thick, gap + width, thick, c);
        if (k) paint(x, py + h / 2, gap + width, thick, c);
    }
    x += gap;
    for (i = 0; i < len; ++i) {
        int gw = advance(w[i], scale);
        if (x + gw <= right && py >= TOP &&
            py + h < (int)framebuffer_get_height())
        {
            slant = it;
            glyph(x, py, w[i], scale, c);
            if (b) glyph(x + 1, py, w[i], scale, c);
            slant = 0;
        }
        x += gw + ls;
    }
    x -= shift;
    space = 0;
}
/* prints the [n] mark of the next element; returns n, or -1 when full */
/* disc, circle and square are drawn, the font has no such characters */
static void bullet(int type, int px, uint32_t c)
{
    int d = px * 7 / 16, t = px >= 32 ? 2 : 1, top, fx;
    if (d < 5) d = 5;
    if (first_line) {                                   /* text-indent */
        first_line = 0;
        if (sdepth) x += stack[sdepth - 1].st.ti;
    }
    fx = x + aligned(x + d, 0);
    top = y + px * 6 / 16;
    if (hidden()) top = -(1 << 20);
    if (type == L_SQUARE) fill(fx, top, d, d, c);
    else if (type == L_DISC) {
        fill(fx + 1, top, d - 2, d, c);
        fill(fx, top + 1, d, d - 2, c);
    } else {
        fill(fx + 1, top, d - 2, t, c);
        fill(fx + 1, top + d - t, d - 2, t, c);
        fill(fx, top + 1, t, d - 2, c);
        fill(fx + d - t, top + 1, t, d - 2, c);
    }
    x += d + 2;
}
/* "7.", "07.", "g.", "VII." */
static void numbered(int type, int n, int px, uint32_t c)
{
    static const int value[13] = { 1000,900,500,400,100,90,50,40,10,9,5,4,1 };
    static const char *roman[13] = { "m","cm","d","cd","c","xc","l","xl","x","ix","v","iv","i" };
    char out[24], rev[12];
    int len = 0, r = 0, i, k;
    if ((type == L_LOWER_ROMAN || type == L_UPPER_ROMAN) && n > 0 && n < 4000) {
        for (i = 0; i < 13; ++i)
            for (; n >= value[i]; n -= value[i])
                for (k = 0; roman[i][k]; ++k) out[len++] = roman[i][k];
    } else if ((type == L_LOWER_ALPHA || type == L_UPPER_ALPHA) && n > 0) {
        for (; n > 0 && r < 11; n = (n - 1) / 26) rev[r++] = 'a' + (n - 1) % 26;
        while (r) out[len++] = rev[--r];
    } else {
        int zero = type == L_ZERO && n < 10;
        do rev[r++] = '0' + n % 10; while ((n /= 10) && r < 11);
        if (zero) rev[r++] = '0';
        while (r) out[len++] = rev[--r];
    }
    if (type == L_UPPER_ALPHA || type == L_UPPER_ROMAN)
        for (i = 0; i < len; ++i) out[i] -= 32;
    out[len++] = '.';
    word(out, len, px, c);
}
/* a number from an attribute such as start="5", or -1 */
static int attr_number(const char *t, const char *name)
{
    char v[8];
    int i, n = 0;
    if (!html_attr(t, name, v, sizeof(v)) || v[0] < '0' || v[0] > '9') return -1;
    for (i = 0; v[i] >= '0' && v[i] <= '9'; ++i) n = n * 10 + v[i] - '0';
    return n;
}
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
    if (hidden()) return;

    if (end > (int)framebuffer_get_height()) end = framebuffer_get_height();
    if (end - top < 4) return;
    paint(bx, top, w, end - top, edge);
    paint(bx + 2, top + 2, w - 4, end - top - 4,
                          framebuffer_rgb(255, 255, 255));
}
static int visible(int py)
{
    if (hidden()) return 0;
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
            number(t, color[A], 16);
        word("[", 1, 16, text);
        word(value, len, 16, text);
        word("]", 1, 16, text);
        space = 1;
        return;
    }
    if (type_is(t, "password"))
        for (i = 0; i < len; ++i) value[i] = '*';
    n = number(t, color[A], 16);
    x += ui_regular_width[0];
    if (x + FIELD_W > right) { x = LEFT; y += line_h; }
    py = y - scroll;
    int shift = aligned(x + FIELD_W, 0);
    x += shift;
    box(x, py - 2, FIELD_W, UI_FONT_HEIGHT + 4, n >= 0 && n == editing);
    if (visible(py)) {
        /* show the end of a long value */
        for (first = len, width = 0; first > 0 &&
             width + ui_regular_width[value[first - 1] - 32] < FIELD_W - 24; --first)
            width += ui_regular_width[value[first - 1] - 32];
        for (i = first, width = x + 6; i < len; ++i)
            width += glyph(width, py, value[i], 16, ink);
        if (n >= 0 && n == editing)
            glyph(width, py, '_', 16, color[A]);
    }
    x += FIELD_W - shift;
    space = 1;
}
/* <textarea>: a box showing the last lines of its text */
static void textarea(const char *t)
{
    static char value[VALUE_MAX];
    char rows_attr[8];
    int width = edge - LEFT, rows = 3;
    int pass, i, n, line = 0, lines = 1, w, py;

    if (html_attr(t, "rows", rows_attr, sizeof(rows_attr)) && rows_attr[0] >= '1' &&
        rows_attr[0] <= '9')
        rows = rows_attr[0] == '1' && rows_attr[1] == '0' ? 10 : rows_attr[0] - '0';
    if (width > 480) width = 480;
    js_field(t, value, sizeof(value));
    newline(4);
    n = number(t, color[A], 16);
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
                           16, framebuffer_rgb(20, 20, 25));
            else
                w += ui_regular_width[c - 32];
        }
        lines = line + 1;
    }
    line = lines > rows ? rows - 1 : lines - 1;
    if (n >= 0 && n == editing && visible(py + line * 18))
        glyph(w, py + line * 18, '_', 16, color[A]);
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
    uint32_t maxw = edge - LEFT;
    uint32_t dw = im->w < maxw ? im->w : maxw;
    uint32_t dh = im->h * dw / im->w, dx, dy;
    int sh = (int)framebuffer_get_height();
    uint32_t under = behind(sdepth);

    newline(4);
    int a = current_align();
    uint32_t left = LEFT + (a == ALIGN_CENTER ? (maxw - dw) / 2 :
                            a == ALIGN_RIGHT ? maxw - dw : 0);
    for (dy = 0; dy < dh; ++dy) {
        int py = y - scroll + (int)dy;
        if (py < TOP || py >= sh || hidden() ||
            py + scroll < clip_y0 || py + scroll >= clip_y1) continue;
        for (dx = 0; dx < dw; ++dx) {
            const uint8_t *s = im->rgba +
                ((dy * im->h / dh) * im->w + dx * im->w / dw) * 4;
            uint32_t a = s[3];
            /* back is a packed colour: assumes 8 bits per channel, XRGB */
            uint32_t r = (s[0] * a + ((under >> 16) & 255) * (255 - a)) / 255;
            uint32_t g = (s[1] * a + ((under >> 8) & 255) * (255 - a)) / 255;
            uint32_t b = (s[2] * a + (under & 255) * (255 - a)) / 255;
            if ((int)(left + dx) >= clip_x0 && (int)(left + dx) < clip_x1)
                framebuffer_put_pixel(left + dx, py, framebuffer_rgb(r, g, b));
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
    end = y + (x > LEFT ? line_h : 0) + cell_below;
    if (end > row_bottom) row_bottom = end;
    if (cell == 2 && bold) bold--;
    cell = 0;
}
static void end_row(void)
{
    end_cell();
    if (!col) return;
    col = 0;
    indent = base;
    edge = table_edge;
    if (measuring && row_id >= 0) row_end[row_id] = row_bottom;
    y = row_bottom + (row_line ? -row_line : 4);     /* shared borders overlap */
    x = LEFT; space = 0;
    if (!row_line)
        fill(LEFT, y - 3, edge - LEFT, 1, framebuffer_rgb(190, 190, 200));
}
static void begin_cell(int head)
{
    static const struct style plain = { .color = NO_COLOR };
    const struct style *st = &plain;
    int width = (table_edge - MARGIN - base - table_border) / cols;
    int b[4], pad[4], i, x0, bordered, filled = 0;
    end_cell();
    if (!col) {
        row_top = row_bottom = y;
        row_line = 0;
        row_id = nrows < ROWS ? nrows++ : -1;
        if (measuring && row_id >= 0) row_end[row_id] = y;
    }
    if (col >= cols) return;
    if (sdepth && is_part(stack[sdepth - 1].tag) && stack[sdepth - 1].tag[1] != 'r')
        st = &stack[sdepth - 1].st;
    for (i = 0; i < 4; ++i)
        b[i] = st->bs[i] ? border_size(st, i) : table_border;
    bordered = b[0] || b[1] || b[2] || b[3];
    for (i = 0; i < 4; ++i)
        pad[i] = HAS(st->pset, i) ? st->pad[i] :
                 table_pad >= 0 ? table_pad :
                 bordered ? (i & 1 ? 4 : 2) : (i == RIGHT_SIDE ? 12 : 0);
    x0 = MARGIN + base + col * width;
    if (col == cols - 1)                /* the last column takes the remainder */
        width = table_edge - x0 - table_border;
    for (i = sdepth - 1; i >= 0 && is_part(stack[i].tag); --i)
        filled |= stack[i].st.has_bg;
    if (!measuring && row_id >= 0 && !hidden()) {            /* the height is known by now */
        int h = row_end[row_id] - row_top;
        int w = width + b[RIGHT_SIDE];
        if (filled) fill(x0, row_top, width, h, behind(sdepth));
        for (i = 0; i < 4; ++i) {
            uint32_t c = HAS(st->cset, i) && st->bc[i] != NO_COLOR ? st->bc[i] :
                         framebuffer_rgb(110, 110, 120);
            int style = st->bs[i] ? st->bs[i] : B_SOLID;
            if (i == TOP_SIDE) edge_line(x0, row_top, w, b[i], b[i], style, c);
            if (i == BOTTOM_SIDE) edge_line(x0, row_top + h - b[i], w, b[i], b[i], style, c);
            if (i == LEFT_SIDE) edge_line(x0, row_top, b[i], h, b[i], style, c);
            if (i == RIGHT_SIDE) edge_line(x0 + width, row_top, b[i], h, b[i], style, c);
        }
    }
    if (b[BOTTOM_SIDE] > row_line) row_line = b[BOTTOM_SIDE];
    indent = x0 - MARGIN + b[LEFT_SIDE] + pad[LEFT_SIDE];
    edge = x0 + width - pad[RIGHT_SIDE];
    cell_below = pad[BOTTOM_SIDE] + b[BOTTOM_SIDE];
    ++col;
    y = row_top + b[TOP_SIDE] + pad[TOP_SIDE]; x = LEFT; space = 0;
    cell = head ? 2 : 1;
    if (head) bold++;
}
/* is this side of the element just opened set by CSS? */
static int css_set(int side)
{
    return sdepth && HAS(stack[sdepth - 1].st.set, side);
}
static void render(const char *s)
{
    int st = BODY, in_a = 0, scale = 1, len = 0;
    char w[96];
    const char *p;

    bold = under = strike = mark = indent = italic = slant = 0;
    pre = code = depth = 0;
    cols = col = cell = 0;
    edge = (int)framebuffer_get_width() - MARGIN;
    x = MARGIN; y = TOP + 12; line_h = 24; nlinks = 0; space = 0; sdepth = 0; nchain = 0;
    nnodes = 0; root_last = -1;
    below = closed = dd = first_line = nboxes = nrows = 0;
    clip_x0 = clip_y0 = 0; clip_x1 = clip_y1 = NO_CLIP;
    table_border = 0; table_pad = -1;
    mark_y = -1;
    for (p = s; *p; ++p) {
        unsigned char c = *p;
        if (c == '<' || c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            if (len) word(w, len, size(scale), ink(st, in_a));
            len = 0;
            if (c != '<') {
                int ws = sdepth ? stack[sdepth - 1].st.ws : 0;
                if (!ws) ws = pre ? WS_PRE : WS_NORMAL;
                if (c == '\n' && (ws == WS_PRE || ws == WS_PRE_WRAP || ws == WS_PRE_LINE)) {
                    x = LEFT; y += line_h; space = 0;
                } else if (c == ' ' && (ws == WS_PRE || ws == WS_PRE_WRAP))
                    word(" ", 1, size(scale), ink(st, 0));
                else if (ws != WS_PRE && ws != WS_PRE_WRAP)
                    space = 1;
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
        closed = closed_display = closed_pad = below = pushed = 0;
        if (closing && cols && (is_tag(p + 1, "tr") || is_tag(p + 1, "table"))) {
            end_row();                  /* before the styles of the row go */
            while (sdepth && is_part(stack[sdepth - 1].tag) &&
                   !is_tag(p + 1, stack[sdepth - 1].tag))
                pop();
        }
        if (closing) {                  /* </li> and </p> are often left out */
            int list = is_tag(p + 1, "ul") || is_tag(p + 1, "ol");
            if (list || is_tag(p + 1, "div") || is_tag(p + 1, "body") ||
                is_tag(p + 1, "section") || is_tag(p + 1, "article"))
                while (sdepth && (is_tag("p>", stack[sdepth - 1].tag) ||
                                  (list && is_tag("li>", stack[sdepth - 1].tag))))
                    pop();
        }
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
        } else if (is_tag(p, "h1")) { newline(css_set(TOP_SIDE) ? 0 : 16); st = H1; scale = 2; line_h = 42; }
        else if (is_tag(p, "h2") || is_tag(p, "h3")) { newline(css_set(TOP_SIDE) ? 0 : 12); st = H2; line_h = 28; }
        else if (is_tag(p, "/h1") || is_tag(p, "/h2") || is_tag(p, "/h3")) {
            newline(HAS(closed, BOTTOM_SIDE) ? 0 : 8); st = BODY; scale = 1; line_h = 24;
        } else if (is_tag(p, "p")) { newline(css_set(TOP_SIDE) ? 0 : 10); st = P; }
        else if (is_tag(p, "/p")) { newline(HAS(closed, BOTTOM_SIDE) ? 0 : 6); st = BODY; }
        else if (is_tag(p, "br")) { if (x == LEFT) y += line_h; else newline(0); }
        else if (is_tag(p, "div") || is_tag(p, "/div")) {
            int display = closing ? closed_display :
                          sdepth > was ? stack[sdepth - 1].st.display : 0;
            if (display != 2) newline(0);
        }
        else if (is_tag(p, "ul") || is_tag(p, "ol")) {
            newline(2);
            if (depth < LISTS) {
                int start = attr_number(p - 1, "start");
                ordered[depth] = is_tag(p, "ol");
                count[depth++] = start >= 0 ? start : 1;
                if (!(sdepth > was && HAS(stack[sdepth - 1].st.pset, LEFT_SIDE)))
                    indent += INDENT;
                x = LEFT;
            }
        } else if (is_tag(p, "/ul") || is_tag(p, "/ol")) {
            newline(2);
            if (depth) {
                --depth;
                if (!HAS(closed_pad, LEFT_SIDE) && indent >= INDENT) indent -= INDENT;
                x = LEFT;
            }
        } else if (is_tag(p, "li")) {
            int type = sdepth ? stack[sdepth - 1].st.list : L_UNSET;
            int value = attr_number(p - 1, "value");
            if (depth && value >= 0) count[depth - 1] = value;
            if (!type)
                type = depth && ordered[depth - 1] ? L_DECIMAL :
                       depth > 2 ? L_SQUARE : depth == 2 ? L_CIRCLE : L_DISC;
            newline(2);
            if (gap) { vmargin(gap); gap = 0; }
            if (pushed) begin_box();
            if (type >= L_DECIMAL && type < L_NONE)
                numbered(type, depth ? count[depth - 1] : 1, size(scale), ink(st, 0));
            else if (type != L_NONE)
                bullet(type, size(scale), ink(st, 0));
            if (depth) ++count[depth - 1];
            space = type != L_NONE;
        }
        else if (is_tag(p, "input")) input(p - 1, ink(st, 0));
        else if (is_tag(p, "textarea")) {
            textarea(p - 1);
            while (*p && !starts(p, "</textarea")) ++p;
        } else if (*p != '/' && (js_clickable(p - 1) ||
                                 (is_tag(p, "button") && submits(p - 1)))) {
            number(p - 1, color[A], size(scale));
            if (is_tag(p, "a")) in_a = 1;
        } else if (is_tag(p, "a")) {
            static char href[256];
            read_href(p, href);
            if (href[0] && number(p - 1, color[A], size(scale)) >= 0) {
                space = 0;
                in_a = 1;
            }
        } else if (is_tag(p, "/a")) in_a = 0;
        else if (is_tag(p, "table")) {
            end_row(); newline(8);
            cols = columns(p); base = indent; table_edge = edge;
            {
                char attr[8];
                const char *t = p - 1;
                table_border = 0;
                table_pad = -1;
                if (html_attr(t, "border", attr, sizeof(attr)) &&
                    attr[0] >= '1' && attr[0] <= '9')
                    table_border = attr[0] - '0';
                if (html_attr(t, "cellpadding", attr, sizeof(attr)) &&
                    attr[0] >= '0' && attr[0] <= '9')
                    table_pad = pixels(attr) > 32 ? 32 : pixels(attr);
            }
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
        else if (is_tag(p, "i") || is_tag(p, "em")) italic++;
        else if (is_tag(p, "/i") || is_tag(p, "/em")) { if (italic) italic--; }
        else if (is_tag(p, "u")) under = 1;
        else if (is_tag(p, "/u")) under = 0;
        else if (is_tag(p, "s") || is_tag(p, "del") || is_tag(p, "strike")) strike = 1;
        else if (is_tag(p, "/s") || is_tag(p, "/del") || is_tag(p, "/strike")) strike = 0;
        else if (is_tag(p, "ins")) under = 1;
        else if (is_tag(p, "/ins")) under = 0;
        else if (is_tag(p, "dl") || is_tag(p, "/dl") || is_tag(p, "dt") ||
                 is_tag(p, "dd") || is_tag(p, "/dd")) {
            /* </dd> is often left out: the next dt, dd or </dl> ends it */
            newline(is_tag(p, "dl") || is_tag(p, "/dl") ? 8 : 2);
            if (dd) { indent = indent > INDENT ? indent - INDENT : 0; dd = 0; }
            if (is_tag(p, "dd")) { indent += INDENT; dd = 1; }
            x = LEFT;
        } else if (is_tag(p, "figure")) {
            newline(css_set(TOP_SIDE) ? 0 : 6);
            if (!css_set(LEFT_SIDE)) indent += INDENT;
            x = LEFT;
        }
        else if (is_tag(p, "/figure")) {
            newline(HAS(closed, BOTTOM_SIDE) ? 0 : 6);
            if (!HAS(closed, LEFT_SIDE) && indent >= INDENT) indent -= INDENT;
            x = LEFT;
        } else if (is_tag(p, "figcaption") || is_tag(p, "/figcaption") ||
                   is_tag(p, "aside") || is_tag(p, "/aside")) newline(4);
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
                paint(LEFT, hy,
                    edge - LEFT, 2, color[BODY]);
            y += 10;
        } else if (is_tag(p, "blockquote")) {
            newline(css_set(TOP_SIDE) ? 0 : 6);
            if (!css_set(LEFT_SIDE)) indent += INDENT;
            x = LEFT;
        } else if (is_tag(p, "/blockquote")) {
            newline(HAS(closed, BOTTOM_SIDE) ? 0 : 6);
            if (!HAS(closed, LEFT_SIDE) && indent >= INDENT) indent -= INDENT;
            x = LEFT;
        } else if (is_tag(p, "header") || is_tag(p, "/header") ||
                   is_tag(p, "footer") || is_tag(p, "/footer") ||
                   is_tag(p, "nav") || is_tag(p, "/nav") ||
                   is_tag(p, "section") || is_tag(p, "/section") ||
                   is_tag(p, "article") || is_tag(p, "/article") ||
                   is_tag(p, "main") || is_tag(p, "/main"))
            newline(4);
        if (below) vmargin(below);
        if (gap) vmargin(gap);
        if (pushed) begin_box();
        int lh = sdepth ? stack[sdepth - 1].st.lh : 0;
        if (lh && lh != LH_NORMAL) {
            line_h = lh > 0 ? lh : size(scale) * -lh / 100;
            line_h = line_h < 8 ? 8 : line_h > 200 ? 200 : line_h;
        } else if (size(scale) > 18 || (sdepth && stack[sdepth - 1].st.scale))
            line_h = size(scale) > 18 ? size(scale) * 21 / 16 : size(scale) * 3 / 2;
        else if (closing && sdepth < was && line_h != 24 && st != H2) {
            if (line_h >= 32) newline(0);
            line_h = 24;
        }
        p = html_tag_end(p);
        if (!*p) break;
    }
    if (len) word(w, len, size(scale), ink(st, in_a));
    while (sdepth) pop();
}
static void layout(const char *html)
{
    const char *p;
    nlines = 0;
    for (p = html; *p; ++p)             /* measure only if something aligns */
        if (starts(p, "text-align") || starts(p, "<center") || starts(p, "align=") ||
            starts(p, "background") || starts(p, "border") ||
            starts(p, "outline")) {
            int keep = scroll;
            measuring = 1;
            scroll = 1 << 24;           /* everything is off the screen */
            render(html);
            scroll = keep;
            measuring = 0;
            /* the measuring pass may have found the colour of <body> */
            paint(0, 0, framebuffer_get_width(),
                                  framebuffer_get_height(), back);
            break;
        }
    render(html);
}
static void draw(const char *html, const char *url)
{
    uint32_t w = framebuffer_get_width();
    char go[] = "open number: _   Enter: ok";
    paint(0, 0, w, framebuffer_get_height(), back);
    layout(html);
    paint(0, 0, w, TOP, framebuffer_rgb(45, 30, 80));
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
/* hands a link or form address to the shell, which resolves it */
static int go_to(const char *href, char *link)
{
    int i = 0;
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
        int typed = key != 0x1B ? js_key(id, key) : 0;  /* Esc always works */
        if (!(t = js_find(id)))
            break;
        if (typed) {
            draw(html, url);
            if (typed == 2)
                continue;
        }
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
    return href[0] && href[0] != '#' ? go_to(href, link) : 0;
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
        if (key != 'q' && key != 0x1B) {        /* quitting always works */
            int typed = js_key("", key);
            if (typed) draw(html, url);
            if (typed == 2) continue;
        }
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

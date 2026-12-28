/* Tiny CSS: tag, .class and #id selectors plus style="". Properties: color,
 * background(-color) of body, font-weight, text-align, display:none.
 * Included once by browser.c (no Makefile change needed). */
#define RULES 160
#define DEPTH 64
#define COLORS 64

typedef struct {
    int color, bg;                 /* -1: not set */
    signed char bold, align, hide; /* -1: not set; align 0 left 1 mid 2 right */
    int border;                    /* colour; -1: not set, -2: none */
    int width, maxw;               /* px, or -1000 - percent; -1: not set */
    signed char autom;             /* margin auto at the sides */
    short box[6];                  /* px, see MT..PL; -1: not set */
} decl_t;
enum { MT, MB, ML, PT, PB, PL };
typedef struct { char sel[48]; decl_t d, imp; } rule_t;   /* imp: !important */
typedef struct {
    char tag[12], cls[48], id[24];
    unsigned char color, back, fl, hide, block;
    short box[6], ind;             /* own spacing; ind: left edge, inherited */
    short wide, width, maxw;       /* room for the content; own limits */
    unsigned char autom;
    short frame;                   /* its rectangle in frm[] + 1 */
    unsigned char line, own;       /* own border and background colours */
} elem_t;

static rule_t rule[RULES];
static elem_t stk[DEPTH];
static unsigned pal[COLORS];
static int nrule, depth, npal, page_bg;
#define FRAMES 64
/* a block with a background or border: text from a to b (-1: still open) */
static struct { int a, b; short left, wide; unsigned char bg, line; } frm[FRAMES];
static int nfrm;
static const decl_t none = { -1, -1, -1, -1, -1, -1, -1, -1, -1,
                             { -1, -1, -1, -1, -1, -1 } };
static int end_below;              /* bottom space of the block just closed */

static char low(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int space(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }
static int word(const char *p, const char *w)    /* length if p starts with w */
{
    int i;
    for (i = 0; w[i]; ++i) if (low(p[i]) != w[i]) return 0;
    return i;
}

/* skips any comments starting at p */
static const char *uncomment(const char *p)
{
    while (p[0] == '/' && p[1] == '*') {
        for (p += 2; *p && !(p[0] == '*' && p[1] == '/'); ++p) ;
        if (*p) p += 2;
    }
    return p;
}

static int css_color(const char *p)
{
    static const struct { const char *n; int c; } names[] = {
        {"black",0},{"white",0xffffff},{"red",0xff0000},{"green",0x008000},
        {"blue",0x0000ff},{"gray",0x808080},{"grey",0x808080},{"silver",0xc0c0c0},
        {"yellow",0xffff00},{"orange",0xffa500},{"purple",0x800080},
        {"navy",0x000080},{"teal",0x008080},{"maroon",0x800000} };
    unsigned i;
    int v = 0, n = 0, d;
    if (*p == '#') {
        for (++p; n < 7; ++p, ++n) {
            char c = low(*p);
            d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) break;
            v = v * 16 + d;
        }
        if (n == 6) return v;
        if (n == 3) return ((v & 0xf00) * 0x1100) | ((v & 0xf0) * 0x110) | ((v & 0xf) * 0x11);
        return -1;
    }
    if (word(p, "rgb(")) {
        for (p += 4, i = 0; i < 3; ++i) {
            while (space(*p) || *p == ',') ++p;
            for (d = 0; *p >= '0' && *p <= '9' && d < 1000; ++p) d = d * 10 + *p - '0';
            v = v * 256 + (d > 255 ? 255 : d);
        }
        return v;
    }
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (word(p, names[i].n)) return names[i].c;
    return -1;
}

/* one length in px, moving *p past it; auto, % and negative values give 0 */
static int length(const char **p)
{
    const char *s = *p;
    int v = 0, frac = 0, neg = *s == '-';
    if (neg) ++s;
    for (; *s >= '0' && *s <= '9'; ++s)
        if (v < 1000) v = v * 10 + *s - '0';
    if (*s == '.') {
        if (s[1] >= '0' && s[1] <= '9') frac = s[1] - '0';
        for (++s; *s >= '0' && *s <= '9'; ++s) ;
    }
    if (word(s, "em") || word(s, "rem")) v = v * 16 + frac * 16 / 10;
    else if (*s == '%') v = 0;
    while (*s && !space(*s) && *s != ';' && *s != '!' && *s != '}' &&
           *s != '"' && *s != '\'') ++s;
    while (space(*s)) ++s;
    *p = s;
    return neg ? 0 : v > 400 ? 400 : v;
}

/* colour in "1px solid #ccc", or -2 for none / 0 */
static int border_color(const char *p)
{
    int c;
    while (*p && *p != ';' && *p != '}' && *p != '!' && *p != '"' && *p != '\'') {
        if (word(p, "none") || (*p == '0' && (!p[1] || space(p[1]) || p[1] == ';')))
            return -2;
        if ((c = css_color(p)) >= 0) return c;
        while (*p && !space(*p) && *p != ';' && *p != '}') ++p;
        while (space(*p)) ++p;
    }
    return 0x808080;
}

/* "600px", "80%", "40em"; -1 when not understood (auto, calc...) */
static int size(const char *p)
{
    int v = 0;
    if (*p < '0' || *p > '9') return -1;
    for (; *p >= '0' && *p <= '9'; ++p)
        if (v < 10000) v = v * 10 + *p - '0';
    if (*p == '.') for (++p; *p >= '0' && *p <= '9'; ++p) ;
    if (*p == '%') return -1000 - (v > 100 ? 100 : v);
    if (word(p, "em") || word(p, "rem")) v *= 16;
    return v;
}

/* "margin..." or "padding..."; top is MT or PT */
static void spacing(const char *p, const char *v, decl_t *d, int top)
{
    int n = top == MT ? 6 : 7, side[4], k = 0;
    int a[4] = { 0, 0, 0, 0 };
    if (word(p + n, "-top")) d->box[top] = (short)length(&v);
    else if (word(p + n, "-bottom")) d->box[top + 1] = (short)length(&v);
    else if (word(p + n, "-left")) {
        if (top == MT) d->autom = word(v, "auto") != 0;
        d->box[top + 2] = (short)length(&v);
    }
    else if (p[n] == ':' || space(p[n])) {      /* top right bottom left */
        while (k < 4 && ((*v >= '0' && *v <= '9') || *v == '.' || *v == '-' ||
                         word(v, "auto"))) {
            a[k] = word(v, "auto") != 0;
            side[k++] = length(&v);
        }
        if (!k) return;
        d->box[top] = (short)side[0];
        d->box[top + 1] = (short)side[k > 2 ? 2 : 0];
        d->box[top + 2] = (short)side[k > 3 ? 3 : k > 1 ? 1 : 0];
        if (top == MT) d->autom = (signed char)a[k > 3 ? 3 : k > 1 ? 1 : 0];
    }
}

/* "prop: value; ..." up to the character end */
static void css_decls(const char *p, char end, decl_t *normal, decl_t *imp)
{
    while (*p && *p != end && *p != '}') {
        const char *v, *q;
        decl_t *d = normal;
        int n;
        while (space(*p) || *p == ';' || uncomment(p) != p)
            p = uncomment(p) != p ? uncomment(p) : p + 1;
        if (!*p || *p == end || *p == '}') break;
        v = p;
        while (*v && *v != ':' && *v != ';' && *v != end && *v != '}') ++v;
        if (*v != ':') { p = v; if (*p == ';') continue; break; }
        ++v;
        while (space(*v)) ++v;
        for (q = v; *q && *q != ';' && *q != end && *q != '}'; ++q)
            if (*q == '!') { d = imp; break; }
        if (word(p, "margin")) spacing(p, v, d, MT);
        else if (word(p, "padding")) spacing(p, v, d, PT);
        else if (word(p, "width:")) { if ((n = size(v)) != -1) d->width = n; }
        else if (word(p, "max-width:")) { if ((n = size(v)) != -1) d->maxw = n; }
        else if (word(p, "border:")) d->border = border_color(v);
        else if (word(p, "color")) { if ((n = css_color(v)) >= 0) d->color = n; }
        else if (word(p, "background")) { if ((n = css_color(v)) >= 0) d->bg = n; }
        else if (word(p, "font-weight"))
            d->bold = word(v, "bold") || (*v >= '6' && *v <= '9');
        else if (word(p, "text-align"))
            d->align = word(v, "center") ? 1 : word(v, "right") ? 2 : 0;
        else if (word(p, "display")) d->hide = word(v, "none") != 0;
        for (p = v; *p && *p != ';' && *p != end && *p != '}'; ++p) ;
    }
}

/* does "screen and (max-width: 600px), ..." up to end fit this window?
 * Anything not understood (print, not, prefers-...) counts as no. */
static int media(const char *p, const char *end)
{
    while (p < end) {
        int ok = 1;
        while (p < end && *p != ',') {
            int n, max = 0, v = 0;
            if (uncomment(p) != p) { p = uncomment(p); continue; }
            if (space(*p)) { ++p; continue; }
            if ((n = word(p, "only")) || (n = word(p, "screen")) ||
                (n = word(p, "all")) || (n = word(p, "and"))) { p += n; continue; }
            if ((n = word(p, "(min-width:")) ||
                (max = n = word(p, "(max-width:"))) {
                for (p += n; space(*p); ++p) ;
                for (; *p >= '0' && *p <= '9'; ++p)
                    if (v < 100000) v = v * 10 + *p - '0';
                if (*p == '.') for (++p; *p >= '0' && *p <= '9'; ++p) ;
                if (word(p, "px")) p += 2;
                else if (word(p, "em")) { p += 2; v *= 16; }
                else if (word(p, "rem")) { p += 3; v *= 16; }
                else ok = 0;
                while (space(*p)) ++p;
                if (*p == ')') ++p; else ok = 0;
                if (max ? win_w > v : win_w < v) ok = 0;
                continue;
            }
            ok = 0;
            ++p;
        }
        if (ok) return 1;
        ++p;                                /* past the comma */
    }
    return 0;
}

static void css_sheet(const char *p)      /* text of one <style> block */
{
    while (*p && !word(p, "</style")) {
        const char *sel, *body;
        while (space(*p) || *p == '}' || uncomment(p) != p)   /* } ends @media */
            p = space(*p) || *p == '}' ? p + 1 : uncomment(p);
        if (!*p || word(p, "</style")) return;
        sel = p;
        while (*p && *p != '{' && *p != ';' && !word(p, "</style"))
            p = uncomment(p) != p ? uncomment(p) : p + 1;
        if (*p == ';') { ++p; continue; }              /* @import ... */
        if (*p != '{') return;
        body = ++p;
        if (word(sel, "@media") && media(sel + 6, body - 1))
            continue;                       /* read the rules inside */
        {
            int level = 1;
            while (*p && level) {
                if (uncomment(p) != p) { p = uncomment(p); continue; }
                if (*p == '{') ++level;
                if (*p == '}') --level;
                ++p;
            }
        }
        while (space(*sel)) ++sel;
        if (*sel == '@') continue;                     /* other @ blocks */
        while (sel < body - 1 && nrule < RULES) {      /* "a, div p.x" */
            rule_t *r = &rule[nrule];
            int n = 0, ok = 1;
            while (space(*sel) || *sel == ',') ++sel;
            while (sel < body - 1 && *sel != ',') {
                if (uncomment(sel) != sel) { sel = uncomment(sel); continue; }
                if (word(sel, ":link")) { sel += 5; continue; }
                if (*sel == ':' || *sel == '[' || *sel == '+' ||
                    *sel == '~' || n >= 46) ok = 0;
                if (*sel == '>') {                       /* child */
                    if (n && r->sel[n - 1] == ' ') --n;
                    if (n < 47) r->sel[n++] = '>';
                } else if (space(*sel)) {       /* one space between parts */
                    if (n && r->sel[n - 1] != ' ' && r->sel[n - 1] != '>' && n < 47) r->sel[n++] = ' ';
                } else if (n < 47) {
                    r->sel[n++] = low(*sel);
                }
                ++sel;
            }
            while (n && r->sel[n - 1] == ' ') --n;
            r->sel[n] = '\0';
            if (ok && n) {
                r->d = r->imp = none;
                css_decls(body, '}', &r->d, &r->imp);
                ++nrule;
            }
        }
    }
}

static void css_reset(const char *h)
{
    nrule = depth = nfrm = 0;
    npal = 1;                                   /* 0 = default colour */
    page_bg = -1;
    for (; *h; ++h)
        if (*h == '<' && word(h + 1, "style")) {
            while (*h && *h != '>') ++h;
            if (!*h) break;
            css_sheet(h + 1);
        }
    {                        /* pages may leave out the <body> tag */
        int i;
        for (i = 0; i < nrule; ++i)
            if (rule[i].d.bg >= 0 && (word(rule[i].sel, "body") == 4 ||
                                      word(rule[i].sel, "html") == 4) &&
                !rule[i].sel[4])
                page_bg = rule[i].d.bg;
    }
}

/* value of attribute name inside the tag at t, or NULL */
static const char *attr(const char *t, const char *name)
{
    int n;
    for (; *t && *t != '>'; ++t)
        if (space(*t) && (n = word(t + 1, name)) && t[1 + n] == '=') {
            t += n + 2;
            return *t == '"' || *t == '\'' ? t + 1 : t;
        }
    return 0;
}

static unsigned char colour(int rgb)     /* palette index, 0 when full */
{
    int i;
    for (i = 1; i < npal && pal[i] != (unsigned)rgb; ++i) ;
    if (i == npal) {
        if (npal >= COLORS) return 0;
        pal[npal++] = (unsigned)rgb;
    }
    return (unsigned char)i;
}

static void apply(elem_t *e, const decl_t *d)
{
    int i;
    if (d->width != -1) e->width = (short)(d->width > 4000 ? 4000 : d->width);
    if (d->maxw != -1) e->maxw = (short)(d->maxw > 4000 ? 4000 : d->maxw);
    if (d->autom >= 0) e->autom = (unsigned char)d->autom;
    if (d->border >= 0) e->line = colour(d->border);
    else if (d->border == -2) e->line = 0;
    for (i = 0; i < 6; ++i)
        if (d->box[i] >= 0) e->box[i] = d->box[i];
    if (d->color >= 0) e->color = colour(d->color);
    if (d->bold >= 0) e->fl = (unsigned char)((e->fl & ~1) | d->bold);
    if (d->align >= 0) e->fl = (unsigned char)((e->fl & 1) | (d->align << 1));
    if (d->hide >= 0)            /* a hidden parent keeps children hidden */
        e->hide = d->hide || (depth && stk[depth - 1].hide);
    if (d->bg >= 0) {
        if (word(e->tag, "body") || word(e->tag, "html")) page_bg = d->bg;
        else e->back = e->own = colour(d->bg);
    }
}

static int part(char c) { return c && c != ' ' && c != '>' && c != '.' && c != '#'; }

/* is name (length n) one of the space separated words of list? */
static int has(const char *list, const char *name, int n)
{
    while (*list) {
        int i = 0;
        while (i < n && list[i] && low(list[i]) == name[i]) ++i;
        if (i == n && (!list[n] || space(list[n]))) return 1;
        while (*list && !space(*list)) ++list;
        while (space(*list)) ++list;
    }
    return 0;
}

/* one part such as "p.note#top" (ends at a space); adds to *spec */
static int compound(const char *s, const elem_t *e, int *spec)
{
    int n = 0;
    if (part(*s)) {
        while (part(s[n])) ++n;
        if (!(n == 1 && *s == '*')) {
            if (!(word(s, e->tag) == n && !e->tag[n])) return 0;
            ++*spec;
        }
        s += n;
    }
    while (*s == '.' || *s == '#') {
        char kind = *s++;
        for (n = 0; part(s[n]); ++n) ;
        if (!has(kind == '.' ? e->cls : e->id, s, n)) return 0;
        *spec += kind == '.' ? 100 : 10000;
        s += n;
    }
    return 1;
}

/* matches the parts left of sel[b] against stk[0..d]; adds to *spec */
static int ancestors(const char *sel, int b, int d, int *spec)
{
    int end, child;
    if (!b) return 1;
    child = sel[b - 1] == '>';
    end = b - 1;
    for (b = end; b && sel[b - 1] != ' ' && sel[b - 1] != '>'; --b) ;
    for (; d >= 0; --d) {
        int sp = *spec;
        if (compound(sel + b, &stk[d], &sp) && ancestors(sel, b, d - 1, &sp)) {
            *spec = sp;
            return 1;
        }
        if (child) break;                   /* only the direct parent */
    }
    return 0;
}

/* specificity of selector sel on e (whose ancestors are the stack), or -1 */
static int matches(const char *sel, const elem_t *e)
{
    int b = 0, spec = 0;
    while (sel[b]) ++b;
    while (b && sel[b - 1] != ' ' && sel[b - 1] != '>') --b;
    if (!compound(sel + b, e, &spec)) return -1;
    return ancestors(sel, b, depth - 1, &spec) ? spec : -1;
}

/* copy an attribute's value into out */
static void keep(const char *v, char *out, int cap)
{
    int n = 0;
    if (v) {
        char q = v[-1] == '"' || v[-1] == '\'' ? v[-1] : 0;
        for (; *v && (q ? *v != q : !space(*v) && *v != '>') && n < cap - 1; ++v)
            out[n++] = *v;
    }
    out[n] = '\0';
}

/* an opening or closing tag: t points at its name */
static void css_tag(const char *t, int closing)
{
    static const char *voids[] = { "br","img","meta","link","input","hr","source","wbr" };
    static const elem_t root = { .tag = "" };
    static const char *blk[] = { "p","div","ul","ol","li","tr","h1","h2","h3" };
    char name[12];
    const char *st;
    elem_t e;
    int n = 0, i;

    while (n < 11 && t[n] && !space(t[n]) && t[n] != '>' && t[n] != '/') {
        name[n] = low(t[n]); ++n;
    }
    name[n] = '\0';
    if (!n || name[0] == '!') return;
    for (i = depth - 1; i >= 0; --i)
        if (word(stk[i].tag, name) == n && !stk[i].tag[n]) break;
    end_below = 0;
    if (closing) {
        int was = depth;
        if (i >= 0) {
            depth = i;
            {                  /* also closes what was left open inside */
                int k;
                for (k = i; k < was; ++k)
                    if (stk[k].frame) frm[stk[k].frame - 1].b = len;
            }
            if (stk[i].block && !stk[i].hide)
                end_below = stk[i].box[MB] + stk[i].box[PB];
        }
        return;
    }
    for (i = 0; i < 8; ++i)
        if (word(name, voids[i]) == n && !voids[i][n]) return;
    if (depth && (word("p", name) || word("li", name) || word("tr", name) ||
                  word("td", name)) && word(stk[depth - 1].tag, name) == n)
    {                                              /* implicitly closed */
        --depth;
        if (stk[depth].frame) frm[stk[depth].frame - 1].b = len;
    }
    e = depth ? stk[depth - 1] : root;
    for (i = 0; i <= n; ++i) e.tag[i] = name[i];
    for (i = 0; i < 6; ++i) e.box[i] = 0;
    e.block = 0;
    e.frame = 0;
    e.autom = 0;
    e.width = e.maxw = -1;
    if (!depth) e.wide = (short)(win_w - 64 < PAGE_W ? win_w - 64 : PAGE_W);
    e.line = e.own = 0;
    for (i = 0; i < 9; ++i)
        if (word(name, blk[i]) == n && !blk[i][n]) e.block = 1;
    if (name[0] == 'a' && n == 1) e.color = 0;     /* links keep their colour */
    if (word(name, "center") == 6) e.fl = (unsigned char)((e.fl & 1) | 2);
    if ((n == 1 && name[0] == 'b') || word(name, "strong") == 6) e.fl |= 1;
    keep(attr(t, "class"), e.cls, sizeof(e.cls));
    keep(attr(t, "id"), e.id, sizeof(e.id));
    {                                     /* apply weakest rules first */
        short hit[RULES], sp[RULES];
        int k = 0, j, v;
        for (i = 0; i < nrule; ++i) {
            if ((v = matches(rule[i].sel, &e)) < 0) continue;
            for (j = k++; j && sp[j - 1] > v; --j) { sp[j] = sp[j - 1]; hit[j] = hit[j - 1]; }
            sp[j] = (short)(v > 32000 ? 32000 : v);
            hit[j] = (short)i;
        }
        {
            decl_t d = none, imp = none;
            if ((st = attr(t, "style")) != 0)
                css_decls(st, st[-1] == '\'' ? '\'' : '"', &d, &imp);
            for (j = 0; j < k; ++j) apply(&e, &rule[hit[j]].d);
            apply(&e, &d);
            for (j = 0; j < k; ++j) apply(&e, &rule[hit[j]].imp);
            apply(&e, &imp);
        }
    }
    if (e.block) {
        int room = e.wide - e.box[ML] - e.box[PL], w = room, v, left;
        if (e.width != -1) {
            v = e.width < -1 ? room * (-1000 - e.width) / 100 : e.width;
            if (v < w) w = v;
        }
        if (e.maxw != -1) {
            v = e.maxw < -1 ? room * (-1000 - e.maxw) / 100 : e.maxw;
            if (v < w) w = v;
        }
        if (w < 80) w = room < 80 ? room : 80;
        left = e.ind + e.box[ML] + e.box[PL] + (e.autom ? (room - w) / 2 : 0);
        if (w < 40) w = 40;
        e.ind = (short)(left > 700 ? 700 : left);
        e.wide = (short)w;
    }
    if (depth < DEPTH) stk[depth++] = e;
}

static const elem_t *css_now(void)
{
    static const elem_t root = { .tag = "" };
    return depth ? &stk[depth - 1] : &root;
}

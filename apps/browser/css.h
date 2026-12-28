/* Tiny CSS: tag, .class and #id selectors plus style="". Properties: color,
 * background(-color) of body, font-weight, text-align, display:none.
 * Included once by browser.c (no Makefile change needed). */
#define RULES 160
#define DEPTH 64
#define COLORS 64

typedef struct {
    int color, bg;                 /* -1: not set */
    signed char bold, align, hide; /* -1: not set; align 0 left 1 mid 2 right */
} decl_t;
typedef struct { char sel[48]; decl_t d; } rule_t;
typedef struct {
    char tag[12], cls[48], id[24];
    unsigned char color, back, fl, hide;
} elem_t;

static rule_t rule[RULES];
static elem_t stk[DEPTH];
static unsigned pal[COLORS];
static int nrule, depth, npal, page_bg;
static const decl_t none = { -1, -1, -1, -1, -1 };

static char low(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int space(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }
static int word(const char *p, const char *w)    /* length if p starts with w */
{
    int i;
    for (i = 0; w[i]; ++i) if (low(p[i]) != w[i]) return 0;
    return i;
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

/* "prop: value; ..." up to the character end */
static void css_decls(const char *p, char end, decl_t *d)
{
    while (*p && *p != end && *p != '}') {
        const char *v;
        int n;
        while (space(*p) || *p == ';') ++p;
        v = p;
        while (*v && *v != ':' && *v != ';' && *v != end && *v != '}') ++v;
        if (*v != ':') { p = v; if (*p == ';') continue; break; }
        ++v;
        while (space(*v)) ++v;
        if (word(p, "color")) { if ((n = css_color(v)) >= 0) d->color = n; }
        else if (word(p, "background")) { if ((n = css_color(v)) >= 0) d->bg = n; }
        else if (word(p, "font-weight"))
            d->bold = word(v, "bold") || (*v >= '6' && *v <= '9');
        else if (word(p, "text-align"))
            d->align = word(v, "center") ? 1 : word(v, "right") ? 2 : 0;
        else if (word(p, "display")) d->hide = word(v, "none") != 0;
        for (p = v; *p && *p != ';' && *p != end && *p != '}'; ++p) ;
    }
}

static void css_sheet(const char *p)      /* text of one <style> block */
{
    while (*p && !word(p, "</style")) {
        const char *sel = p, *body;
        while (*p && *p != '{' && *p != ';' && !word(p, "</style")) ++p;
        if (*p == ';') { ++p; continue; }              /* @import ... */
        if (*p != '{') return;
        body = ++p;
        {
            int level = 1;
            while (*p && level) { if (*p == '{') ++level; if (*p == '}') --level; ++p; }
        }
        while (space(*sel)) ++sel;
        if (*sel == '@') continue;                     /* @media: skipped */
        while (sel < body - 1 && nrule < RULES) {      /* "a, div p.x" */
            rule_t *r = &rule[nrule];
            int n = 0, ok = 1;
            while (space(*sel) || *sel == ',') ++sel;
            while (sel < body - 1 && *sel != ',') {
                if (word(sel, ":link")) { sel += 5; continue; }
                if (*sel == ':' || *sel == '>' || *sel == '[' || *sel == '+' ||
                    *sel == '~' || n >= 46) ok = 0;
                if (space(*sel)) {              /* one space between parts */
                    if (n && r->sel[n - 1] != ' ' && n < 47) r->sel[n++] = ' ';
                } else if (n < 47) {
                    r->sel[n++] = low(*sel);
                }
                ++sel;
            }
            while (n && r->sel[n - 1] == ' ') --n;
            r->sel[n] = '\0';
            if (ok && n) { r->d = none; css_decls(body, '}', &r->d); ++nrule; }
        }
    }
}

static void css_reset(const char *h)
{
    nrule = depth = 0;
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
    if (d->color >= 0) e->color = colour(d->color);
    if (d->bold >= 0) e->fl = (unsigned char)((e->fl & ~1) | d->bold);
    if (d->align >= 0) e->fl = (unsigned char)((e->fl & 1) | (d->align << 1));
    if (d->hide > 0) e->hide = 1;
    if (d->bg >= 0) {
        if (word(e->tag, "body") || word(e->tag, "html")) page_bg = d->bg;
        else e->back = colour(d->bg);
    }
}

static int part(char c) { return c && c != ' ' && c != '.' && c != '#'; }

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

/* specificity of selector sel on e (whose ancestors are the stack), or -1 */
static int matches(const char *sel, const elem_t *e)
{
    int end = 0, spec = 0, d = depth - 1, b;
    while (sel[end]) ++end;
    for (b = end; b && sel[b - 1] != ' '; --b) ;
    if (!compound(sel + b, e, &spec)) return -1;
    while (b) {                          /* parts further left: ancestors */
        end = b - 1;
        for (b = end; b && sel[b - 1] != ' '; --b) ;
        for (; d >= 0; --d) {
            int sp = spec;
            if (compound(sel + b, &stk[d], &sp)) { spec = sp; break; }
        }
        if (d-- < 0) return -1;
    }
    return spec;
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
    static const elem_t root = { "", "", "", 0, 0, 0, 0 };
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
    if (closing) { if (i >= 0) depth = i; return; }
    for (i = 0; i < 8; ++i)
        if (word(name, voids[i]) == n && !voids[i][n]) return;
    if (depth && (word("p", name) || word("li", name) || word("tr", name) ||
                  word("td", name)) && word(stk[depth - 1].tag, name) == n)
        --depth;                                   /* implicitly closed */
    e = depth ? stk[depth - 1] : root;
    for (i = 0; i <= n; ++i) e.tag[i] = name[i];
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
        for (j = 0; j < k; ++j) apply(&e, &rule[hit[j]].d);
    }
    if ((st = attr(t, "style")) != 0) {
        decl_t d = none;
        css_decls(st, st[-1] == '\'' ? '\'' : '"', &d);
        apply(&e, &d);
    }
    if (depth < DEPTH) stk[depth++] = e;
}

static const elem_t *css_now(void)
{
    static const elem_t root = { "", "", "", 0, 0, 0, 0 };
    return depth ? &stk[depth - 1] : &root;
}

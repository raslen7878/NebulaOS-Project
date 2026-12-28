/* Nebula Browser: local HTML pages, drawn on the framebuffer. */
#include "browser.h"
#include "../../include/fs.h"
#include "lwip_port.h"
#include "../../include/image.h"

#define SRC_MAX 524288
#define IMGS    8
#define TXT_MAX 49152
#define URL_MAX 256
#define LINKS   64
#define BOXES   128
#define HIST    16
#define TOP     88            /* title bar + toolbar */
#define STATUS  24
#define PAGE_W  900           /* widest text column */
#define LINE_H  22

enum { ST_TEXT, ST_HEAD, ST_LINK, ST_IMG, ST_FIELD };
enum { F_TEXT, F_HIDDEN, F_SUBMIT };
#define FORMS  8
#define FIELDS 24
#define TEXT_W 260

static char src[SRC_MAX], txt[TXT_MAX];
static unsigned char sty[TXT_MAX], lnk[TXT_MAX];
static char hrefs[LINKS][URL_MAX], url[URL_MAX], edit[URL_MAX];
static char hist[HIST][URL_MAX];
static struct { short x, y, w; unsigned char link; } box[BOXES];
static int scroll, lines, nhref, nbox, nhist, editing, cur_link;
static char fwd[HIST][URL_MAX], title[64];
static int nfwd, ntitle, in_title, rows = 1;
static int win_w = BROWSER_W, win_h = BROWSER_H;
static image_t img[IMGS];
static char img_src[IMGS][URL_MAX];
static int nimg, body_len;
/* work waiting for browser_tick(): shown = "Loading" is already on screen */
static int pending, next_img, shown;
static struct { char action[URL_MAX]; int post; } form[FORMS];
static struct { int form, type; char name[32], value[96]; } field[FIELDS];
static struct { short x, y, w, id; } fbox[FIELDS];
static int nform, nfield, nfbox, cur_form, focus;   /* focus: field + 1 */

static const char home[] =
    "<h1>Nebula Browser</h1><p>Click the address bar, type a path such as "
    "/home/user/page.html and press Enter.</p>"
    "<ul><li><a href=\"/home/user/page.html\">Open page.html</a></li></ul>";

static void copy_url(char *d, const char *s)
{
    int i;
    for (i = 0; i < URL_MAX - 1 && s[i]; ++i) d[i] = s[i];
    d[i] = '\0';
}

static int len;
#include "css.h"

static unsigned char col[TXT_MAX], fl[TXT_MAX], mark[TXT_MAX];
static unsigned short ind[TXT_MAX], edge[TXT_MAX];   /* line limits */

static void emit(char c, int s)
{
    char prev = len ? txt[len - 1] : '\n';
    if ((c == ' ' && (prev == ' ' || prev == '\n')) || (c == '\n' && prev == '\n'))
        return;
    if (css_now()->hide && c != '\n') return;
    if (len < TXT_MAX) {
        col[len] = css_now()->color;
        fl[len] = css_now()->fl;
        ind[len] = (unsigned short)css_now()->ind;
        edge[len] = (unsigned short)(depth ? ind[len] + css_now()->wide : PAGE_W);
        mark[len] = css_now()->back;
        txt[len] = c;
        lnk[len] = (unsigned char)cur_link;
        sty[len++] = (unsigned char)s;
    }
}

/* blank lines for px of vertical space; neighbours share the larger one */
static void space_lines(int px)
{
    int want = (px + LINE_H / 2) / LINE_H, have = 0;
    if (want > 6) want = 6;
    if (!want || !len) return;
    while (have < len && txt[len - 1 - have] == '\n') ++have;
    for (; have <= want && len < TXT_MAX; ++have) {
        col[len] = fl[len] = mark[len] = ind[len] = lnk[len] = sty[len] = 0;
        edge[len] = PAGE_W;
        txt[len++] = '\n';
    }
}

static void open_frame(elem_t *e)
{
    if (!e->block || e->hide || (!e->own && !e->line) || nfrm >= FRAMES) return;
    frm[nfrm].a = len;
    frm[nfrm].b = -1;
    frm[nfrm].left = (short)(e->ind - e->box[PL]);
    frm[nfrm].wide = (short)(e->wide + e->box[PL]);
    frm[nfrm].bg = e->own;
    frm[nfrm].line = e->line;
    e->frame = (short)++nfrm;
}

/* does p start with word w (case-insensitive)? returns its length or 0 */
static int starts(const char *p, const char *w)
{
    int i;
    for (i = 0; w[i]; ++i) {
        char c = p[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c != w[i]) return 0;
    }
    return i;
}

static int tag_is(const char *p, const char *name)
{
    int n = starts(p, name);
    return n && (p[n] == '>' || p[n] == ' ' || p[n] == '/' || p[n] == '\n' ||
                 p[n] == '\r' || p[n] == '\t' || !p[n]);
}

/* length of "http://" or "https://", 0 for a local path */
static int scheme(const char *s)
{
    int n = starts(s, "http://");
    return n ? n : starts(s, "https://");
}

#define SEARCH_URL "https://lite.duckduckgo.com/lite/?q="

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c |= 32;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* search results point to a redirect page: take the real target from uddg= */
static void unwrap_result(const char *t, char q, char *out)
{
    int n = 0;
    while (*t && *t != q && !starts(t, "uddg=")) ++t;
    if (!*t || *t == q) return;
    for (t += 5; *t && *t != q && *t != '&' && n < URL_MAX - 1; ++t) {
        if (*t == '%' && hexval(t[1]) >= 0 && hexval(t[2]) >= 0) {
            out[n++] = (char)(hexval(t[1]) * 16 + hexval(t[2]));
            t += 2;
        } else {
            out[n++] = *t;
        }
    }
    out[n] = '\0';
}

/* words typed in the address bar, not an address */
static int is_search(const char *s)
{
    int dot = 0;
    if (s[0] == '/' || scheme(s)) return 0;
    for (; *s && *s != '/'; ++s) {
        if (*s == ' ') return 1;
        if (*s == '.' || *s == ':') dot = 1;
    }
    return !dot;
}

/* appends text to out (URL_MAX), encoded for a query */
static int encode(char *out, int n, const char *text)
{
    static const char hex[] = "0123456789ABCDEF";
    for (; *text && n < URL_MAX - 4; ++text) {
        unsigned char c = (unsigned char)*text;
        if ((c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') ||
            c == '-' || c == '.' || c == '_') out[n++] = (char)c;
        else if (c == ' ') out[n++] = '+';
        else { out[n++] = '%'; out[n++] = hex[c >> 4]; out[n++] = hex[c & 15]; }
    }
    out[n] = '\0';
    return n;
}

static void search_url(const char *words, char *out)
{
    const char *p = SEARCH_URL;
    int n = 0;
    while (*p) out[n++] = *p++;
    encode(out, n, words);
}

/* remember href="..." of the <a> tag that starts at t */
static void take_href(const char *t)
{
    int n = 0;
    cur_link = 0;
    char q;
    while (*t && *t != '>' && !(starts(t, "href=") && (t[5] == '"' || t[5] == '\''))) ++t;
    if (!*t || *t == '>' || nhref >= LINKS) return;
    q = t[5];
    for (t += 6; *t && *t != q && n < URL_MAX - 1; ++t)
    {
        hrefs[nhref][n++] = *t;
        if (starts(t, "&amp;")) t += 4;
    }
    hrefs[nhref][n] = '\0';
    {
        const char *v = hrefs[nhref];
        while (*v && !starts(v, "duckduckgo.com/l/?")) ++v;
        if (*v) {
            char real[URL_MAX];
            copy_url(real, hrefs[nhref]);
            unwrap_result(hrefs[nhref], '\0', real);
            copy_url(hrefs[nhref], real);
        }
    }
    cur_link = ++nhref;
}

/* queue the picture of the <img> tag that starts at t */
static void take_img(const char *t)
{
    int n = 0, link = cur_link;
    char q;
    while (*t && *t != '>' && !((t[-1] == ' ' || t[-1] == '\n') &&
           starts(t, "src=") && (t[4] == '"' || t[4] == '\''))) ++t;
    if (!*t || *t == '>' || nimg >= IMGS) return;
    q = t[4];
    for (t += 5; *t && *t != q && n < URL_MAX - 1; ++t)
        img_src[nimg][n++] = *t;
    img_src[nimg][n] = '\0';
    emit('\n', 0);
    cur_link = ++nimg;                  /* for ST_IMG: picture number */
    emit('\1', ST_IMG);
    cur_link = link;
    emit('\n', 0);
}

static void attr_copy(const char *t, const char *name, char *out, int cap)
{
    const char *v = attr(t, name);
    int n = 0;
    char q;
    if (v) {
        q = v[-1] == '"' || v[-1] == '\'' ? v[-1] : 0;
        for (; *v && (q ? *v != q : !space(*v) && *v != '>') && n < cap - 1; ++v) {
            out[n++] = *v;
            if (starts(v, "&amp;")) v += 4;
        }
    }
    out[n] = '\0';
}

static void take_form(const char *t)
{
    char method[8];
    cur_form = 0;
    if (nform >= FORMS) return;
    attr_copy(t, "action", form[nform].action, URL_MAX);
    attr_copy(t, "method", method, sizeof(method));
    form[nform].post = starts(method, "post") != 0;
    cur_form = ++nform;
}

static void take_input(const char *t)
{
    char type[12];
    int k;
    if (!cur_form || nfield >= FIELDS) return;
    attr_copy(t, "type", type, sizeof(type));
    if (!type[0] || starts(type, "text") || starts(type, "search")) k = F_TEXT;
    else if (starts(type, "hidden")) k = F_HIDDEN;
    else if (starts(type, "submit")) k = F_SUBMIT;
    else return;                        /* password, checkbox...: not yet */
    field[nfield].form = cur_form - 1;
    field[nfield].type = k;
    attr_copy(t, "name", field[nfield].name, sizeof(field[0].name));
    attr_copy(t, "value", field[nfield].value, sizeof(field[0].value));
    ++nfield;
    if (k != F_HIDDEN) {
        int link = cur_link;
        cur_link = nfield;
        emit('\2', ST_FIELD);
        cur_link = link;
    }
}

static void parse(const char *h)     /* h is NUL-terminated */
{
    static const char *blocks[] = { "p", "div", "br", "ul", "ol", "li", "tr",
                                    "h1", "h2", "h3" };
    static const struct { const char *e; char c; } ent[] = {
        { "&amp;", '&' }, { "&lt;", '<' }, { "&gt;", '>' },
        { "&quot;", '"' }, { "&nbsp;", ' ' } };
    int head = 0, link = 0, skip = 0, i, n;

    len = 0;
    while (nimg) {                      /* drop the last page's pictures */
        --nimg;
        if (img[nimg].rgba) image_free(&img[nimg]);
        img[nimg].rgba = 0;
    }
    ntitle = in_title = 0;
    nform = nfield = cur_form = focus = 0;
    title[0] = '\0';
    css_reset(h);
    nhref = cur_link = 0;
    while (*h) {
        if (skip && !(h[0] == '<' && h[1] == '/' &&
                      (tag_is(h + 2, "script") || tag_is(h + 2, "style") ||
                       tag_is(h + 2, "title")))) {
            if (in_title && ntitle < 63 && (unsigned char)*h >= 32 &&
                (unsigned char)*h < 127) {
                title[ntitle++] = *h;
                title[ntitle] = '\0';
            }
            ++h;
            continue;
        }
        if (*h == '<') {
            int close = h[1] == '/';
            const char *t = h + 1 + close;
            if (starts(t, "!--")) {                       /* comment */
                while (*h && !starts(h, "-->")) ++h;
                if (*h) h += 3;
                continue;
            }
            if (tag_is(t, "script") || tag_is(t, "style") || tag_is(t, "title"))
            {
                skip = !close;
                in_title = !close && tag_is(t, "title");
            }
            if (!skip) {
                css_tag(t, close);
                for (i = 0; i < 10; ++i)
                    if (tag_is(t, blocks[i])) { emit('\n', 0); break; }
                if (close) space_lines(end_below);
                else if (i < 10 && css_now()->block && !css_now()->hide)
                    space_lines(css_now()->box[MT] + css_now()->box[PT]);
                if (!close && i < 10 && depth) open_frame(&stk[depth - 1]);
                if (tag_is(t, "h1") || tag_is(t, "h2") || tag_is(t, "h3"))
                    head = !close;
                if (tag_is(t, "a")) {
                    link = !close;
                    if (close) cur_link = 0; else take_href(t);
                }
                if (tag_is(t, "form")) {
                    if (close) cur_form = 0; else take_form(t);
                }
                if (!close && tag_is(t, "input") && !css_now()->hide)
                    take_input(t);
                if (!close && tag_is(t, "img") && !css_now()->hide) take_img(t);
                if (!close && tag_is(t, "li")) { emit('-', 0); emit(' ', 0); }
            }
            while (*h && *h != '>') ++h;
            if (*h) ++h;
            continue;
        }
        {
            char c = *h;
            n = 1;
            if (c == '&')
                for (i = 0; i < 5; ++i)
                    if (starts(h, ent[i].e)) {
                        c = ent[i].c;
                        n = starts(h, ent[i].e);
                        break;
                    }
            if (c == '&' && n == 1 && h[1] == '#') {
                int v = 0, k = 2, base = 10, d;
                if (h[k] == 'x' || h[k] == 'X') { base = 16; ++k; }
                while (k < 9 && (d = hexval(h[k])) >= 0 && d < base) {
                    v = v * base + d;
                    ++k;
                }
                if (h[k] == ';' && v >= 32 && v < 127) { c = (char)v; n = k + 1; }
            }
            if (c == '\n' || c == '\r' || c == '\t') c = ' ';
            if ((unsigned char)c >= 32 && (unsigned char)c < 127)
                emit(c, head ? ST_HEAD : link ? ST_LINK : ST_TEXT);
            h += n;
        }
    }
}

static void set_url(const char *prefix, const char *rest)
{
    char full[URL_MAX];
    int i = 0;
    while (*prefix && i < URL_MAX - 1) full[i++] = *prefix++;
    while (*rest && *rest != '\r' && *rest != '\n' && i < URL_MAX - 1)
        full[i++] = *rest++;
    full[i] = '\0';
    copy_url(url, full);
    copy_url(edit, full);
}

/* redirect target: absolute, or a path on the same host */
static int redirect(const char *to)
{
    char origin[URL_MAX];
    int i = scheme(url);
    if (scheme(to)) { set_url("", to); return 1; }
    if (*to != '/' || to[1] == '/') return 0;
    while (url[i] && url[i] != '/') ++i;
    copy_url(origin, url);
    origin[i] = '\0';
    set_url(origin, to);
    return 1;
}

/* fetches url and leaves the page body in src */
static const char *fetch(void)
{
    int hops;
    body_len = -1;
    for (hops = 0; hops < 5; ++hops) {
        char host[URL_MAX];
        const char *p = url + scheme(url);
        int i = 0, n, b, end = -1, secure = scheme(url) == 8;

        while (*p && *p != '/' && i < URL_MAX - 1) host[i++] = *p++;
        host[i] = '\0';
        n = lwip_http_get(secure, host, *p ? p : "/", src, SRC_MAX);
        if (n == -2)
            return "<h1>HTTPS refused</h1><p>This CPU has no RDRAND. In QEMU "
                   "add -cpu max.</p>";
        if (n == -3 || (n < 0 && secure && lwip_tls_error()))
            return "<h1>Secure connection failed</h1><p>Unknown certificate "
                   "authority, wrong date or unsupported server.</p>";
        if (n < 0)
            return "<h1>No answer</h1><p>Check the network and the address.</p>";
        for (b = 0; b + 3 < n && end < 0; ++b)
            if (starts(src + b, "\r\n\r\n")) end = b;
        if (end < 0) return "<h1>Bad response</h1>";
        if (n > 9 && src[9] == '3') {
            for (b = 0; b < end; ++b)
                if (src[b] == '\n' && starts(src + b + 1, "location: ")) break;
            if (b < end && redirect(src + b + 11)) continue;
        }
        body_len = n - end - 4;
        return src + end + 4;
    }
    return "<h1>Too many redirects</h1>";
}

static void load(const char *path)
{
    int fd, n = 0, r;
    copy_url(url, path);
    copy_url(edit, path);
    scroll = 0;
    pending = shown = next_img = 0;
    if (!url[0]) { parse(home); return; }
    if (is_search(url)) {                          /* "linux kernel" */
        char found[URL_MAX];
        search_url(url, found);
        set_url("", found);
    }
    if (url[0] != '/' && !scheme(url)) {           /* "example.com" */
        char name[URL_MAX];
        copy_url(name, url);
        set_url("https://", name);
    }
    if (scheme(url)) {                  /* fetched by browser_tick() */
        parse("<p>Loading...</p>");
        pending = 1;
        return;
    }
    fd = fs_open(url);
    if (fd >= 0) {
        while (n < SRC_MAX - 1 && (r = fs_read(fd, src + n, SRC_MAX - 1 - n)) > 0)
            n += r;
        fs_close(fd);
    }
    src[n] = '\0';
    parse(n ? src : "<h1>Page not found</h1><p>Check the path.</p>");
    pending = nimg ? 2 : 0;
}

static void push(char stack[][URL_MAX], int *n, const char *s)
{
    int i;
    if (*n == HIST) {                          /* drop the oldest */
        for (i = 1; i < HIST; ++i) copy_url(stack[i - 1], stack[i]);
        --*n;
    }
    copy_url(stack[(*n)++], s);
}

static void go(const char *path)
{
    push(hist, &nhist, url);
    nfwd = 0;
    load(path);
}

static void back(void)
{
    if (!nhist) return;
    push(fwd, &nfwd, url);
    load(hist[--nhist]);
}

static void forward(void)
{
    if (!nfwd) return;
    push(hist, &nhist, url);
    load(fwd[--nfwd]);
}

/* a relative link is taken from the folder of the current page */
static void join(const char *href, char *full)
{
    int i, dir = 0;
    if (scheme(href) || (href[0] == '/' && !scheme(url))) {
        copy_url(full, href);
        return;
    }
    if (href[0] == '/' && href[1] == '/') {          /* //host/path */
        const char *p = "https:";
        for (i = 0; p[i]; ++i) full[i] = p[i];
        while (i < URL_MAX - 1 && *href) full[i++] = *href++;
        full[i] = '\0';
        return;
    }
    for (i = scheme(url); url[i]; ++i) {
        if (url[i] != '/') continue;
        dir = i + 1;
        if (href[0] == '/' && scheme(url)) { dir = i; break; }  /* host only */
    }
    if (!dir && scheme(url)) dir = i;                /* "http://host" */
    for (i = 0; i < dir; ++i) full[i] = url[i];
    if (scheme(url) && href[0] != '/' && i && full[i - 1] != '/' &&
        i < URL_MAX - 1)
        full[i++] = '/';
    while (i < URL_MAX - 1 && *href) full[i++] = *href++;
    full[i] = '\0';
}

static void follow(const char *href)
{
    char full[URL_MAX];
    join(href, full);
    go(full);
}

/* downloads and decodes one picture; a failed one stays empty */
static void load_image(int i)
{
    char page[URL_MAX], typed[URL_MAX], full[URL_MAX];
    copy_url(page, url);
    copy_url(typed, edit);
    join(img_src[i], full);
    if (scheme(full)) {
        const char *body;
        set_url("", full);
        body = fetch();
        if (body_len > 0 &&
            image_load_memory((const uint8_t *)body, (uint32_t)body_len,
                              &img[i]) != IMAGE_OK)
            img[i].rgba = 0;
    } else if (image_load(full, &img[i]) != IMAGE_OK) {
        img[i].rgba = 0;
    }
    copy_url(url, page);
    copy_url(edit, typed);              /* keep what is being typed */
}

#include "results.h"

int browser_tick(void)
{
    if (!pending || !shown) return 0;
    shown = 0;
    if (pending == 1) {
        const char *body = fetch();
        if (starts(url, SEARCH_URL) && body_len > 0)
            body = results_page(body);
        parse(body);
        next_img = 0;
    } else {
        load_image(next_img++);
    }
    pending = next_img < nimg ? 2 : 0;
    return 1;
}

/* sends a form as GET; button: the field clicked, or -1 for Enter */
static void submit(int f, int button)
{
    char full[URL_MAX];
    int i, n, first = 1;
    join(form[f].action[0] ? form[f].action : url, full);
    for (n = 0; full[n] && full[n] != '?' && full[n] != '#'; ++n) ;
    full[n] = '\0';
    focus = 0;
    /* POST is not supported; DuckDuckGo Lite also accepts GET */
    if (form[f].post) {
        for (i = 0; full[i] && !starts(full + i, "duckduckgo.com"); ++i) ;
        if (!full[i]) return;
    }
    for (i = 0; i < nfield; ++i) {
        if (field[i].form != f || !field[i].name[0] ||
            (field[i].type == F_SUBMIT && i != button)) continue;
        if (n < URL_MAX - 4) full[n++] = first ? '?' : '&';
        first = 0;
        n = encode(full, n, field[i].name);
        if (n < URL_MAX - 4) full[n++] = '=';
        n = encode(full, n, field[i].value);
    }
    full[n] = '\0';
    go(full);
}

void browser_open(void)
{
    nhist = nfwd = editing = 0;
    load("");
}

static void scroll_by(int d)
{
    int max = lines - rows + 1;
    scroll += d;
    if (scroll > max) scroll = max;
    if (scroll < 0) scroll = 0;
}

static void button(const browser_gfx_t *g, int x, int y, int w, const char *s,
                   int on)
{
    g->fill(x, y, w, 30, on ? 0x34245f : 0x221840, 255);
    g->text(x + (w - g->width(s, 1)) / 2, y + 8, s,
            on ? 0xffffff : 0x6d6390, 1);
}

/* width of the line that starts at text position i (for centre/right) */
static int line_width(const browser_gfx_t *g, int i, int max)
{
    int w = 0, gap = 0;
    while (i < len && txt[i] != '\n' && sty[i] != ST_IMG) {
        char part[64];
        int n = 0, ww, a = i;
        if (txt[i] == ' ') { gap += 6; ++i; continue; }
        if (sty[i] == ST_FIELD) {
            w += gap + (field[lnk[i] - 1].type == F_TEXT ? TEXT_W : 80);
            gap = 6;
            ++i;
            continue;
        }
        while (i < len && txt[i] != ' ' && txt[i] != '\n' && sty[i] == sty[a] &&
               lnk[i] == lnk[a] && col[i] == col[a] && fl[i] == fl[a] && n < 63)
            part[n++] = txt[i++];
        part[n] = '\0';
        ww = g->width(part, sty[a] == ST_HEAD || (fl[a] & 1));
        if (w && w + gap + ww > max) break;
        w += gap + ww;
        gap = 0;
    }
    return w;
}

static int top_row[FRAMES], end_row[FRAMES];
static void no_fill(int x, int y, int w, int h, unsigned c, int a)
{ (void)x; (void)y; (void)w; (void)h; (void)c; (void)a; }
static void no_text(int x, int y, const char *s, unsigned c, int b)
{ (void)x; (void)y; (void)s; (void)c; (void)b; }
static void no_image(int x, int y, int w, int h, const unsigned char *p,
                     int iw, int ih, int t, int b)
{ (void)x; (void)y; (void)w; (void)h; (void)p; (void)iw; (void)ih; (void)t; (void)b; }

/* character i is drawn on this row: grow the frames that hold it */
static void mark_rows(int i, int row)
{
    int k;
    for (k = 0; k < nfrm; ++k) {
        if (i < frm[k].a || (frm[k].b >= 0 && i >= frm[k].b)) continue;
        if (top_row[k] < 0 || row < top_row[k]) top_row[k] = row;
        if (row > end_row[k]) end_row[k] = row;
    }
}

/* the right limit of character i inside a column of width max */
static int limit(int i, int max) { return edge[i] < max ? edge[i] : max; }

static void paint_frames(const browser_gfx_t *g, int x, int y, int max)
{
    int k;
    for (k = 0; k < nfrm; ++k) {
        int a = top_row[k] - scroll, b = end_row[k] - scroll + 1;
        int px, py, w, h;
        if (a < 0) a = 0;
        if (b > rows) b = rows;
        if (top_row[k] < 0 || b <= a) continue;
        px = x + frm[k].left - 6;
        w = (frm[k].left + frm[k].wide < max ? frm[k].wide
                                             : max - frm[k].left) + 12;
        py = y + a * LINE_H - 4;
        h = (b - a) * LINE_H + 2;
        if (frm[k].bg) g->fill(px, py, w, h, pal[frm[k].bg], 255);
        if (frm[k].line) {
            unsigned c = pal[frm[k].line];
            g->fill(px, py, w, 1, c, 255);
            g->fill(px, py + h - 1, w, 1, c, 255);
            g->fill(px, py, 1, h, c, 255);
            g->fill(px + w - 1, py, 1, h, c, 255);
        }
    }
}

void browser_draw(const browser_gfx_t *g, int x, int y, int w, int h)
{
    int i = 0, cx = 0, line = 0, dark, start = 1, max, left, bar_w, view_h;

    win_w = w;
    win_h = h;
    view_h = h - TOP - STATUS;
    rows = (view_h - 16) / LINE_H;
    if (rows < 1) rows = 1;
    max = w - 64 < PAGE_W ? w - 64 : PAGE_W;
    left = (w - 12 - max) / 2;                 /* centred column */

    g->fill(x, y, w, TOP, 0x18102c, 255);
    g->text(x + 46, y + 12, title[0] ? title : "Nebula Browser", 0xffffff, 1);
    g->text(x + w - 64, y + 12, "_", 0x9a90b8, 1);
    g->text(x + w - 24, y + 12, "X", 0xffffff, 1);

    button(g, x + 12, y + 48, 36, "<", nhist > 0);
    button(g, x + 52, y + 48, 36, ">", nfwd > 0);
    button(g, x + 92, y + 48, 64, "Reload", 1);
    button(g, x + 160, y + 48, 56, "Home", 1);
    bar_w = w - 236;
    g->fill(x + 224, y + 48, bar_w, 30, editing ? 0x3b2a70 : 0x0d0919, 255);
    g->fill(x + 224, y + 76, bar_w, 2, editing ? 0x8b5cf6 :
            starts(url, "https://") ? 0x34d399 : 0x3b2a70, 255);
    {
        const char *s = editing ? edit : url;
        if (!*s && !editing) s = "Search DuckDuckGo or type an address";
        while (*s && g->width(s, 0) > bar_w - 24) ++s;   /* show the end */
        g->text(x + 234, y + 56, s, 0xebe8f5, 0);
        if (editing)
            g->fill(x + 235 + g->width(s, 0), y + 54, 2, 18, 0x22d3ee, 255);
    }

    {
        unsigned bg = page_bg >= 0 ? (unsigned)page_bg : 0xf7f6fb;
        dark = ((bg >> 16 & 255) * 3 + (bg >> 8 & 255) * 6 + (bg & 255)) < 1280;
        g->fill(x, y + TOP, w, view_h, bg, 255);             /* the page */
    }

    {
    const browser_gfx_t *real = g;
    browser_gfx_t quiet = { no_fill, no_text, g->width, no_image };
    int pass;
    for (pass = nfrm ? 0 : 1; pass < 2; ++pass) {
    g = pass ? real : &quiet;
    if (pass && nfrm) paint_frames(g, x + left, y + TOP + 8, max);
    i = cx = line = 0;
    if (!pass)
        for (start = 0; start < nfrm; ++start) top_row[start] = end_row[start] = -1;
    start = 1;
    nbox = nfbox = 0;
    while (i < len) {
        char word[64];
        int n = 0, ww, s = sty[i], l = lnk[i], bold = s == ST_HEAD || (fl[i] & 1);
        int c = col[i], f = fl[i], bk = mark[i];

        if (txt[i] == '\n') { cx = 0; ++line; ++i; start = 1; continue; }
        if (start) cx = ind[i];
        if (start && s != ST_IMG && (f >> 1)) {
            int gap = limit(i, max) - ind[i] - line_width(g, i, limit(i, max) - ind[i]);
            if (gap > 0) cx += (f >> 1) == 1 ? gap / 2 : gap;
        }
        start = 0;
        if (txt[i] == ' ') { cx += 6; ++i; continue; }
        if (s == ST_FIELD) {
            int k = l - 1, fw;
            const char *v = field[k].value;
            ++i;
            if (field[k].type == F_SUBMIT && !*v) v = "Submit";
            fw = field[k].type == F_TEXT ? TEXT_W : g->width(v, 1) + 24;
            if (fw > limit(i - 1, max) - ind[i - 1]) fw = limit(i - 1, max) - ind[i - 1];
            if (cx > ind[i - 1] && cx + fw > limit(i - 1, max)) { cx = ind[i - 1]; ++line; }
            if (!pass) mark_rows(i - 1, line);
            if (line >= scroll && line - scroll < rows) {
                int px = x + left + cx,
                    py = y + TOP + 8 + (line - scroll) * LINE_H;
                if (field[k].type == F_TEXT) {
                    g->fill(px, py - 3, fw, 21, focus == l ? 0x8b5cf6 : 0xb8b2cc, 255);
                    g->fill(px + 1, py - 2, fw - 2, 19, 0xffffff, 255);
                    while (*v && g->width(v, 0) > fw - 14) ++v;
                    g->text(px + 6, py, v, 0x1f1b2e, 0);
                    if (focus == l)
                        g->fill(px + 7 + g->width(v, 0), py - 1, 2, 17, 0x5b21b6, 255);
                } else {
                    g->fill(px, py - 3, fw, 21, 0x5b21b6, 255);
                    g->text(px + 12, py, v, 0xffffff, 1);
                }
                fbox[nfbox].x = (short)(px - x);
                fbox[nfbox].y = (short)(py - 3 - y);
                fbox[nfbox].w = (short)fw;
                fbox[nfbox++].id = (short)k;
            }
            cx += fw + 6;
            continue;
        }
        if (s == ST_IMG) {
            const image_t *m = &img[l - 1];
            int iw, ih, tall, top;
            int in = ind[i];
            ++i;
            cx = 0;
            if (!m->rgba) {
                if (line >= scroll && line - scroll < rows)
                    g->text(x + left + in, y + TOP + 8 + (line - scroll) * LINE_H,
                            "[image]", 0x8a849c, 0);
                if (!pass) mark_rows(i - 1, line);
                ++line;
                continue;
            }
            iw = (int)m->w;
            ih = (int)m->h;
            int room = limit(i - 1, max) - in;
            if (iw > room) { ih = ih * room / iw; iw = room; }
            if (ih > 440) { iw = iw * 440 / ih; ih = 440; }
            if (iw < 1) iw = 1;
            if (ih < 1) ih = 1;
            tall = (ih + LINE_H - 1) / LINE_H;
            top = y + TOP + 8 + (line - scroll) * LINE_H;
            if (line + tall > scroll && line - scroll < rows)
                g->image(x + left + in, top, iw, ih, m->rgba, (int)m->w, (int)m->h,
                         y + TOP, y + h - STATUS);
            if (!pass) { mark_rows(i - 1, line); mark_rows(i - 1, line + tall - 1); }
            line += tall;
            continue;
        }
        while (i < len && txt[i] != ' ' && txt[i] != '\n' && sty[i] == s &&
               lnk[i] == l && col[i] == c && fl[i] == f && mark[i] == bk &&
               n < 63)
            word[n++] = txt[i++];
        word[n] = '\0';
        ww = g->width(word, bold);
        if (cx > ind[i - n] && cx + ww > limit(i - n, max)) {
            cx = ind[i - n];
            ++line;
            if (f >> 1) {                       /* align the wrapped line too */
                int gap = limit(i - n, max) - cx -
                          line_width(g, i - n, limit(i - n, max) - cx);
                if (gap > 0) cx += (f >> 1) == 1 ? gap / 2 : gap;
            }
        }
        if (!pass) mark_rows(i - n, line);
        if (line >= scroll && line - scroll < rows && ww <= max) {
            int px = x + left + cx, py = y + TOP + 8 + (line - scroll) * LINE_H;
            unsigned ink = c ? pal[c] :
                           l ? (dark ? 0xa78bfa : 0x5b21b6) :
                           s == ST_HEAD ? (dark ? 0x22d3ee : 0x0e7490) :
                           (dark ? 0xebe8f5 : 0x1f1b2e);
            if (bk) g->fill(px - 3, py - 2, ww + 6, 20, pal[bk], 255);
            g->text(px, py, word, ink, bold);
            if (l && nbox < BOXES) {
                g->fill(px, py + 17, ww, 1, ink, 180);
                box[nbox].x = (short)(px - x);
                box[nbox].y = (short)(py - y);
                box[nbox].w = (short)ww;
                box[nbox++].link = (unsigned char)l;
            }
        }
        cx += ww;
    }
    }
    g = real;
    }
    lines = line;

    g->fill(x + w - 12, y + TOP, 12, view_h, 0xe4e1f0, 255);   /* scrollbar */
    {
        int total = lines + 1, th = view_h, ty = 0;
        if (total > rows) {
            th = view_h * rows / total;
            if (th < 24) th = 24;
            ty = (view_h - th) * scroll / (total - rows);
            if (ty > view_h - th) ty = view_h - th;
        }
        g->fill(x + w - 10, y + TOP + ty, 8, th, 0x8b5cf6, 255);
    }
    g->fill(x, y + h - STATUS, w, STATUS, 0x18102c, 255);
    shown = 1;
    g->text(x + 12, y + h - STATUS + 5,
            pending ? "Loading... (Esc: stop)" :
            starts(url, "https://") ? "Secure (HTTPS)" :
            starts(url, "http://") ? "Not secure (HTTP)" : "Local page",
            0x9a90b8, 0);
}

void browser_click(int cx, int cy)
{
    int i;
    editing = focus = 0;
    if (cy >= 48 && cy < 78) {
        if (cx >= 12 && cx < 48) back();
        else if (cx >= 52 && cx < 88) forward();
        else if (cx >= 92 && cx < 156) load(url);
        else if (cx >= 160 && cx < 216) go("");
        else if (cx >= 224 && cx < win_w - 12) editing = 1;
        return;
    }
    if (cx >= win_w - 12 && cy >= TOP && cy < win_h - STATUS) {
        scroll_by(cy < TOP + (win_h - TOP - STATUS) / 2 ? -rows : rows);
        return;
    }
    for (i = 0; i < nfbox; ++i)
        if (cx >= fbox[i].x && cx < fbox[i].x + fbox[i].w &&
            cy >= fbox[i].y && cy < fbox[i].y + 21) {
            int k = fbox[i].id;
            if (field[k].type == F_TEXT) focus = k + 1;
            else submit(field[k].form, k);
            return;
        }
    for (i = 0; i < nbox; ++i)
        if (cx >= box[i].x && cx < box[i].x + box[i].w &&
            cy >= box[i].y && cy < box[i].y + LINE_H) {
            follow(hrefs[box[i].link - 1]);
            return;
        }
}

int browser_key(char key)
{
    int n = 0;
    if (key == 0x15 || key == 0x04) {       /* mouse wheel */
        scroll_by(key == 0x15 ? -3 : 3);
        return 1;
    }
    if (key == 27 && pending && !editing) {
        pending = 0;
        return 1;
    }
    if (focus) {                        /* typing into a field of the page */
        char *v = field[focus - 1].value;
        while (v[n]) ++n;
        if (key == 27) focus = 0;
        else if (key == '\n' || key == '\r') submit(field[focus - 1].form, -1);
        else if (key == '\b' || key == 127) { if (n) v[n - 1] = '\0'; }
        else if (key >= 32 && key < 127 &&
                 n < (int)sizeof(field[0].value) - 1) {
            v[n] = key;
            v[n + 1] = '\0';
        }
        return 1;
    }
    if (editing) {
        while (edit[n]) ++n;
        if (key == 27) { editing = 0; copy_url(edit, url); }
        else if (key == '\n' || key == '\r') {
            char path[URL_MAX];
            copy_url(path, edit);
            editing = 0;
            go(path);
        } else if (key == '\b' || key == 127) { if (n) edit[n - 1] = '\0'; }
        else if (key >= 32 && key < 127 && n < URL_MAX - 1) {
            edit[n] = key;
            edit[n + 1] = '\0';
        }
        return 1;
    }
    if (key == 'j') scroll_by(1);
    else if (key == 'k') scroll_by(-1);
    else if (key == ' ') scroll_by(rows - 1);
    else if (key == 'r') load(url);
    else return 0;
    return 1;
}

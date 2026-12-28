/* Nebula Browser: local HTML pages, drawn on the framebuffer. */
#include "browser.h"
#include "../../include/fs.h"
#include "lwip_port.h"

#define SRC_MAX 131072
#define TXT_MAX 49152
#define URL_MAX 256
#define LINKS   64
#define BOXES   128
#define HIST    16
#define TOP     88            /* title bar + toolbar */
#define LINE_H  22

enum { ST_TEXT, ST_HEAD, ST_LINK };

static char src[SRC_MAX], txt[TXT_MAX];
static unsigned char sty[TXT_MAX], lnk[TXT_MAX];
static char hrefs[LINKS][URL_MAX], url[URL_MAX], edit[URL_MAX];
static char hist[HIST][URL_MAX];
static struct { short x, y, w; unsigned char link; } box[BOXES];
static int len, scroll, lines, nhref, nbox, nhist, editing, cur_link;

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

static void emit(char c, int s)
{
    char prev = len ? txt[len - 1] : '\n';
    if ((c == ' ' && (prev == ' ' || prev == '\n')) || (c == '\n' && prev == '\n'))
        return;
    if (len < TXT_MAX) {
        txt[len] = c;
        lnk[len] = (unsigned char)cur_link;
        sty[len++] = (unsigned char)s;
    }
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

/* remember href="..." of the <a> tag that starts at t */
static void take_href(const char *t)
{
    int n = 0;
    cur_link = 0;
    while (*t && *t != '>' && !starts(t, "href=\"")) ++t;
    if (!*t || *t == '>' || nhref >= LINKS) return;
    for (t += 6; *t && *t != '"' && n < URL_MAX - 1; ++t)
        hrefs[nhref][n++] = *t;
    hrefs[nhref][n] = '\0';
    cur_link = ++nhref;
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
    nhref = cur_link = 0;
    while (*h) {
        if (*h == '<') {
            int close = h[1] == '/';
            const char *t = h + 1 + close;
            if (starts(t, "!--")) {                       /* comment */
                while (*h && !starts(h, "-->")) ++h;
                if (*h) h += 3;
                continue;
            }
            if (tag_is(t, "script") || tag_is(t, "style") || tag_is(t, "title"))
                skip = !close;
            if (!skip) {
                for (i = 0; i < 10; ++i)
                    if (tag_is(t, blocks[i])) { emit('\n', 0); break; }
                if (tag_is(t, "h1") || tag_is(t, "h2") || tag_is(t, "h3"))
                    head = !close;
                if (tag_is(t, "a")) {
                    link = !close;
                    if (close) cur_link = 0; else take_href(t);
                }
                if (!close && tag_is(t, "li")) { emit('-', 0); emit(' ', 0); }
            }
            while (*h && *h != '>') ++h;
            if (*h) ++h;
            continue;
        }
        if (skip) { ++h; continue; }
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
            if (c == '\n' || c == '\r' || c == '\t') c = ' ';
            if ((unsigned char)c >= 32 && (unsigned char)c < 127)
                emit(c, head ? ST_HEAD : link ? ST_LINK : ST_TEXT);
            h += n;
        }
    }
}

/* length of "http://" or "https://", 0 for a local path */
static int scheme(const char *s)
{
    int n = starts(s, "http://");
    return n ? n : starts(s, "https://");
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
    if (!url[0]) { parse(home); return; }
    if (url[0] != '/' && !scheme(url)) {           /* "example.com" */
        char name[URL_MAX];
        copy_url(name, url);
        set_url("https://", name);
    }
    if (scheme(url)) { parse(fetch()); return; }
    fd = fs_open(url);
    if (fd >= 0) {
        while (n < SRC_MAX - 1 && (r = fs_read(fd, src + n, SRC_MAX - 1 - n)) > 0)
            n += r;
        fs_close(fd);
    }
    src[n] = '\0';
    parse(n ? src : "<h1>Page not found</h1><p>Check the path.</p>");
}

static void go(const char *path)
{
    int i;
    if (nhist == HIST) {                       /* drop the oldest */
        for (i = 1; i < HIST; ++i) copy_url(hist[i - 1], hist[i]);
        --nhist;
    }
    copy_url(hist[nhist++], url);
    load(path);
}

/* a relative link is taken from the folder of the current page */
static void follow(const char *href)
{
    char full[URL_MAX];
    int i, dir = 0;
    if (scheme(href)) { go(href); return; }
    if (href[0] == '/' && !scheme(url)) { go(href); return; }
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
    go(full);
}

void browser_open(void)
{
    nhist = editing = 0;
    load("");
}

static void scroll_by(int d)
{
    scroll += d;
    if (scroll > lines) scroll = lines;
    if (scroll < 0) scroll = 0;
}

static void button(const browser_gfx_t *g, int x, int y, int w, const char *s)
{
    g->fill(x, y, w, 30, 0x2a1d52, 255);
    g->text(x + (w - g->width(s, 1)) / 2, y + 8, s, 0xebe8f5, 1);
}

void browser_draw(const browser_gfx_t *g, int x, int y)
{
    int i = 0, cx = 0, line = 0;
    const int max = BROWSER_W - 40, rows = (BROWSER_H - TOP - 16) / LINE_H;

    g->fill(x, y, BROWSER_W, BROWSER_H, 0x18102c, 248);
    g->text(x + 46, y + 12, "Nebula Browser", 0xffffff, 1);
    g->text(x + BROWSER_W - 64, y + 12, "_", 0x9a90b8, 1);
    g->text(x + BROWSER_W - 24, y + 12, "X", 0xffffff, 1);
    g->fill(x, y + 40, BROWSER_W, 1, 0x8b5cf6, 90);
    button(g, x + 12, y + 48, 60, "Back");
    button(g, x + 78, y + 48, 70, "Reload");
    button(g, x + BROWSER_W - 104, y + 48, 44, "Up");
    button(g, x + BROWSER_W - 56, y + 48, 44, "Dn");
    g->fill(x + 156, y + 48, BROWSER_W - 268, 30, editing ? 0x3b2a70 : 0x0d0919, 255);
    {
        const char *s = editing ? edit : url;
        while (*s && g->width(s, 0) > BROWSER_W - 292) ++s;   /* show the end */
        g->text(x + 166, y + 56, s, 0xebe8f5, 0);
        if (editing)
            g->fill(x + 167 + g->width(s, 0), y + 54, 2, 18, 0x8b5cf6, 255);
    }

    nbox = 0;
    while (i < len) {
        char word[64];
        int n = 0, ww, s = sty[i], l = lnk[i], bold = s == ST_HEAD;

        if (txt[i] == '\n') { cx = 0; ++line; ++i; continue; }
        if (txt[i] == ' ') { cx += 6; ++i; continue; }
        while (i < len && txt[i] != ' ' && txt[i] != '\n' && sty[i] == s &&
               lnk[i] == l && n < 63)
            word[n++] = txt[i++];
        word[n] = '\0';
        ww = g->width(word, bold);
        if (cx && cx + ww > max) { cx = 0; ++line; }
        if (line >= scroll && line - scroll < rows && ww <= max) {
            int px = x + 20 + cx, py = y + TOP + 8 + (line - scroll) * LINE_H;
            g->text(px, py, word, s == ST_LINK ? 0xa78bfa :
                    bold ? 0x22d3ee : 0xebe8f5, bold);
            if (l && nbox < BOXES) {
                g->fill(px, py + 17, ww, 1, 0xa78bfa, 255);
                box[nbox].x = (short)(px - x);
                box[nbox].y = (short)(py - y);
                box[nbox].w = (short)ww;
                box[nbox++].link = (unsigned char)l;
            }
        }
        cx += ww;
    }
    lines = line;
}

void browser_click(int cx, int cy)
{
    int i;
    editing = 0;
    if (cy >= 48 && cy < 78) {
        if (cx >= 12 && cx < 72) { if (nhist) load(hist[--nhist]); }
        else if (cx >= 78 && cx < 148) load(url);
        else if (cx >= 156 && cx < BROWSER_W - 112) editing = 1;
        else if (cx >= BROWSER_W - 104 && cx < BROWSER_W - 60) scroll_by(-5);
        else if (cx >= BROWSER_W - 56 && cx < BROWSER_W - 12) scroll_by(5);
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
    else if (key == ' ') scroll_by(10);
    else if (key == 'r') load(url);
    else return 0;
    return 1;
}

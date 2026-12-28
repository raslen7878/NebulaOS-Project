/* Rebuilds a DuckDuckGo Lite answer as our own page: title, snippet, link.
 * Included once by browser.c. */
#define RES_MAX 32768
static char res[RES_MAX];
static int rlen;

static void put(const char *s, int n)        /* n < 0: the whole string */
{
    while (*s && n-- && rlen < RES_MAX - 1) res[rlen++] = *s++;
    res[rlen] = '\0';
}

/* the next tag carrying this class, at or after p */
static const char *tag_with(const char *p, const char *cls)
{
    for (; *p; ++p)
        if (*p == '<' && p[1] != '/') {
            const char *v = attr(p + 1, "class");
            if (v && starts(v, cls)) return p;
        }
    return 0;
}

/* copy what is between the tag at p and its closing tag */
static void inner(const char *p, const char *close)
{
    int n = 0;
    while (*p && *p != '>') ++p;
    if (!*p) return;
    ++p;
    while (p[n] && !starts(p + n, close)) ++n;
    if (n) put(p, n);
}

/* returns our page, or body itself when no result is recognised */
static const char *results_page(const char *body)
{
    const char *a = tag_with(body, "result-link");
    int count = 0;
    if (!a) return body;                 /* captcha or a new layout */
    rlen = 0;
    put("<title>Nebula Search</title><style>body{background:#100b22}"
        "h2{color:#22d3ee;text-align:center}.form{text-align:center}"
        ".t a{color:#a78bfa;font-weight:bold}.s{color:#d8d4ea}"
        ".u{color:#34d399}</style><h2>Nebula Search</h2>"
        "<form class=\"form\" action=\"https://lite.duckduckgo.com/lite/\">"
        "<input type=\"text\" name=\"q\"> <input type=\"submit\" "
        "value=\"Search\"></form><br>", -1);
    while (a && count < 20 && rlen < RES_MAX - 2048) {
        const char *next = tag_with(a + 1, "result-link"), *s;
        char href[512];
        attr_copy(a + 1, "href", href, sizeof(href));
        put("<p class=\"t\"><a href=\"", -1);
        put(href, -1);
        put("\">", -1);
        inner(a, "</a>");
        put("</a></p>", -1);
        s = tag_with(a + 1, "result-snippet");
        if (s && (!next || s < next)) {
            put("<p class=\"s\">", -1);
            inner(s, "</td>");
            put("</p>", -1);
        }
        s = tag_with(a + 1, "link-text");
        if (s && (!next || s < next)) {
            put("<p class=\"u\">", -1);
            inner(s, "</span>");
            put("</p>", -1);
        }
        put("<br>", -1);
        a = next;
        ++count;
    }
    return res;
}

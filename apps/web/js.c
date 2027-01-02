/* JavaScript for the web viewer (QuickJS). There is no DOM tree: the page is
 * one HTML string. Elements are named by their id (one is added to elements
 * found by querySelector that have none) and read or rewritten in place. */
#include <string.h>
#include <stdio.h>
#include "../../third_party/quickjs/quickjs.h"
#include "js.h"
#include "web.h"
#include "dom.h"

extern unsigned int pit_get_ticks(void);

extern void *krealloc(void *ptr, unsigned int size);
extern void kfree(void *ptr);
extern void serial_write_line(const char *s);

#define OUT_MAX   524288
#define HEAP_MAX  (8u * 1024u * 1024u)   /* the kernel heap is 16 MB */
#define TIME_MAX  300u                   /* PIT ticks: 3 s per page */
#define HDR       16u                    /* keeps 16 byte alignment */

/* JS recurses in C (parser, JSON, regexp), too deep for the 64 KB boot stack */
#define STACK_MAX (512u * 1024u)          /* QuickJS frames are big */
static unsigned char js_stack[STACK_MAX] __attribute__((aligned(16)));
extern void js_on_stack(void (*fn)(void *), void *arg, void *stack_top);

#define ID_MAX     64
#define LISTEN_MAX 128

static char out[OUT_MAX];
static unsigned int out_len, used, deadline;
static unsigned long out_version;  /* changes whenever out[] does */
static JSRuntime *rt;
static JSContext *ctx;
static char listening[LISTEN_MAX][ID_MAX];   /* ids with a click handler set from JS */
static unsigned int next_id;

#define TIMER_MAX 16
static struct { int id; unsigned int due, every; } timers[TIMER_MAX];
static int next_timer, dirty;                /* dirty: the page text changed */

static void emit(const char *s, unsigned int n)
{
    ++out_version;
    while (n-- && out_len < OUT_MAX - 1u)
        out[out_len++] = *s++;
}
static void emit_str(const char *s) { emit(s, strlen(s)); }

static char lower(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int is_space(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }
static int tag(const char *s, const char *w)
{
    for (; *w; ++w, ++s)
        if (lower(*s) != *w)
            return 0;
    return 1;
}
static int name_end(char c) { return !c || c == '>' || c == '/' || is_space(c); }
static int script_open(const char *s) { return tag(s, "<script") && name_end(s[7]); }

const char *html_tag_end(const char *s)
{
    char quote = 0, prev = 0;
    for (; *s; ++s) {
        if (quote) {
            if (*s == quote) quote = 0;
        } else if ((*s == '"' || *s == '\'') && prev == '=') {
            quote = *s;
        } else if (*s == '>') {
            break;
        }
        if (!is_space(*s)) prev = *s;
    }
    return s;
}

/* finds attribute `name` of the tag at s: [*a, *b) is all of it, val its value */
static int attr_span(const char *s, const char *name, const char **a,
                     const char **b, const char **val, int *len)
{
    const char *end = html_tag_end(s);

    while (s < end && !is_space(*s)) ++s;
    while (s < end) {
        const char *n;
        int nlen, i;
        char quote = 0;

        while (s < end && (is_space(*s) || *s == '/')) ++s;
        for (n = s; s < end && *s != '=' && !is_space(*s) && *s != '/'; ++s) ;
        nlen = (int)(s - n);
        *a = n;
        *b = *val = s;
        *len = 0;
        while (s < end && is_space(*s)) ++s;
        if (s < end && *s == '=') {
            ++s;
            while (s < end && is_space(*s)) ++s;
            if (*s == '"' || *s == '\'') quote = *s++;
            for (*val = s; s < end && (quote ? *s != quote : !is_space(*s)); ++s) ++*len;
            if (quote && s < end) ++s;
            *b = s;
        }
        for (i = 0; i < nlen && name[i] && lower(n[i]) == lower(name[i]); ++i) ;
        if (nlen && i == nlen && !name[i])
            return 1;
    }
    return 0;
}

static void decode(const char *val, int len, char *v, int max)
{
    static const struct { const char *e; char c; } ents[] = {
        {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&#39;", '\''} };
    int i, k, n = 0;

    for (i = 0; i < len && n < max - 1; ++i) {
        for (k = 0; k < 5 && !tag(val + i, ents[k].e); ++k) ;
        if (k < 5) {
            v[n++] = ents[k].c;
            i += strlen(ents[k].e) - 1;
        } else {
            v[n++] = val[i];
        }
    }
    v[n] = '\0';
}

int html_attr(const char *s, const char *name, char *v, int max)
{
    const char *a, *b, *val;
    int len;

    v[0] = '\0';
    if (!attr_span(s, name, &a, &b, &val, &len))
        return 0;
    decode(val, len, v, max);
    return 1;
}

static unsigned int escape(const char *value, char *buf, unsigned int max)
{
    unsigned int n = 0;
    for (; *value && n < max - 8u; ++value) {
        const char *r = *value == '&' ? "&amp;" : *value == '"' ? "&quot;" :
                        *value == '<' ? "&lt;" : *value == '>' ? "&gt;" : 0;
        if (!r) buf[n++] = *value;
        else while (*r) buf[n++] = *r++;
    }
    return n;
}

/* replaces out[from, to) by n bytes of text; 0 if the page would not fit */
static int splice(char *from, char *to, const char *text, unsigned int n)
{
    unsigned int tail = out_len - (unsigned int)(to - out);
    if (n > OUT_MAX - 1u || (unsigned int)(from - out) + n + tail > OUT_MAX - 1u)
        return 0;
    memmove(from + n, to, tail + 1u);
    memcpy(from, text, n);
    out_len = (unsigned int)(from - out) + n + tail;
    dirty = 1;
    ++out_version;
    return 1;
}

/* writes name="value" into the tag at t; only text after '<' moves */
static int set_attr(char *t, const char *name, const char *value)
{
    static char buf[2048];
    const char *a, *b, *val, *e;
    unsigned int n = 0;
    int len, found;

    found = attr_span(t, name, &a, &b, &val, &len);
    if (!found) {
        for (a = t + 1; *a && *a != '>' && *a != '/' && !is_space(*a); ++a) ;
        b = a;
        buf[n++] = ' ';
    }
    for (e = name; *e && n < 64; ++e) buf[n++] = *e;
    buf[n++] = '=';
    buf[n++] = '"';
    n += escape(value, buf + n, sizeof(buf) - n);
    buf[n++] = '"';
    return splice((char *)a, (char *)b, buf, n);
}

/* the id of the element at t, giving it one if it has none */
static void ensure_id(char *t, char *id)
{
    if (html_attr(t, "id", id, ID_MAX) && id[0])
        return;
    snprintf(id, ID_MAX, "_nb%u", ++next_id);
    set_attr(t, "id", id);
}

/* the opening tag with this id, skipping comments and <style>/<title> text */
static char *find_id(const char *id)
{
    const char *s = out;
    char v[ID_MAX];

    while (*s) {
        if (*s != '<') { ++s; continue; }
        if (tag(s, "<!--")) {
            for (s += 4; *s && !tag(s, "-->"); ++s) ;
        } else if (tag(s, "<style") || tag(s, "<title")) {
            const char *close = tag(s, "<style") ? "</style" : "</title";
            for (++s; *s && !tag(s, close); ++s) ;
        } else if (s[1] == '/') {
            ++s;
        } else {
            if (html_attr(s, "id", v, sizeof(v)) && !strcmp(v, id))
                return (char *)s;
            s = html_tag_end(s);
        }
    }
    return 0;
}

/* the content of the element with this id: [*from, *to) inside out[] */
static int inner_at(char *t, char **from, char **to)
{
    char *s, name[16];
    int n = 0, depth = 1, implied;

    if (!t)
        return 0;
    while (n < 15 && !name_end(t[n + 1])) { name[n] = lower(t[n + 1]); ++n; }
    name[n] = '\0';
    s = (char *)html_tag_end(t);
    if (*s) ++s;
    *from = *to = s;
    if (!strcmp(name, "br") || !strcmp(name, "img") || !strcmp(name, "input"))
        return 1;                         /* no content, no closing tag */
    implied = !strcmp(name, "p") || !strcmp(name, "li");
    for (; *s; ++s) {
        if (*s != '<')
            continue;
        /* </p> and </li> may be left out: the next one or the parent ends it */
        if (implied && ((tag(s + 1, name) && name_end(s[1 + n])) ||
                        tag(s, "</ul") || tag(s, "</ol") || tag(s, "</div") ||
                        tag(s, "</body")))
            break;
        if (s[1] == '/' && tag(s + 2, name) && name_end(s[2 + n])) {
            if (!--depth)
                break;
        } else if (tag(s + 1, name) && name_end(s[1 + n])) {
            ++depth;
        }
    }
    *to = s;
    return 1;
}

/* ---- querySelector: tag #id .class [attr=value], "a b", "a > b", "a, b" ---- */
#define PARTS_MAX 6
#define DEPTH_MAX 64
#define FOUND_MAX 64

struct part { const char *s; int len; char child; };

static int word_char(char c)
{
    return (lower(c) >= 'a' && lower(c) <= 'z') || (c >= '0' && c <= '9') ||
           c == '-' || c == '_';
}

/* does tag t match one compound selector?  With t == 0 only checks syntax.
 * Returns 1 yes, 0 no, -1 unsupported. */
static int compound(const char *t, const char *s, int len)
{
    const char *end = s + len;
    int ok = 1;

    while (s < end) {
        char kind = *s, name[ID_MAX], want[ID_MAX], have[256];
        int n = 0, has_value = 0;

        if (kind == '*') { ++s; continue; }
        if (kind == '#' || kind == '.' || kind == '[') ++s;
        while (s < end && word_char(*s) && n < ID_MAX - 1) name[n++] = *s++;
        name[n] = '\0';
        if (!n)
            return -1;
        if (kind == '[') {
            if (s < end && *s == '=') {
                char quote = 0;
                int m = 0;
                has_value = 1;
                if (++s < end && (*s == '"' || *s == '\'')) quote = *s++;
                while (s < end && *s != (quote ? quote : ']') && m < ID_MAX - 1)
                    want[m++] = *s++;
                want[m] = '\0';
                if (quote && s < end) ++s;
            }
            if (s >= end || *s != ']')
                return -1;
            ++s;
        }
        if (!t)
            continue;
        if (kind == '#') {
            ok &= html_attr(t, "id", have, sizeof(have)) && !strcmp(have, name);
        } else if (kind == '[') {
            ok &= html_attr(t, name, have, sizeof(have)) &&
                  (!has_value || !strcmp(have, want));
        } else if (kind == '.') {
            const char *c = have;
            int found = 0;
            html_attr(t, "class", have, sizeof(have));
            while (*c) {
                if (!is_space(*c) && (c == have || is_space(c[-1])) &&
                    !strncmp(c, name, n) && (!c[n] || is_space(c[n])))
                    found = 1;
                ++c;
            }
            ok &= found;
        } else {
            int i;
            for (i = 0; i < n && lower(t[1 + i]) == lower(name[i]); ++i) ;
            ok &= i == n && name_end(t[1 + n]);
        }
    }
    return ok;
}

/* splits one selector (up to a comma) into parts; their number, or -1 */
static int parse_selector(const char **sel, struct part *parts)
{
    const char *s = *sel;
    int n = 0;
    char child = 0;

    for (;;) {
        const char *start;
        char quote = 0;
        int square = 0;

        while (is_space(*s)) ++s;
        if (*s == '>' && n && !child) { child = 1; ++s; continue; }
        if (!*s || *s == ',')
            break;
        for (start = s; *s; ++s) {
            if (quote) { if (*s == quote) quote = 0; }
            else if (square && (*s == '"' || *s == '\'')) quote = *s;
            else if (*s == '[') square = 1;
            else if (*s == ']') square = 0;
            else if (!square && (is_space(*s) || *s == ',' || *s == '>')) break;
        }
        if (n == PARTS_MAX || compound(0, start, (int)(s - start)) < 0)
            return -1;
        parts[n].s = start;
        parts[n].len = (int)(s - start);
        parts[n++].child = child;
        child = 0;
    }
    if (!n || child)
        return -1;
    *sel = *s == ',' ? s + 1 : s;
    return n;
}

static int match(const struct part *p, int i, char *const *stack, int d)
{
    if (compound(stack[d], p[i].s, p[i].len) != 1)
        return 0;
    if (!i)
        return 1;
    if (p[i].child)
        return d > 0 && match(p, i - 1, stack, d - 1);
    while (d-- > 0)
        if (match(p, i - 1, stack, d))
            return 1;
    return 0;
}

static int matches(const char *sel, char *const *stack, int d)
{
    struct part parts[PARTS_MAX];
    do {
        int n = parse_selector(&sel, parts);
        if (n < 0)
            return 0;
        if (match(parts, n - 1, stack, d))
            return 1;
    } while (*sel);
    return 0;
}

static int same_name(const char *a, const char *b)
{
    while (!name_end(*a) && lower(*a) == lower(*b)) { ++a; ++b; }
    return name_end(*a) && name_end(*b);
}

static int is_void(const char *t)
{
    static const char *const names[] = { "br", "img", "input", "hr", "meta", "link" };
    int i;
    for (i = 0; i < 6; ++i)
        if (same_name(t + 1, names[i]))
            return 1;
    return 0;
}

/* collects the tags of [from, to) that match; returns how many */
static int query(const char *sel, const char *from, const char *to,
                 char **found, int max)
{
    char *s = out, *stack[DEPTH_MAX];
    int depth = 0, n = 0;

    while (*s && s < to && n < max) {
        if (*s != '<') { ++s; continue; }
        if (tag(s, "<!--")) {
            for (s += 4; *s && !tag(s, "-->"); ++s) ;
        } else if (tag(s, "<style") || tag(s, "<title")) {
            const char *close = tag(s, "<style") ? "</style" : "</title";
            for (++s; *s && !tag(s, close); ++s) ;
        } else if (s[1] == '/') {
            int d = depth;
            while (d > 0 && !same_name(stack[d - 1] + 1, s + 2)) --d;
            if (d > 0) depth = d - 1;
            ++s;
        } else if (word_char(s[1])) {
            char *end = (char *)html_tag_end(s);
            if (depth && (same_name(s + 1, "p") || same_name(s + 1, "li")) &&
                same_name(stack[depth - 1] + 1, s + 1))
                --depth;                   /* <p> and <li> close the previous one */
            if (depth < DEPTH_MAX) {
                stack[depth] = s;
                if (s >= from && matches(sel, stack, depth))
                    found[n++] = s;
                if (!is_void(s) && end > s && end[-1] != '/')
                    ++depth;
            }
            s = end;
        } else {
            ++s;
        }
    }
    return n;
}

/* The element table: one row per element of the page, rebuilt on demand
 * because scripts move the text around. */
#define NODES_MAX 2048
static struct { unsigned int start; short parent; } nodes[NODES_MAX];
static int nnodes;

static int node_char(char c)
{
    c |= 32;
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}
static int node_same(const char *a, const char *b)
{
    while (node_char(*a) && (*a | 32) == (*b | 32)) { ++a; ++b; }
    return !node_char(*a) && !node_char(*b);
}
static int node_void(const char *n)
{
    static const char *const v[] = { "br", "hr", "img", "input", "meta", "link" };
    int i;
    for (i = 0; i < 6; ++i)
        if (node_same(n, v[i])) return 1;
    return 0;
}
static void build_nodes(void)
{
    const char *s = out;
    int cur = -1, i;

    nnodes = 0;
    while (*s) {
        if (*s != '<') { ++s; continue; }
        if (s[1] == '/') {                      /* close the nearest match */
            for (i = cur; i >= 0; i = nodes[i].parent)
                if (node_same(out + nodes[i].start + 1, s + 2)) {
                    cur = nodes[i].parent;
                    break;
                }
        } else if (node_char(s[1]) && nnodes < NODES_MAX) {
            nodes[nnodes].start = (unsigned int)(s - out);
            nodes[nnodes].parent = (short)cur;
            if (!node_void(s + 1)) cur = nnodes;
            ++nnodes;
        }
        s = html_tag_end(s);
        if (*s) ++s;
    }
}
/* parent(id): the id of the enclosing element, or undefined */
static JSValue js_parent(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    const char *arg = JS_ToCString(c, argv[0]);
    if (!arg) return JS_EXCEPTION;
    char *t = find_id(arg);
    JS_FreeCString(c, arg);
    char id[ID_MAX];
    int i;

    if (!t) return JS_UNDEFINED;
    build_nodes();
    for (i = 0; i < nnodes; ++i)
        if (out + nodes[i].start == t) break;
    if (i == nnodes || nodes[i].parent < 0) return JS_UNDEFINED;
    ensure_id(out + nodes[nodes[i].parent].start, id);
    return JS_NewString(c, id);
}

static int inner(const char *id, char **from, char **to)
{
    if (!strcmp(id, "__page")) {         /* a page without a <body> tag */
        *from = out;
        *to = out + out_len;
        return 1;
    }
    return inner_at(find_id(id), from, to);
}

static int is_element(const char *t, const char *name)
{
    int n = strlen(name);
    return t[0] == '<' && tag(t + 1, name) && name_end(t[1 + n]);
}

/* the value of a form field: <textarea> keeps it as its content */
void js_field(const char *t, char *v, int max)
{
    char *from, *to;
    if (!is_element(t, "textarea")) {
        html_attr(t, "value", v, max);
        return;
    }
    v[0] = '\0';
    if (inner_at((char *)t, &from, &to)) {
        if (from < to && *from == '\n') ++from;
        decode(from, (int)(to - from), v, max);
    }
}

void js_set_field(const char *t, const char *value)
{
    static char buf[6144];
    char *from, *to;
    if (!ctx)
        return;
    if (!is_element(t, "textarea"))
        set_attr((char *)t, "value", value);
    else if (inner_at((char *)t, &from, &to))
        splice(from, to, buf, escape(value, buf, sizeof(buf)));
}

/* the <form> around t, or 0 */
const char *js_form_of(const char *t)
{
    const char *s, *form = 0;
    for (s = out; ctx && *s && s < t; ++s) {
        if (*s != '<')
            continue;
        if (tag(s, "<!--")) {
            while (s[1] && !tag(s, "-->")) ++s;
        } else if (is_element(s, "form")) {
            form = s;
        } else if (tag(s, "</form")) {
            form = 0;
        }
    }
    return form;
}

const char *js_find(const char *id) { return ctx ? find_id(id) : 0; }

static int listening_to(const char *id)
{
    int i;
    for (i = 0; i < LISTEN_MAX; ++i)
        if (listening[i][0] && !strcmp(listening[i], id))
            return i;
    return -1;
}

int js_clickable(const char *t)
{
    char v[ID_MAX];
    if (!ctx)
        return 0;
    if (tag(t, "<button") || html_attr(t, "onclick", v, sizeof(v)))
        return 1;
    return html_attr(t, "id", v, sizeof(v)) && listening_to(v) >= 0;
}

static int timed_out;

/* allocator with a per page limit; the size sits in front of each block.
 * QuickJS decides when to collect cycles from s->malloc_size. */
static void *heap_realloc(JSMallocState *s, void *ptr, size_t size)
{
    char *base = ptr ? (char *)ptr - HDR : 0;
    unsigned int old = base ? *(unsigned int *)base : 0;
    if (!size) {
        if (base) {
            used -= old;
            s->malloc_size -= old;
            s->malloc_count--;
            kfree(base);
        }
        return 0;
    }
    if (size > HEAP_MAX || used - old + size > HEAP_MAX)
        return 0;
    base = krealloc(base, size + HDR);
    if (!base)
        return 0;
    *(unsigned int *)base = size;
    used = used - old + size;
    s->malloc_size = s->malloc_size - old + size;
    if (!ptr) s->malloc_count++;
    return base + HDR;
}
static void *heap_alloc(JSMallocState *s, size_t size) { return heap_realloc(s, 0, size ? size : 1); }
static void heap_free(JSMallocState *s, void *ptr) { heap_realloc(s, ptr, 0); }
static size_t heap_usable(const void *ptr)
{
    return ptr ? *(const unsigned int *)((const char *)ptr - HDR) : 0;
}

static void run(const char *src, unsigned int len);

/* JS_Eval wants a NUL after the source */
static void run_copy(const char *src, unsigned int len)
{
    char *copy = js_malloc(ctx, len + 1);
    if (!copy) {
        serial_write_line("[js] script too large");
        return;
    }
    memcpy(copy, src, len);
    copy[len] = '\0';
    run(copy, len);
    js_free(ctx, copy);
}

/* the arguments of document.write / console.log joined by spaces */
static void join_args(JSContext *c, int argc, JSValueConst *argv,
                      void (*sink)(const char *))
{
    int i;
    for (i = 0; i < argc; ++i) {
        const char *s = JS_ToCString(c, argv[i]);
        if (!s) {
            JS_FreeValue(c, JS_GetException(c));
            continue;
        }
        if (i) sink(" ");
        sink(s);
        JS_FreeCString(c, s);
    }
}
static char line[512];
static void to_line(const char *s)
{
    size_t n = strlen(line), k = strlen(s);
    if (k > sizeof(line) - 1 - n) k = sizeof(line) - 1 - n;
    memcpy(line + n, s, k);
    line[n + k] = '\0';
}
static JSValue js_write(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    join_args(c, argc, argv, emit_str);
    return JS_UNDEFINED;
}
static JSValue js_log(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    line[0] = '\0';
    join_args(c, argc, argv, to_line);
    serial_write_line(line);
    return JS_UNDEFINED;
}

/* the C string of argument i, freed by DONE */
#define STR(var, i) \
    const char *var = JS_ToCString(c, argv[i]); \
    if (!var) return JS_EXCEPTION
#define DONE(var) JS_FreeCString(c, var)
#define NATIVE(name) static JSValue name(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)

/* the whole element at t: [t, *end) */
static int outer_at(char *t, char **end)
{
    char *from, *to;
    if (!inner_at(t, &from, &to))
        return 0;
    if (is_void(t))
        to = from;
    else if (*to && to[1] == '/') {       /* its own closing tag, not the parent's */
        const char *a = t + 1, *b = to + 2;
        while (!name_end(*a) && lower(*a) == lower(*b)) { ++a; ++b; }
        if (name_end(*a) && name_end(*b)) {
            to = (char *)html_tag_end(to);
            if (*to) ++to;
        }
    }
    *end = to;
    return 1;
}
/* take(id): removes the element from the page and returns its HTML */
/* kids(id): the ids of the element's child elements */
NATIVE(js_kids)
{
    static unsigned short child[256];
    char *t, id[ID_MAX];
    int i, me, n = 0;
    STR(key, 0);
    t = !strcmp(key, "__page") ? 0 : find_id(key);
    DONE(key);
    JSValue a = JS_NewArray(c);
    if (!t)
        return a;
    build_nodes();
    for (me = 0; me < nnodes && out + nodes[me].start != t; ++me) ;
    for (i = me + 1; i < nnodes && n < 256; ++i)
        if (nodes[i].parent == me)
            child[n++] = (unsigned short)i;
    /* last first: adding an id only moves the text after it */
    while (n--) {
        unsigned int at = nodes[child[n]].start;
        ensure_id(out + at, id);
        JS_SetPropertyUint32(c, a, n, JS_NewString(c, id));
    }
    return a;
}
NATIVE(js_tagname)
{
    char *t, name[16];
    int n = 0;
    STR(id, 0);
    t = find_id(id);
    DONE(id);
    if (!t)
        return JS_UNDEFINED;
    while (n < 15 && !name_end(t[n + 1])) { name[n] = t[n + 1]; ++n; }
    return JS_NewStringLen(c, name, n);
}

NATIVE(js_has)
{
    STR(id, 0);
    int r = find_id(id) != 0;
    DONE(id);
    return JS_NewBool(c, r);
}
NATIVE(js_get)
{
    char *from, *to;
    STR(id, 0);
    int r = inner(id, &from, &to);
    DONE(id);
    return r ? JS_NewStringLen(c, from, to - from) : JS_UNDEFINED;
}
/* query(selector, scope id or null) -> array of element ids */
static JSValue run_query(JSContext *c, const char *sel, const char *scope)
{
    const char *check = sel;
    char *found[FOUND_MAX], *from = out, *to = out + out_len, id[ID_MAX];
    struct part parts[PARTS_MAX];
    int n, i;

    do {
        if (parse_selector(&check, parts) < 0)
            return JS_ThrowSyntaxError(c, "unsupported selector: %s", sel);
    } while (*check);
    if (scope && !inner(scope, &from, &to))
        from = to = out;
    n = query(sel, from, to, found, FOUND_MAX);
    /* last first: adding an id only moves the text after it */
    JSValue a = JS_NewArray(c);
    for (i = n - 1; i >= 0; --i) {
        ensure_id(found[i], id);
        JS_SetPropertyUint32(c, a, i, JS_NewString(c, id));
    }
    return a;
}
NATIVE(js_listen)
{
    STR(id, 0);
    int on = JS_ToBool(c, argv[1]), i = listening_to(id), full = 0;

    if (i >= 0 && !on)
        listening[i][0] = '\0';
    if (i < 0 && on && strlen(id) < ID_MAX) {
        for (i = 0; i < LISTEN_MAX && listening[i][0]; ++i) ;
        if (i < LISTEN_MAX) memcpy(listening[i], id, strlen(id) + 1);
        else full = 1;
    }
    DONE(id);
    return full ? JS_ThrowRangeError(c, "too many click handlers") : JS_UNDEFINED;
}
NATIVE(js_getvalue)
{
    static char v[4096];
    STR(id, 0);
    char *t = find_id(id);
    DONE(id);
    if (!t)
        return JS_UNDEFINED;
    js_field(t, v, sizeof(v));
    return JS_NewString(c, v);
}
NATIVE(js_setvalue)
{
    STR(id, 0);
    STR(value, 1);
    char *t = find_id(id);
    if (t)
        js_set_field(t, value);
    DONE(id);
    DONE(value);
    return JS_UNDEFINED;
}
/* timer(ms, repeats) -> id */
NATIVE(js_timer)
{
    double ms;
    int repeats = JS_ToBool(c, argv[1]), i;
    unsigned int ticks;

    if (JS_ToFloat64(c, &ms, argv[0]))
        return JS_EXCEPTION;

    if (!(ms > 0)) ms = 0;
    if (ms > 3600000) ms = 3600000;
    ticks = ((unsigned int)ms + 9u) / 10u;       /* the PIT ticks at 100 Hz */
    if (ticks < (repeats ? 5u : 1u)) ticks = repeats ? 5u : 1u;
    for (i = 0; i < TIMER_MAX; ++i)
        if (!timers[i].id) {
            timers[i].id = ++next_timer;
            timers[i].due = pit_get_ticks() + ticks;
            timers[i].every = repeats ? ticks : 0;
            return JS_NewInt32(c, next_timer);
        }
    return JS_ThrowRangeError(c, "too many timers");
}
NATIVE(js_untimer)
{
    int id, i;

    if (JS_ToInt32(c, &id, argv[0]))
        return JS_EXCEPTION;
    for (i = 0; i < TIMER_MAX; ++i)
        if (timers[i].id == id)
            timers[i].id = 0;
    return JS_UNDEFINED;
}

/* the part of the DOM that is easier to write in JavaScript */
static const char prelude[] =
    "(function(g, has, get, set, listen, getattr, setattr, query,"
    "          getvalue, setvalue, timer, untimer, parent,"
    "          take, insert, kids, tagname) {"
    "  var handlers = Object.create(null);"
    "  function El(key) { this.key = key; }"
    "  var P = El.prototype;"
    "  function prop(name, g2, s2) {"
    "    Object.defineProperty(P, name, { get: g2, set: s2 });"
    "  }"
    "  var cache = Object.create(null);"
    "  function wrap(key) { return cache[key] || (cache[key] = new El(key)); }"
    "  function attribute(name, attr) {"
    "    prop(name, function() { var v = getattr(this.key, attr);"
    "                            return v === undefined ? '' : v; },"
    "         function(v) { setattr(this.key, attr, String(v)); });"
    "  }"
    "  prop('parentElement', function() {"
    "    var k = parent(this.key); return k === undefined ? null : wrap(k); });"
    "  prop('style', function() {"
    "    var key = this.key, s = {};"
    "    ['display', 'color'].forEach(function(n) {"
    "      var re = new RegExp('(^|;)\\\\s*' + n + '\\\\s*:\\\\s*([^;]*)', 'i');"
    "      Object.defineProperty(s, n, {"
    "        get: function() { var m = re.exec(getattr(key, 'style') || '');"
    "                          return m ? m[2] : ''; },"
    "        set: function(v) {"
    "          var rest = (getattr(key, 'style') || '').replace(re, '');"
    "          setattr(key, 'style', (v ? n + ':' + v + ';' : '') + rest); } });"
    "    });"
    "    return s; });"
    "  prop('value', function() { return getvalue(this.key); },"
    "       function(v) { setvalue(this.key, String(v)); });"
    "  attribute('className', 'class');"
    "  prop('id', function() { return /^_nb/.test(this.key) ? '' : this.key; },"
    "       function(v) { setattr(this.key, 'id', String(v)); });"
    "  prop('innerHTML', function() { return get(this.key); },"
    "       function(v) { set(this.key, String(v)); });"
    "  prop('textContent', function() {"
    "         var t = __dom.getText(this.key); if (t !== undefined) return t;"
    "         return get(this.key).replace(/<[^>]*>/g, '').replace(/&lt;/g, '<')"
    "                .replace(/&gt;/g, '>').replace(/&amp;/g, '&'); },"
    "       function(v) { if (__dom.setText(this.key, String(v))) return;"
    "                set(this.key, String(v).replace(/&/g, '&amp;')"
    "                .replace(/</g, '&lt;').replace(/>/g, '&gt;')); });"
    "  function event(type) {"
    "    prop('on' + type,"
    "         function() { var h = handlers[this.key]; return h && h[type] || null; },"
    "         function(f) {"
    "           var h = handlers[this.key] || (handlers[this.key] = {});"
    "           h[type] = typeof f === 'function' ? f : null;"
    "           if (type === 'click') listen(this.key, !!h[type]); });"
    "  }"
    "  event('click'); event('input'); event('change'); event('submit');"
    "  event('keydown'); event('keyup');"
    "  P.addEventListener = function(type, f) {"
    "    if (type === 'click' || type === 'input' || type === 'change' || type === 'submit'"
    "        || type === 'keydown' || type === 'keyup')"
    "      this['on' + type] = f; };"
    "  P.getAttribute = function(n) {"
    "    var v = getattr(this.key, String(n)); return v === undefined ? null : v; };"
    "  P.setAttribute = function(n, v) { setattr(this.key, String(n), String(v)); };"
    "  P.querySelectorAll = function(s) { return query(String(s), this.key).map(wrap); };"
    "  P.querySelector = function(s) { return this.querySelectorAll(s)[0] || null; };"
    /* ---- elements made, moved and removed by scripts ---- */
    "  var made = Object.create(null), nmade = 0;\n"
    "  var VOID = /^(br|hr|img|input|meta|link)$/;\n"
    "  var native = { get: get, set: set, getattr: getattr, setattr: setattr,\n"
    "                 getvalue: getvalue, setvalue: setvalue, parent: parent };\n"
    "  function esc(s) {\n"
    "    return String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;')\n"
    "                    .replace(/>/g, '&gt;').replace(/\"/g, '&quot;'); }\n"
    "  function unesc(s) {\n"
    "    return s.replace(/&lt;/g, '<').replace(/&gt;/g, '>')\n"
    "            .replace(/&quot;/g, '\"').replace(/&amp;/g, '&'); }\n"
    "  function html(key) {\n"
    "    var r = made[key];\n"
    "    if (r.raw !== undefined) return r.raw;\n"
    "    var s = '<' + r.tag + ' id=\"' + esc(key) + '\"';\n"
    "    for (var n in r.attrs) s += ' ' + n + '=\"' + esc(r.attrs[n]) + '\"';\n"
    "    if (VOID.test(r.tag)) return s + '>';\n"
    "    return s + '>' + get(key) + '</' + r.tag + '>';\n"
    "  }\n"
    "  get = function(key) {\n"
    "    var r = made[key];\n"
    "    if (!r) return native.get(key);\n"
    "    return (r.parts || []).map(function(p) {\n"
    "      return typeof p === 'string' ? p : html(p.k); }).join('');\n"
    "  };\n"
    "  set = function(key, v) {\n"
    "    var r = made[key];\n"
    "    if (!r) return native.set(key, v);\n"
    "    (r.parts || []).forEach(function(p) {\n"
    "      if (typeof p !== 'string') made[p.k].parent = null; });\n"
    "    r.parts = [String(v)];\n"
    "  };\n"
    "  getattr = function(key, n) {\n"
    "    var r = made[key];\n"
    "    if (!r) return native.getattr(key, n);\n"
    "    return r.attrs && r.attrs[n.toLowerCase()];\n"
    "  };\n"
    "  setattr = function(key, n, v) {\n"
    "    if (String(n).toLowerCase() === 'id') return rename(key, String(v));\n"
    "    var r = made[key];\n"
    "    if (!r) return native.setattr(key, n, v);\n"
    "    if (!/^[A-Za-z_][\\w-]*$/.test(n)) throw new TypeError('bad attribute name');\n"
    "    if (r.attrs) r.attrs[n.toLowerCase()] = String(v);\n"
    "  };\n"
    "  getvalue = function(key) {\n"
    "    var r = made[key];\n"
    "    if (!r) return native.getvalue(key);\n"
    "    if (r.tag === 'textarea') return unesc(get(key));\n"
    "    return (r.attrs && r.attrs.value) || '';\n"
    "  };\n"
    "  setvalue = function(key, v) {\n"
    "    var r = made[key];\n"
    "    if (!r) return native.setvalue(key, v);\n"
    "    if (r.tag === 'textarea') set(key, esc(v));\n"
    "    else if (r.attrs) r.attrs.value = v;\n"
    "  };\n"
    "  parent = function(key) {\n"
    "    var r = made[key];\n"
    "    if (!r) return native.parent(key);\n"
    "    return r.parent === null ? undefined : r.parent;\n"
    "  };\n"
    "  function rename(key, id) {\n"
    "    var el = wrap(key), r = made[key], h = handlers[key];\n"
    "    if (!id || id === key) return;\n"
    "    if (!r) native.setattr(key, 'id', id);\n"
    "    else {\n"
    "      made[id] = r; delete made[key];\n"
    "      (r.parts || []).forEach(function(p) {\n"
    "        if (typeof p !== 'string') made[p.k].parent = id; });\n"
    "      if (r.parent !== null && made[r.parent])\n"
    "        made[r.parent].parts.forEach(function(p) { if (p.k === key) p.k = id; });\n"
    "    }\n"
    "    delete cache[key]; cache[id] = el; el.key = id;\n"
    "    if (h) {\n"
    "      handlers[id] = h; delete handlers[key];\n"
    "      if (h.click) { listen(key, false); listen(id, true); }\n"
    "    }\n"
    "  }\n"
    "  function detach(key) {\n"
    "    var r = made[key];\n"
    "    if (!r) {\n"
    "      var s = take(key);\n"
    "      if (s !== undefined) made[key] = { raw: s, parent: null };\n"
    "    } else if (r.parent !== null) {\n"
    "      var p = made[r.parent];\n"
    "      if (p) p.parts = p.parts.filter(function(x) { return x.k !== key; });\n"
    "      r.parent = null;\n"
    "    }\n"
    "  }\n"
    "  function forget(key) {\n"
    "    var r = made[key];\n"
    "    if (!r) return;\n"
    "    (r.parts || []).forEach(function(p) { if (typeof p !== 'string') forget(p.k); });\n"
    "    delete made[key];\n"
    "  }\n"
    "  function place(node, at, where) {\n"
    "    var isEl = node instanceof El, s;\n"
    "    if (isEl) {\n"
    "      for (var a = at; a !== undefined; a = made[a] ? parent(a) : undefined)\n"
    "        if (a === node.key) throw new Error('cannot put an element inside itself');\n"
    "      if (where === 2 && at === node.key) return node;\n"
    "      detach(node.key);\n"
    "    }\n"
    "    var into = where === 2 ? (made[at] ? made[at].parent : null) : at;\n"
    "    if (into !== null && made[into]) {\n"
    "      var parts = made[into].parts;\n"
    "      if (!parts) return node;\n"
    "      var item = isEl ? { k: node.key } : esc(node.data);\n"
    "      var i = where === 1 ? 0 : parts.length;\n"
    "      if (where === 2)\n"
    "        for (i = 0; i < parts.length && parts[i].k !== at; ++i) ;\n"
    "      parts.splice(i, 0, item);\n"
    "      if (isEl) made[node.key].parent = into;\n"
    "    } else {\n"
    "      s = isEl ? (made[node.key] ? html(node.key) : '') : esc(node.data);\n"
    "      if (insert(at, s, where) && isEl) forget(node.key);\n"
    "    }\n"
    "    return node;\n"
    "  }\n"
    "  function Text(data) { this.data = String(data); }\n"
    "  ['textContent', 'nodeValue'].forEach(function(n) {\n"
    "    Object.defineProperty(Text.prototype, n, {\n"
    "      get: function() { return this.data; },\n"
    "      set: function(v) { this.data = String(v); } }); });\n"
    "  function node(x) { return x instanceof El || x instanceof Text ? x : new Text(x); }\n"
    "  P.appendChild = function(c) { return place(c, this.key, 0); };\n"
    "  P.append = function() {\n"
    "    for (var i = 0; i < arguments.length; ++i) place(node(arguments[i]), this.key, 0); };\n"
    "  P.prepend = function() {\n"
    "    for (var i = arguments.length - 1; i >= 0; --i)\n"
    "      place(node(arguments[i]), this.key, 1); };\n"
    "  P.insertBefore = function(c, ref) {\n"
    "    return ref ? place(c, ref.key, 2) : place(c, this.key, 0); };\n"
    "  P.remove = function() { detach(this.key); };\n"
    "  P.removeChild = function(c) { detach(c.key); return c; };\n"
    "  prop('children', function() {\n"
    "    var r = made[this.key];\n"
    "    if (!r) return kids(this.key).map(wrap);\n"
    "    return (r.parts || []).filter(function(p) { return typeof p !== 'string'; })\n"
    "                          .map(function(p) { return wrap(p.k); });\n"
    "  });\n"
    "  prop('firstElementChild', function() { return this.children[0] || null; });\n"
    "  prop('tagName', function() {\n"
    "    var r = made[this.key], t = r ? r.tag : this.key === '__page' ? 'body' : tagname(this.key);\n"
    "    return t ? t.toUpperCase() : ''; });\n"
    "  prop('classList', function() {\n"
    "    var el = this;\n"
    "    function list() { return el.className.split(/\\s+/).filter(Boolean); }\n"
    "    function save(a) { el.className = a.join(' '); }\n"
    "    var c = {\n"
    "      contains: function(n) { return list().indexOf(String(n)) >= 0; },\n"
    "      add: function() {\n"
    "        var a = list();\n"
    "        for (var i = 0; i < arguments.length; ++i)\n"
    "          if (a.indexOf(String(arguments[i])) < 0) a.push(String(arguments[i]));\n"
    "        save(a); },\n"
    "      remove: function() {\n"
    "        var drop = Array.prototype.map.call(arguments, String);\n"
    "        save(list().filter(function(n) { return drop.indexOf(n) < 0; })); },\n"
    "      toggle: function(n, force) {\n"
    "        var on = force === undefined ? !c.contains(n) : !!force;\n"
    "        if (on) c.add(n); else c.remove(n);\n"
    "        return on; } };\n"
    "    return c; });\n"
    "  document.createElement = function(tag) {\n"
    "    tag = String(tag).toLowerCase();\n"
    "    if (!/^[a-z][a-z0-9-]*$/.test(tag)) throw new Error('bad tag name');\n"
    "    var key = '_nbc' + (++nmade);\n"
    "    made[key] = { tag: tag, attrs: {}, parts: [], parent: null };\n"
    "    return wrap(key);\n"
    "  };\n"
    "  function noIds(s) { return String(s).replace(/ id=\"_nb\\w*\"/g, ''); }\n"
    "  function siblings(el) { var p = el.parentElement; return p ? p.children : []; }\n"
    "  P.hasAttribute = function(n) { return this.getAttribute(n) !== null; };\n"
    "  P.removeAttribute = function(n) {\n"
    "    var r = made[this.key]; n = String(n).toLowerCase();\n"
    "    if (n === 'id') return;\n"
    "    if (r) { if (r.attrs) delete r.attrs[n]; } else __dom.removeAttr(this.key, n);\n"
    "  };\n"
    "  prop('parentNode', function() { return this.parentElement; });\n"
    "  prop('firstChild', function() { return this.children[0] || null; });\n"
    "  prop('nextElementSibling', function() {\n"
    "    var a = siblings(this), i = a.indexOf(this); return i >= 0 && a[i + 1] || null; });\n"
    "  prop('nextSibling', function() { return this.nextElementSibling; });\n"
    "  P.matches = function(s) { return document.querySelectorAll(s).indexOf(this) >= 0; };\n"
    "  P.closest = function(s) {\n"
    "    var all = document.querySelectorAll(s);\n"
    "    for (var e = this; e; e = e.parentElement) if (all.indexOf(e) >= 0) return e;\n"
    "    return null;\n"
    "  };\n"
    "  P.replaceWith = function(n) {\n"
    "    var p = this.parentElement;\n"
    "    if (!p || n === this) return;\n"
    "    p.insertBefore(node(n), this); this.remove();\n"
    "  };\n"
    "  P.replaceChild = function(n, old) {\n"
    "    if (n !== old) { this.insertBefore(n, old); old.remove(); } return old; };\n"
    "  prop('outerHTML', function() {\n"
    "    var r = made[this.key], s = r ? html(this.key) : __dom.outer(this.key);\n"
    "    return s === undefined ? '' : noIds(s); });\n"
    "  P.cloneNode = function(deep) {\n"
    "    var el = document.createElement(this.tagName.toLowerCase()), r = made[el.key];\n"
    "    var s = this.outerHTML, open = /^<[^\\s\\/>]+((?:\"[^\"]*\"|'[^']*'|[^'\">])*)>/.exec(s);\n"
    "    var re = /([^\\s=\\/]+)(?:\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)'|([^\\s>]+)))?/g, m;\n"
    "    while (open && (m = re.exec(open[1]))) {\n"
    "      var n = m[1].toLowerCase();\n"
    "      if (n !== 'id') r.attrs[n] = unesc(m[2] || m[3] || m[4] || '');\n"
    "    }\n"
    "    if (deep && !VOID.test(r.tag)) r.parts = [noIds(this.innerHTML)];\n"
    "    return el;\n"
    "  };\n"
    "  document.getElementsByClassName = P.getElementsByClassName = function(c) {\n"
    "    var s = String(c).trim().split(/\\s+/).join('.');\n"
    "    return s ? this.querySelectorAll('.' + s) : []; };\n"
    "  document.getElementsByTagName = P.getElementsByTagName = function(t) {\n"
    "    return this.querySelectorAll(String(t).toLowerCase()); };\n"
    "  prop('innerText', function() { return this.textContent; },\n"
    "       function(v) { this.textContent = v; });\n"
    "  var PLACES = { beforebegin: 2, afterbegin: 1, beforeend: 0, afterend: 3 };\n"
    "  P.insertAdjacentHTML = function(pos, s) {\n"
    "    var where = PLACES[String(pos).toLowerCase()], key = this.key, r = made[key];\n"
    "    if (where === undefined) throw new Error('bad position');\n"
    "    s = String(s);\n"
    "    if (!r) { insert(key, s, where); return; }\n"
    "    if (where < 2) {\n"
    "      if (r.parts) r.parts[where ? 'unshift' : 'push'](s);\n"
    "    } else if (r.parent !== null) {\n"
    "      if (!made[r.parent]) { insert(r.parent, s, 0); return; }\n"
    "      var parts = made[r.parent].parts, i = 0;\n"
    "      while (i < parts.length && parts[i].k !== key) ++i;\n"
    "      parts.splice(where === 2 ? i : i + 1, 0, s);\n"
    "    }\n"
    "  };\n"
    "  prop('dataset', function() {\n"
    "    var el = this;\n"
    "    function attr(n) {\n"
    "      return 'data-' + String(n).replace(/[A-Z]/g, function(c) { return '-' + c.toLowerCase(); }); }\n"
    "    return new Proxy({}, {\n"
    "      get: function(o, n) {\n"
    "        if (typeof n !== 'string') return undefined;\n"
    "        var v = el.getAttribute(attr(n)); return v === null ? undefined : v; },\n"
    "      set: function(o, n, v) { el.setAttribute(attr(n), v); return true; },\n"
    "      has: function(o, n) { return el.hasAttribute(attr(n)); },\n"
    "      deleteProperty: function(o, n) { el.removeAttribute(attr(n)); return true; } });\n"
    "  });\n"
    "  document.createTextNode = function(s) { return new Text(s); };\n"
    "  Object.defineProperty(document, 'body', { get: function() {\n"
    "    return wrap(query('body', null)[0] || '__page'); } });\n"
    "  g.window = g.self = g;"
    "  g.navigator = { userAgent: 'NebulaOS', language: 'en' };"
    "  g.location = { href: '', hostname: '', pathname: '/', search: '', protocol: 'https:' };"
    /* DOMContentLoaded and load, fired once all the page's scripts have run */
    "  var waiting = [];"
    "  function listen_page(who) {"
    "    who.addEventListener = function(type, f) {"
    "      if (typeof f === 'function') waiting.push({ who: who, type: type, f: f }); };"
    "    who.removeEventListener = function(type, f) {"
    "      waiting = waiting.filter(function(w) {"
    "        return w.who !== who || w.type !== type || w.f !== f; }); };"
    "  }"
    "  listen_page(g); listen_page(document);"
    "  document.cookie = ''; document.readyState = 'loading';"
    "  function call(f, who, e) {"
    "    try { f.call(who, e); } catch (x) { console.log(String(x)); } }"
    "  g.__ready = function(type, code) {"
    "    function event(target) {"
    "      return { type: type, target: target, preventDefault: function() {},"
    "               stopPropagation: function() {} }; }"
    "    var first = type === 'DOMContentLoaded';"
    "    document.readyState = first ? 'interactive' : 'complete';"
    "    (first ? [document, g] : [g]).forEach(function(who) {"
    "      waiting.filter(function(w) { return w.who === who && w.type === type; })"
    "             .forEach(function(w) { call(w.f, who, event(document)); }); });"
    "    if (!first && typeof g.onload === 'function') call(g.onload, g, event(document));"
    "    if (code !== null) call(new Function('event', code), g, event(document));"
    "  };"
    "  console.error = console.warn = console.info = console.debug = console.log;"
    "  document.getElementById = function(id) {"
    "    id = String(id); return has(id) ? wrap(id) : null; };"
    "  document.querySelectorAll = function(s) { return query(String(s), null).map(wrap); };"
    "  document.querySelector = function(s) {"
    "    return document.querySelectorAll(s)[0] || null; };"
    "  var extra = null;\n"
    "  g.__fire = function(key, type, code) {\n"
    "    var self = wrap(key), stop = false, stopNow = false;\n"
    "    var e = { type: type, target: self, currentTarget: self, bubbles: true,\n"
    "      defaultPrevented: false,\n"
    "      preventDefault: function() { this.defaultPrevented = true; },\n"
    "      stopPropagation: function() { stop = true; },\n"
    "    stopImmediatePropagation: function() { stop = stopNow = true; } };\n"
    "  if (extra) Object.assign(e, extra);\n"
    "    function run(f, who) {\n"
    "      e.currentTarget = who;\n"
    "      try { if (f.call(who, e) === false) e.defaultPrevented = true; }\n"
    "      catch (x) { console.log(String(x)); }\n"
    "    }\n"
    "    for (var el = self; el && !stop; el = el.parentElement) {\n"
    "      var h = handlers[el.key], attr = el === self ? code : el.getAttribute('on' + type);\n"
    "      if (h && h[type]) run(h[type], el);\n"
    "      else if (attr !== null && attr !== undefined) run(new Function('event', attr), el);\n"
    "    }\n"
    "    [document, g].forEach(function(who) {\n"
    "      waiting.slice().forEach(function(w) {\n"
    "        if (!stop && !stopNow && w.who === who && w.type === type) run(w.f, who); });\n"
    "    });\n"
    "    return !e.defaultPrevented;\n"
    "  };\n"
    "  var KEYS = { '\\n': ['Enter', 13], '\\r': ['Enter', 13], '\\x1b': ['Escape', 27],\n"
    "    '\\b': ['Backspace', 8], '\\t': ['Tab', 9] };\n"
    "  function heard(el, type) {\n"
    "    for (var e = el; e; e = e.parentElement)\n"
    "      if ((handlers[e.key] && handlers[e.key][type]) || e.getAttribute('on' + type) !== null)\n"
    "        return true;\n"
    "    return [document, g].some(function(who) {\n"
    "      return typeof who['on' + type] === 'function' ||\n"
    "        waiting.some(function(w) { return w.who === who && w.type === type; }); });\n"
    "  }\n"
    "  g.__key = function(id, ch) {\n"
    "    var el = id ? wrap(id) : document.body, k = KEYS[ch] || [ch, ch.toUpperCase().charCodeAt(0)];\n"
    "    var result = 0;\n"
    "    ['keydown', 'keyup'].forEach(function(type) {\n"
    "      if (!heard(el, type)) return;\n"
    "      extra = { key: k[0], keyCode: k[1], which: k[1] };\n"
    "      var ok = g.__fire(el.key, type, el.getAttribute('on' + type));\n"
    "      [document, g].forEach(function(who) {\n"
    "        var f = who['on' + type];\n"
    "        if (typeof f === 'function') {\n"
    "          var e = { type: type, target: el, key: k[0], keyCode: k[1], which: k[1],\n"
    "                    preventDefault: function() { ok = false; },\n"
    "                    stopPropagation: function() {} };\n"
    "          call(f, who, e);\n"
    "        }\n"
    "      });\n"
    "      extra = null;\n"
    "      if (!result) result = 1;\n"
    "      if (type === 'keydown' && !ok) result = 2;\n"
    "    });\n"
    "    return result;\n"
    "  };\n"
    "  g.fetch = function(url, options) {\n"
    "    var method = String(options && options.method || 'GET').toUpperCase();\n"
    "    url = String(url);\n"
    "    return new Promise(function(resolve, reject) {\n"
    "      if (method !== 'GET') return reject(new TypeError('fetch: only GET is supported'));\n"
    "      var body = __dom.fetch(url);\n"
    "      if (body === undefined) return reject(new TypeError('fetch failed: ' + url));\n"
    "      resolve({ ok: true, status: 200, url: url,\n"
    "        text: function() { return Promise.resolve(body); },\n"
    "        json: function() {\n"
    "          return new Promise(function(r) { r(JSON.parse(body)); }); } });\n"
    "    });\n"
    "  };\n"
    "  var tasks = Object.create(null);"
    "  function later(repeats) {"
    "    return function(f, ms) {"
    "      var id = timer(ms, repeats);"
    "      tasks[id] = { f: typeof f === 'function' ? f : new Function(String(f)),"
    "                    args: Array.prototype.slice.call(arguments, 2),"
    "                    repeats: repeats };"
    "      return id;"
    "    };"
    "  }"
    "  g.setTimeout = later(false); g.setInterval = later(true);"
    "  g.clearTimeout = g.clearInterval = function(id) {"
    "    delete tasks[id]; untimer(id); };"
    "  g.__timer = function(id) {"
    "    var t = tasks[id];"
    "    if (!t) return;"
    "    if (!t.repeats) delete tasks[id];"
    "    t.f.apply(g, t.args);"
    "  };"
    "})";


static void fpu_init(void)
{
    unsigned int cr0;
    unsigned short cw = 0x027F;          /* 53 bit precision, as JS expects */
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 = (cr0 & ~0x0Cu) | 0x22u;        /* clear EM, TS; set MP, NE */
    __asm__ volatile("mov %0, %%cr0" :: "r"(cr0));
    __asm__ volatile("fninit; fldcw %0" :: "m"(cw));
}

/* script errors go to the serial log, not into the page */
static void report(const char *e)
{
    serial_write_line(e);
}

static void report_exception(void)
{
    JSValue e = JS_GetException(ctx);
    const char *s = JS_ToCString(ctx, e);
    report(s ? s : "[js] error (out of memory?)");
    if (s) JS_FreeCString(ctx, s);
    JS_FreeValue(ctx, e);
}

/* takes ownership of v; 0 if it was an exception */
static int check(JSValue v)
{
    if (JS_IsException(v)) {
        report_exception();
        return 0;
    }
    JS_FreeValue(ctx, v);
    return 1;
}

/* promise reactions (then, await) */
static void run_jobs(void)
{
    JSContext *c;
    int r;
    while ((int)(pit_get_ticks() - deadline) < 0 &&
           (r = JS_ExecutePendingJob(rt, &c)) != 0)
        if (r < 0)
            report_exception();
}

/* src must be NUL terminated at src[len] */
static void run(const char *src, unsigned int len)
{
    check(JS_Eval(ctx, src, len, "page", JS_EVAL_TYPE_GLOBAL));
    run_jobs();
}

static void add_object(JSValue global, const char *obj, const char *fn, JSCFunction *f)
{
    JSValue o = JS_GetPropertyStr(ctx, global, obj);
    if (!JS_IsObject(o)) {
        JS_FreeValue(ctx, o);
        o = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, global, obj, JS_DupValue(ctx, o));
    }
    JS_SetPropertyStr(ctx, o, fn, JS_NewCFunction(ctx, f, fn, 1));
    JS_FreeValue(ctx, o);
}

/* textContent through the Lexbor tree. Both return nothing when the tree
 * cannot do it, and the prelude then works on the text as before. */
static char tree[OUT_MAX];
static int loading;             /* the page is still being written */

NATIVE(js_gettext)
{
    STR(id, 0);
    int n = dom_text_get(out, out_len, out_version, id, tree, sizeof(tree));
    DONE(id);
    return n < 0 ? JS_UNDEFINED : JS_NewStringLen(c, tree, n);
}
NATIVE(js_settext)
{
    size_t len;
    int n = -1;
    STR(id, 0);
    const char *text = JS_ToCStringLen(c, &len, argv[1]);
    /* rebuilding a half written page would close its open elements */
    if (text && !loading)
        n = dom_text_set(out, out_len, out_version, id, text, len, tree, sizeof(tree));
    DONE(id);
    if (!text) return JS_EXCEPTION;
    DONE(text);
    if (n >= 0) {
        memcpy(out, tree, n + 1);
        out_len = n;
        dirty = 1;
    }
    return JS_NewBool(c, n >= 0);
}
NATIVE(js_getattr)
{
    static char v[2048];
    STR(id, 0);
    STR(name, 1);
    int n = dom_attr_get(out, out_len, out_version, id, name, v, sizeof(v));
    if (n == -2) {              /* ask the text instead */
        char *t = find_id(id);
        n = t && html_attr(t, name, v, sizeof(v)) ? (int)strlen(v) : -1;
    }
    DONE(id);
    DONE(name);
    return n < 0 ? JS_UNDEFINED : JS_NewStringLen(c, v, n);
}
NATIVE(js_setattr)
{
    STR(id, 0);
    STR(name, 1);
    STR(value, 2);
    JSValue result = JS_UNDEFINED;
    const char *e;
    for (e = name; word_char(*e); ++e) ;
    if (*e || e == name) {
        result = JS_ThrowTypeError(c, "bad attribute name");
    } else {
        int n = -1;
        if (!loading)
            n = dom_attr_set(out, out_len, out_version, id, name,
                             value, strlen(value), tree, sizeof(tree));
        if (n >= 0) {
            memcpy(out, tree, n + 1);
            out_len = n;
            dirty = 1;
        } else {
            char *t = find_id(id);
            if (t && !set_attr(t, name, value))
                result = JS_ThrowRangeError(c, "page too large");
        }
    }
    DONE(id);
    DONE(name);
    DONE(value);
    return result;
}
NATIVE(js_take)
{
    static char cut[OUT_MAX];
    int n = -1, cut_len = 0;
    JSValue r = JS_UNDEFINED;
    STR(id, 0);
    if (!loading)
        n = dom_take(out, out_len, out_version, id, cut, sizeof(cut), &cut_len,
                     tree, sizeof(tree));
    if (n >= 0) {
        r = JS_NewStringLen(c, cut, cut_len);
        if (!JS_IsException(r)) {
            memcpy(out, tree, n + 1);
            out_len = n;
            dirty = 1;
        } else {
            dom_close();        /* the text keeps the element, the tree does not */
        }
    } else {
        char *end, *t = find_id(id);
        if (t && outer_at(t, &end)) {
            r = JS_NewStringLen(c, t, end - t);
            if (!JS_IsException(r))
                splice(t, end, "", 0);
        }
    }
    DONE(id);
    return r;
}
/* insert(id, html, where): 0 at the end of the element, 1 at its start,
 * 2 before it. False if there is no such element. */
NATIVE(js_insert)
{
    size_t len;
    int where, n = -1, ok = 1, found = 0;
    char *from, *to, *at = 0;
    if (JS_ToInt32(c, &where, argv[2]))
        return JS_EXCEPTION;
    STR(id, 0);
    const char *html = JS_ToCStringLen(c, &len, argv[1]);
    if (!html) {
        DONE(id);
        return JS_EXCEPTION;
    }
    if (!loading)
        n = dom_insert(out, out_len, out_version, id, html, len, where,
                       tree, sizeof(tree));
    if (n >= 0) {
        memcpy(out, tree, n + 1);
        out_len = n;
        dirty = found = 1;
    } else {
        char *t, *end;
        if (where == 2)
            at = find_id(id);
        else if (where == 3) {
            if ((t = find_id(id)) && outer_at(t, &end))
                at = end;
        } else if (inner(id, &from, &to))
            at = where ? from : to;
        if (at) {
            found = 1;
            ok = splice(at, at, html, len);
        }
    }
    DONE(id);
    DONE(html);
    return ok ? JS_NewBool(c, found) : JS_ThrowRangeError(c, "page too large");
}
NATIVE(js_set)
{
    size_t len;
    char *from, *to;
    int n = -1, ok = 1;
    STR(id, 0);
    const char *html = JS_ToCStringLen(c, &len, argv[1]);
    if (html && !loading)
        n = dom_inner_set(out, out_len, out_version, id, html, len,
                          tree, sizeof(tree));
    if (n >= 0) {
        memcpy(out, tree, n + 1);
        out_len = n;
        dirty = 1;
    } else if (html && inner(id, &from, &to)) {
        ok = splice(from, to, html, len);
    }
    DONE(id);
    if (!html) return JS_EXCEPTION;
    DONE(html);
    return ok ? JS_UNDEFINED : JS_ThrowRangeError(c, "page too large");
}
NATIVE(js_query)
{
    static char ids[FOUND_MAX][64];
    const char *scope = 0;
    int n = -1, new_len = -1, i;
    JSValue r;
    STR(sel, 0);
    if (!JS_IsNull(argv[1]) && !JS_IsUndefined(argv[1]))
        scope = JS_ToCString(c, argv[1]);
    if (!loading)
        n = dom_query(out, out_len, out_version, sel, scope, &next_id,
                      ids, FOUND_MAX, tree, sizeof(tree), &new_len);
    if (new_len >= 0) {         /* ids were added: nothing to redraw */
        memcpy(out, tree, new_len + 1);
        out_len = new_len;
    }
    if (n < 0) {
        r = run_query(c, sel, scope);
    } else {
        r = JS_NewArray(c);
        for (i = 0; i < n; ++i)
            JS_SetPropertyUint32(c, r, i, JS_NewString(c, ids[i]));
    }
    DONE(sel);
    if (scope) DONE(scope);
    return r;
}
NATIVE(js_outer)
{
    char *t, *end;
    JSValue r = JS_UNDEFINED;
    STR(id, 0);
    t = find_id(id);
    DONE(id);
    if (t && outer_at(t, &end))
        r = JS_NewStringLen(c, t, end - t);
    return r;
}
/* cuts the attribute out of the opening tag (used while the page loads) */
static void cut_attr(char *t, const char *name)
{
    char *s = t + 1;

    while (*s && !is_space(*s) && *s != '>' && *s != '/')
        ++s;
    while (*s && *s != '>') {
        char *from = s, *word, q;
        const char *n = name;

        while (is_space(*s) || *s == '/')
            ++s;
        word = s;
        while (*s && !is_space(*s) && *s != '=' && *s != '>' && *s != '/')
            ++s;
        if (s == word) {
            if (s == from)
                ++s;
            continue;
        }
        while (*n && word < s && lower(*word) == lower(*n))
            ++word, ++n;
        int same = !*n && word == s;
        char *end = s;
        while (is_space(*s))
            ++s;
        if (*s == '=') {
            ++s;
            while (is_space(*s))
                ++s;
            if ((q = *s) == '"' || q == '\'') {
                for (++s; *s && *s != q; ++s) ;
                if (*s)
                    ++s;
            } else {
                while (*s && !is_space(*s) && *s != '>')
                    ++s;
            }
            end = s;
        }
        s = end;
        if (same) {
            splice(from, end, "", 0);
            return;
        }
    }
}
NATIVE(js_removeattr)
{
    int n = -1;
    STR(id, 0);
    STR(name, 1);
    if (!loading)
        n = dom_attr_remove(out, out_len, out_version, id, name, tree, sizeof(tree));
    if (n >= 0) {
        memcpy(out, tree, n + 1);
        out_len = n;
        dirty = 1;
    } else {
        char *t = find_id(id);
        if (t)
            cut_attr(t, name);
    }
    DONE(id);
    DONE(name);
    return JS_UNDEFINED;
}
/* the body of a GET, or undefined if it failed (anything but 200) */
NATIVE(js_fetch)
{
    const char *text;
    STR(url, 0);
    int n = web_load_script(url, &text);
    DONE(url);
    deadline = pit_get_ticks() + TIME_MAX;      /* not the network's time */
    return n < 0 ? JS_UNDEFINED : JS_NewStringLen(c, text, n);
}
static void boot(void)
{
    static JSCFunction *const natives[] = { js_has, js_get, js_set, js_listen,
                                            js_getattr, js_setattr, js_query,
                                            js_getvalue, js_setvalue,
                                            js_timer, js_untimer, js_parent,
                                            js_take, js_insert, js_kids, js_tagname };
    static const int nargs[] = { 1, 1, 2, 2, 2, 3, 2, 1, 2, 2, 1, 1, 1, 3, 1, 1 };
    JSValue global = JS_GetGlobalObject(ctx), args[17], fn;
    int i;

    add_object(global, "document", "write", js_write);
    add_object(global, "console", "log", js_log);
    add_object(global, "__dom", "getText", js_gettext);
    add_object(global, "__dom", "setText", js_settext);
    add_object(global, "__dom", "removeAttr", js_removeattr);
    add_object(global, "__dom", "outer", js_outer);
    add_object(global, "__dom", "fetch", js_fetch);
    fn = JS_Eval(ctx, prelude, sizeof(prelude) - 1, "prelude", JS_EVAL_TYPE_GLOBAL);
    args[0] = global;
    for (i = 0; i < 16; ++i)
        args[i + 1] = JS_NewCFunction(ctx, natives[i], "native", nargs[i]);
    if (!JS_IsException(fn))
        check(JS_Call(ctx, fn, JS_UNDEFINED, 17, args));
    else
        report_exception();
    JS_FreeValue(ctx, fn);
    for (i = 0; i < 17; ++i)
        JS_FreeValue(ctx, args[i]);
}

/* the interrupt handler stops scripts that run too long */
static int interrupt(JSRuntime *r, void *opaque)
{
    (void)r; (void)opaque;
    if ((int)(pit_get_ticks() - deadline) >= 0) {
        timed_out = 1;
        return 1;
    }
    return 0;
}

static const JSMallocFunctions allocator = {
    heap_alloc, heap_free, heap_realloc, heap_usable
};

/* DOMContentLoaded or load; code is <body onload>, or 0 */
static void ready(const char *type, const char *code)
{
    JSValue global = JS_GetGlobalObject(ctx), fn, args[2];

    fn = JS_GetPropertyStr(ctx, global, "__ready");
    args[0] = JS_NewString(ctx, type);
    args[1] = code ? JS_NewString(ctx, code) : JS_NULL;
    check(JS_Call(ctx, fn, JS_UNDEFINED, 2, args));
    JS_FreeValue(ctx, args[0]);
    JS_FreeValue(ctx, args[1]);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, global);
    run_jobs();
}

static void page_ready(void)
{
    static char code[1024];
    const char *s, *body = 0;

    ready("DOMContentLoaded", 0);
    for (s = out; *s && !body; ++s)
        if (tag(s, "<body") && name_end(s[5]))
            body = s;
    ready("load", body && html_attr(body, "onload", code, sizeof(code)) ? code : 0);
}

static void load(void *arg)
{
    const char *s = arg, *body, *end;
    static char src[256];

    rt = JS_NewRuntime2(&allocator, 0);
    if (!rt)
        return;
    JS_UpdateStackTop(rt);
    JS_SetMaxStackSize(rt, STACK_MAX - 64u * 1024u);
    JS_SetMemoryLimit(rt, HEAP_MAX);
    JS_SetInterruptHandler(rt, interrupt, 0);
    ctx = JS_NewContext(rt);
    if (!ctx) {
        JS_FreeRuntime(rt);
        rt = 0;
        return;
    }
    boot();
    while (*s) {
        if (tag(s, "<!--")) {             /* a commented out script must not run */
            for (end = s + 4; *end && !tag(end, "-->"); ++end) ;
            if (*end) end += 3;
            emit(s, end - s);
            s = end;
        } else if (script_open(s)) {
            body = html_tag_end(s);
            if (*body) ++body;
            for (end = body; *end && !tag(end, "</script"); ++end) ;
            if (html_attr(s, "src", src, sizeof(src))) {
                const char *text;
                int n = web_load_script(src, &text);
                deadline = pit_get_ticks() + TIME_MAX;   /* not the network's time */
                if (n >= 0) run_copy(text, (unsigned int)n);
                else report("[js] could not load a script");
            } else {
                run_copy(body, end - body);
            }
            s = html_tag_end(end);
            if (*s) ++s;
        } else {
            emit(s++, 1);
            out[out_len] = '\0';          /* scripts search the page so far */
        }
    }
    page_ready();
}

/* runs the handler; 0 if it cancelled the default action */
static int fire(const char *id, const char *type, const char *attribute)
{
    static char code[1024];
    char *t = find_id(id);            /* an earlier handler may have moved it */
    int has_code = t && html_attr(t, attribute, code, sizeof(code)), go = 1, i;
    JSValue global = JS_GetGlobalObject(ctx), fn, r, args[3];

    fn = JS_GetPropertyStr(ctx, global, "__fire");
    args[0] = JS_NewString(ctx, id);
    args[1] = JS_NewString(ctx, type);
    args[2] = has_code ? JS_NewString(ctx, code) : JS_NULL;
    r = JS_Call(ctx, fn, JS_UNDEFINED, 3, args);
    if (JS_IsException(r))
        report_exception();
    else
        go = JS_ToBool(ctx, r);
    for (i = 0; i < 3; ++i)
        JS_FreeValue(ctx, args[i]);
    JS_FreeValue(ctx, r);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, global);
    run_jobs();
    return go;
}

struct event { char id[ID_MAX]; int go; };

static void on_js_stack(void (*fn)(void *), const void *arg);

static void press(void *arg)
{
    struct event *e = arg;
    char ch[2] = { (char)e->go, 0 };
    JSValue global = JS_GetGlobalObject(ctx), fn, r, args[2];
    int go = 0;

    fn = JS_GetPropertyStr(ctx, global, "__key");
    args[0] = JS_NewString(ctx, e->id);
    args[1] = JS_NewString(ctx, ch);
    r = JS_Call(ctx, fn, JS_UNDEFINED, 2, args);
    if (JS_IsException(r))
        report_exception();
    else
        JS_ToInt32(ctx, &go, r);
    e->go = go;
    JS_FreeValue(ctx, args[0]);
    JS_FreeValue(ctx, args[1]);
    JS_FreeValue(ctx, r);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, global);
    run_jobs();
}
/* keydown then keyup for the element with this id ("" is the body):
 * 0 nobody listens, 1 handled, 2 the default action was cancelled */
int js_key(const char *id, char key)
{
    struct event e;

    if (!ctx)
        return 0;
    snprintf(e.id, sizeof(e.id), "%s", id);
    e.go = (unsigned char)key;
    on_js_stack(press, &e);
    return e.go;
}

static void click(void *arg)
{
    struct event *e = arg;
    e->go = fire(e->id, "click", "onclick");
}

static void submit(void *arg)
{
    struct event *e = arg;
    e->go = fire(e->id, "submit", "onsubmit");
}

static void change(void *arg)
{
    struct event *e = arg;
    fire(e->id, "input", "oninput");
    fire(e->id, "change", "onchange");
}

static void run_timer(void *arg)
{
    int i, id = *(int *)arg;
    JSValue global = JS_GetGlobalObject(ctx), fn, arg0 = JS_NewInt32(ctx, id);

    fn = JS_GetPropertyStr(ctx, global, "__timer");
    if (!check(JS_Call(ctx, fn, JS_UNDEFINED, 1, &arg0))) {
        dirty = 1;
        for (i = 0; i < TIMER_MAX; ++i)   /* do not repeat the error forever */
            if (timers[i].id == id)
                timers[i].id = 0;
    }
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, global);
    run_jobs();
}

static void destroy(void *arg)
{
    (void)arg;
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    ctx = 0;
    rt = 0;
}

static void enter(void *arg)
{
    struct { void (*fn)(void *); void *arg; } *call = arg;
    if (rt)
        JS_UpdateStackTop(rt);
    call->fn(call->arg);
}

static void on_js_stack(void (*fn)(void *), const void *arg)
{
    struct { void (*fn)(void *); void *arg; } call = { fn, (void *)arg };
    fpu_init();
    timed_out = 0;
    deadline = pit_get_ticks() + TIME_MAX;
    js_on_stack(enter, &call, js_stack + STACK_MAX);
}

static int uses_js(const char *s)
{
    for (; *s; ++s)
        if (script_open(s) || tag(s, "onclick") || tag(s, "<input") ||
            tag(s, "<textarea") || tag(s, "<form") || tag(s, "onload="))
            return 1;
    return 0;
}

const char *js_open(const char *html)
{
    js_close();
    if (!uses_js(html))
        return html;
    out_len = used = next_id = 0;
    ++out_version;
    out[0] = '\0';
    memset(listening, 0, sizeof(listening));
    memset(timers, 0, sizeof(timers));
    next_timer = 0;
    loading = 1;
    on_js_stack(load, html);
    loading = 0;
    return ctx ? out : html;
}

/* the id of an element (given one if needed), to find it again later */
void js_id(const char *t, char *id)
{
    id[0] = '\0';
    if (ctx)
        ensure_id((char *)t, id);
}

static int dispatch(void (*fn)(void *), const char *t)
{
    struct event e;
    e.go = 1;
    if (ctx) {
        ensure_id((char *)t, e.id);
        on_js_stack(fn, &e);
    }
    return e.go;
}
int js_click(const char *t) { return dispatch(click, t); }
void js_change(const char *t) { dispatch(change, t); }

/* appends s to url, percent encoded */
static int encode(char *url, int n, int max, const char *s)
{
    static const char hex[] = "0123456789ABCDEF";
    for (; *s && n < max - 4; ++s) {
        unsigned char c = *s;
        if ((lower(c) >= 'a' && lower(c) <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.') {
            url[n++] = c;
        } else if (c == ' ') {
            url[n++] = '+';
        } else {
            url[n++] = '%';
            url[n++] = hex[c >> 4];
            url[n++] = hex[c & 15];
        }
    }
    return n;
}

/* Submits the form: runs onsubmit, then returns 1 with the address to open
 * (action?name=value&...). Only GET; a form without action stays on the page. */
int js_submit(const char *form, char *url, int max)
{
    static char name[64], value[1024], method[8];
    char id[ID_MAX], *f, *from, *to, *s;
    int n, first = 1;

    js_id(form, id);
    if (!dispatch(submit, form))
        return 0;
    f = find_id(id);
    if (!f || !html_attr(f, "action", url, max) || !url[0])
        return 0;
    html_attr(f, "method", method, sizeof(method));
    if (lower(method[0]) == 'p') {
        serial_write_line("[js] form: POST is not supported");
        return 0;
    }
    if (!inner_at(f, &from, &to))
        return 0;
    for (n = 0; url[n] && url[n] != '?'; ++n) ;
    for (s = from; s < to; ++s) {
        char type[12];
        if (!is_element(s, "input") && !is_element(s, "textarea"))
            continue;
        html_attr(s, "type", type, sizeof(type));
        if (tag(type, "submit") || tag(type, "button") || tag(type, "reset"))
            continue;
        if ((tag(type, "checkbox") || tag(type, "radio")) &&
            !html_attr(s, "checked", value, sizeof(value)))
            continue;
        if (!html_attr(s, "name", name, sizeof(name)) || !name[0])
            continue;
        js_field(s, value, sizeof(value));
        if (n < max - 2) url[n++] = first ? '?' : '&';
        first = 0;
        n = encode(url, n, max, name);
        if (n < max - 2) url[n++] = '=';
        n = encode(url, n, max, value);
    }
    url[n] = '\0';
    return 1;
}

/* runs the timers that are due; 1 if the page changed */
int js_tick(void)
{
    unsigned int now = pit_get_ticks();
    int i, changed;

    if (!ctx)
        return 0;
    for (i = 0; i < TIMER_MAX; ++i) {
        int id = timers[i].id;
        if (!id || (int)(now - timers[i].due) < 0)
            continue;
        if (timers[i].every) timers[i].due = now + timers[i].every;
        else timers[i].id = 0;
        on_js_stack(run_timer, &id);
    }
    changed = dirty;
    dirty = 0;
    return changed;
}

void js_close(void)
{
    dom_close();
    if (ctx)
        on_js_stack(destroy, 0);
}

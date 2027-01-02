/* JavaScript for the web viewer (Duktape). There is no DOM tree: the page is
 * one HTML string. Elements are named by their id (one is added to elements
 * found by querySelector that have none) and read or rewritten in place. */
#include <string.h>
#include "../../third_party/duktape/duk_minimal_printf.h"
#define snprintf duk_minimal_snprintf
#include "../../third_party/duktape/duktape.h"
#include "js.h"
#include "web.h"

extern void *krealloc(void *ptr, unsigned int size);
extern void kfree(void *ptr);
extern void serial_write_line(const char *s);

#define OUT_MAX   524288
#define HEAP_MAX  (2u * 1024u * 1024u)   /* the kernel heap is only 8 MB */
#define TIME_MAX  300u                   /* PIT ticks: 3 s per page */
#define HDR       16u                    /* keeps 16 byte alignment */

/* JS recurses in C (parser, JSON, regexp), too deep for the 64 KB boot stack */
#define STACK_MAX (256u * 1024u)
static unsigned char js_stack[STACK_MAX] __attribute__((aligned(16)));
extern void js_on_stack(void (*fn)(void *), void *arg, void *stack_top);

#define ID_MAX     64
#define LISTEN_MAX 32

static char out[OUT_MAX];
static unsigned int out_len, used, deadline;
static duk_context *ctx;
static char listening[LISTEN_MAX][ID_MAX];   /* ids with a click handler set from JS */
static unsigned int next_id;

#define TIMER_MAX 16
static struct { int id; unsigned int due, every; } timers[TIMER_MAX];
static int next_timer, dirty;                /* dirty: the page text changed */

static void emit(const char *s, unsigned int n)
{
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
static duk_ret_t js_parent(duk_context *c)
{
    char *t = find_id(duk_to_string(c, 0));
    char id[ID_MAX];
    int i;

    if (!t) return 0;
    build_nodes();
    for (i = 0; i < nnodes; ++i)
        if (out + nodes[i].start == t) break;
    if (i == nnodes || nodes[i].parent < 0) return 0;
    ensure_id(out + nodes[nodes[i].parent].start, id);
    duk_push_string(c, id);
    return 1;
}

static int inner(const char *id, char **from, char **to)
{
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
    if (html_attr(t, "onclick", v, sizeof(v)))
        return 1;
    return html_attr(t, "id", v, sizeof(v)) && listening_to(v) >= 0;
}

int js_timed_out(void *udata)
{
    (void)udata;
    return (int)(pit_get_ticks() - deadline) >= 0;
}

/* allocator with a per page limit; the size sits in front of each block */
static void *js_realloc(void *ud, void *ptr, duk_size_t size)
{
    char *base = ptr ? (char *)ptr - HDR : 0;
    unsigned int old = base ? *(unsigned int *)base : 0;
    (void)ud;
    if (!size) {
        used -= old;
        kfree(base);
        return 0;
    }
    if (size > HEAP_MAX || used - old + size > HEAP_MAX)
        return 0;
    base = krealloc(base, size + HDR);
    if (!base)
        return 0;
    *(unsigned int *)base = size;
    used = used - old + size;
    return base + HDR;
}
static void *js_alloc(void *ud, duk_size_t size) { return js_realloc(ud, 0, size); }
static void js_free(void *ud, void *ptr) { if (ptr) js_realloc(ud, ptr, 0); }

static void js_fatal(void *ud, const char *msg)
{
    (void)ud;
    serial_write_line("[js] fatal");
    serial_write_line(msg ? msg : "?");
    for (;;) __asm__ volatile("hlt");
}

static const char *join_args(duk_context *ctx)
{
    duk_push_string(ctx, " ");
    duk_insert(ctx, 0);
    duk_join(ctx, duk_get_top(ctx) - 1);
    return duk_to_string(ctx, -1);
}
static duk_ret_t js_write(duk_context *ctx)
{
    emit_str(join_args(ctx));
    return 0;
}
static duk_ret_t js_log(duk_context *ctx)
{
    serial_write_line(join_args(ctx));
    return 0;
}
static duk_ret_t js_has(duk_context *c)
{
    duk_push_boolean(c, find_id(duk_require_string(c, 0)) != 0);
    return 1;
}
static duk_ret_t js_get(duk_context *c)
{
    char *from, *to;
    if (!inner(duk_require_string(c, 0), &from, &to))
        return 0;
    duk_push_lstring(c, from, to - from);
    return 1;
}
static duk_ret_t js_set(duk_context *c)
{
    const char *id = duk_require_string(c, 0);
    duk_size_t len;
    const char *html = duk_require_lstring(c, 1, &len);
    char *from, *to;

    if (inner(id, &from, &to) && !splice(from, to, html, len))
        return duk_range_error(c, "page too large");
    return 0;
}
static duk_ret_t js_getattr(duk_context *c)
{
    static char v[2048];
    char *t = find_id(duk_require_string(c, 0));
    if (!t || !html_attr(t, duk_require_string(c, 1), v, sizeof(v)))
        return 0;
    duk_push_string(c, v);
    return 1;
}
static duk_ret_t js_setattr(duk_context *c)
{
    char *t = find_id(duk_require_string(c, 0));
    const char *name = duk_require_string(c, 1), *e;
    for (e = name; word_char(*e); ++e) ;
    if (*e || e == name)
        return duk_type_error(c, "bad attribute name");
    if (t && !set_attr(t, name, duk_require_string(c, 2)))
        return duk_range_error(c, "page too large");
    return 0;
}
/* query(selector, scope id or null) -> array of element ids */
static duk_ret_t js_query(duk_context *c)
{
    const char *sel = duk_require_string(c, 0), *check = sel;
    char *found[FOUND_MAX], *from = out, *to = out + out_len, id[ID_MAX];
    struct part parts[PARTS_MAX];
    int n, i;

    do {
        if (parse_selector(&check, parts) < 0)
            return duk_syntax_error(c, "unsupported selector: %s", sel);
    } while (*check);
    if (!duk_is_null_or_undefined(c, 1)) {
        if (!inner(duk_require_string(c, 1), &from, &to))
            from = to = out;
    }
    n = query(sel, from, to, found, FOUND_MAX);
    /* last first: adding an id only moves the text after it */
    duk_push_array(c);
    for (i = n - 1; i >= 0; --i) {
        ensure_id(found[i], id);
        duk_push_string(c, id);
        duk_put_prop_index(c, -2, i);
    }
    return 1;
}
static duk_ret_t js_listen(duk_context *c)
{
    const char *id = duk_require_string(c, 0);
    int on = duk_to_boolean(c, 1), i = listening_to(id);

    if (i >= 0 && !on)
        listening[i][0] = '\0';
    if (i >= 0 || !on || strlen(id) >= ID_MAX)
        return 0;
    for (i = 0; i < LISTEN_MAX; ++i)
        if (!listening[i][0]) {
            memcpy(listening[i], id, strlen(id) + 1);
            return 0;
        }
    return duk_range_error(c, "too many click handlers");
}

static duk_ret_t js_getvalue(duk_context *c)
{
    static char v[4096];
    char *t = find_id(duk_require_string(c, 0));
    if (!t)
        return 0;
    js_field(t, v, sizeof(v));
    duk_push_string(c, v);
    return 1;
}
static duk_ret_t js_setvalue(duk_context *c)
{
    char *t = find_id(duk_require_string(c, 0));
    if (t)
        js_set_field(t, duk_require_string(c, 1));
    return 0;
}
/* timer(ms, repeats) -> id */
static duk_ret_t js_timer(duk_context *c)
{
    double ms = duk_to_number(c, 0);
    int repeats = duk_to_boolean(c, 1), i;
    unsigned int ticks;

    if (!(ms > 0)) ms = 0;
    if (ms > 3600000) ms = 3600000;
    ticks = ((unsigned int)ms + 9u) / 10u;       /* the PIT ticks at 100 Hz */
    if (ticks < (repeats ? 5u : 1u)) ticks = repeats ? 5u : 1u;
    for (i = 0; i < TIMER_MAX; ++i)
        if (!timers[i].id) {
            timers[i].id = ++next_timer;
            timers[i].due = pit_get_ticks() + ticks;
            timers[i].every = repeats ? ticks : 0;
            duk_push_int(c, next_timer);
            return 1;
        }
    return duk_range_error(c, "too many timers");
}
static duk_ret_t js_untimer(duk_context *c)
{
    int id = duk_to_int(c, 0), i;
    for (i = 0; i < TIMER_MAX; ++i)
        if (timers[i].id == id)
            timers[i].id = 0;
    return 0;
}

/* the part of the DOM that is easier to write in JavaScript */
static const char prelude[] =
    "(function(g, has, get, set, listen, getattr, setattr, query,"
    "          getvalue, setvalue, timer, untimer, parent) {"
    "  var handlers = Object.create(null);"
    "  function El(key) { this.key = key; }"
    "  var P = El.prototype;"
    "  function prop(name, g2, s2) {"
    "    Object.defineProperty(P, name, { get: g2, set: s2 });"
    "  }"
    "  function wrap(key) { return new El(key); }"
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
    "  prop('id', function() { return /^_nb/.test(this.key) ? '' : this.key; });"
    "  prop('innerHTML', function() { return get(this.key); },"
    "       function(v) { set(this.key, String(v)); });"
    "  prop('textContent', function() {"
    "         return get(this.key).replace(/<[^>]*>/g, '').replace(/&lt;/g, '<')"
    "                .replace(/&gt;/g, '>').replace(/&amp;/g, '&'); },"
    "       function(v) { set(this.key, String(v).replace(/&/g, '&amp;')"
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
    "  P.addEventListener = function(type, f) {"
    "    if (type === 'click' || type === 'input' || type === 'change' || type === 'submit')"
    "      this['on' + type] = f; };"
    "  P.getAttribute = function(n) {"
    "    var v = getattr(this.key, String(n)); return v === undefined ? null : v; };"
    "  P.setAttribute = function(n, v) { setattr(this.key, String(n), String(v)); };"
    "  P.querySelectorAll = function(s) { return query(String(s), this.key).map(wrap); };"
    "  P.querySelector = function(s) { return this.querySelectorAll(s)[0] || null; };"
    "  g.window = g.self = g;"
    "  g.navigator = { userAgent: 'NebulaOS', language: 'en' };"
    "  g.location = { href: '', hostname: '', pathname: '/', search: '', protocol: 'https:' };"
    "  g.addEventListener = function() {};"
    "  document.cookie = ''; document.addEventListener = function() {};"
    "  document.getElementById = function(id) {"
    "    id = String(id); return has(id) ? wrap(id) : null; };"
    "  document.querySelectorAll = function(s) { return query(String(s), null).map(wrap); };"
    "  document.querySelector = function(s) {"
    "    return document.querySelectorAll(s)[0] || null; };"
    "  g.__fire = function(key, type, code) {"
    "    var self = wrap(key), h = handlers[key], r;"
    "    var e = { type: type, target: self, defaultPrevented: false,"
    "              preventDefault: function() { this.defaultPrevented = true; } };"
    "    if (h && h[type]) r = h[type].call(self, e);"
    "    else if (code !== null) r = new Function('event', code).call(self, e);"
    "    return r !== false && !e.defaultPrevented;"
    "  };"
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

static void add_object(duk_context *ctx, const char *obj, const char *fn, duk_c_function f)
{
    duk_push_object(ctx);
    duk_push_c_function(ctx, f, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, fn);
    duk_put_global_string(ctx, obj);
}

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

static void run(const char *src, unsigned int len)
{
    if (duk_peval_lstring(ctx, src, len) != 0)
        report(duk_safe_to_string(ctx, -1));
    duk_pop(ctx);
}

static void boot(void)
{
    static const duk_c_function natives[] = { js_has, js_get, js_set, js_listen,
                                             js_getattr, js_setattr, js_query,
                                             js_getvalue, js_setvalue,
                                             js_timer, js_untimer, js_parent };
    static const int nargs[] = { 1, 1, 2, 2, 2, 3, 2, 1, 2, 2, 1, 1 };
    int i;

    add_object(ctx, "document", "write", js_write);
    add_object(ctx, "console", "log", js_log);
    if (duk_peval_string(ctx, prelude) == 0) {
        duk_push_global_object(ctx);
        for (i = 0; i < 12; ++i)
            duk_push_c_function(ctx, natives[i], nargs[i]);
        if (duk_pcall(ctx, 13) != 0)
            report(duk_safe_to_string(ctx, -1));
    }
    duk_pop(ctx);
}

static void load(void *arg)
{
    const char *s = arg, *body, *end;
    static char src[256];

    ctx = duk_create_heap(js_alloc, js_realloc, js_free, 0, js_fatal);
    if (!ctx)
        return;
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
                if (n >= 0) run(text, (unsigned int)n);
                else report("[js] could not load a script");
            } else {
                run(body, end - body);
            }
            s = html_tag_end(end);
            if (*s) ++s;
        } else {
            emit(s++, 1);
            out[out_len] = '\0';          /* scripts search the page so far */
        }
    }
}

/* runs the handler; 0 if it cancelled the default action */
static int fire(const char *id, const char *type, const char *attribute)
{
    static char code[1024];
    char *t = find_id(id);            /* an earlier handler may have moved it */
    int has_code = t && html_attr(t, attribute, code, sizeof(code)), go = 1;

    duk_get_global_string(ctx, "__fire");
    duk_push_string(ctx, id);
    duk_push_string(ctx, type);
    if (has_code) duk_push_string(ctx, code); else duk_push_null(ctx);
    if (duk_pcall(ctx, 3) != 0)
        report(duk_safe_to_string(ctx, -1));
    else
        go = duk_to_boolean(ctx, -1);
    duk_pop(ctx);
    return go;
}

struct event { char id[ID_MAX]; int go; };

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

    duk_get_global_string(ctx, "__timer");
    duk_push_int(ctx, id);
    if (duk_pcall(ctx, 1) != 0) {
        report(duk_safe_to_string(ctx, -1));
        dirty = 1;
        for (i = 0; i < TIMER_MAX; ++i)   /* do not repeat the error forever */
            if (timers[i].id == id)
                timers[i].id = 0;
    }
    duk_pop(ctx);
}

static void destroy(void *arg)
{
    (void)arg;
    duk_destroy_heap(ctx);
    ctx = 0;
}

static void on_js_stack(void (*fn)(void *), const void *arg)
{
    fpu_init();
    deadline = pit_get_ticks() + TIME_MAX;
    js_on_stack(fn, (void *)arg, js_stack + STACK_MAX);
}

static int uses_js(const char *s)
{
    for (; *s; ++s)
        if (script_open(s) || tag(s, "onclick") || tag(s, "<input") ||
            tag(s, "<textarea") || tag(s, "<form"))
            return 1;
    return 0;
}

const char *js_open(const char *html)
{
    js_close();
    if (!uses_js(html))
        return html;
    out_len = used = next_id = 0;
    out[0] = '\0';
    memset(listening, 0, sizeof(listening));
    memset(timers, 0, sizeof(timers));
    next_timer = 0;
    on_js_stack(load, html);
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
    if (ctx)
        on_js_stack(destroy, 0);
}

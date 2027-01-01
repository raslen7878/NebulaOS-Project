/* JavaScript for the web viewer (Duktape). There is no DOM tree: the page is
 * one HTML string, and getElementById() reads and rewrites pieces of it. */
#include <string.h>
#include "../../third_party/duktape/duktape.h"
#include "js.h"

extern void *krealloc(void *ptr, unsigned int size);
extern void kfree(void *ptr);
extern void serial_write_line(const char *s);

#define OUT_MAX   65536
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
static char listening[LISTEN_MAX][ID_MAX];   /* ids with a handler set from JS */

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

/* value of attribute `name` of the tag at s into v; 0 if it has none */
static int attr(const char *s, const char *name, char *v, int max)
{
    const char *end = html_tag_end(s);

    while (s < end && !is_space(*s)) ++s;
    while (s < end) {
        const char *n, *val;
        int nlen, len = 0, i;
        char quote = 0;

        while (s < end && (is_space(*s) || *s == '/')) ++s;
        for (n = s; s < end && *s != '=' && !is_space(*s) && *s != '/'; ++s) ;
        nlen = (int)(s - n);
        while (s < end && is_space(*s)) ++s;
        val = s;
        if (s < end && *s == '=') {
            ++s;
            while (s < end && is_space(*s)) ++s;
            if (*s == '"' || *s == '\'') quote = *s++;
            for (val = s; s < end && (quote ? *s != quote : !is_space(*s)); ++s) ++len;
            if (quote && s < end) ++s;
        }
        for (i = 0; i < nlen && name[i] && lower(n[i]) == name[i]; ++i) ;
        if (nlen && i == nlen && !name[i]) {
            if (len >= max) len = max - 1;
            memcpy(v, val, len);
            v[len] = '\0';
            return 1;
        }
    }
    return 0;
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
            if (attr(s, "id", v, sizeof(v)) && !strcmp(v, id))
                return (char *)s;
            s = html_tag_end(s);
        }
    }
    return 0;
}

/* the content of the element with this id: [*from, *to) inside out[] */
static int inner(const char *id, char **from, char **to)
{
    char *t = find_id(id), *s, name[16];
    int n = 0, depth = 1;

    if (!t)
        return 0;
    while (n < 15 && !name_end(t[n + 1])) { name[n] = lower(t[n + 1]); ++n; }
    name[n] = '\0';
    s = (char *)html_tag_end(t);
    if (*s) ++s;
    *from = *to = s;
    if (!strcmp(name, "br") || !strcmp(name, "img") || !strcmp(name, "input"))
        return 1;                         /* no content, no closing tag */
    for (; *s; ++s) {
        if (*s != '<')
            continue;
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
    if (attr(t, "onclick", v, sizeof(v)))
        return 1;
    return attr(t, "id", v, sizeof(v)) && listening_to(v) >= 0;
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
    unsigned int tail;

    if (!inner(id, &from, &to))
        return 0;
    tail = out_len - (unsigned int)(to - out);
    if (len > OUT_MAX - 1u || (unsigned int)(from - out) + len + tail > OUT_MAX - 1u)
        return duk_range_error(c, "page too large");
    memmove(from + len, to, tail + 1u);
    memcpy(from, html, len);
    out_len = (unsigned int)(from - out) + len + tail;
    return 0;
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

/* the part of the DOM that is easier to write in JavaScript */
static const char prelude[] =
    "(function(g, has, get, set, listen) {"
    "  var handlers = Object.create(null);"
    "  function El(id) { this.id = id; }"
    "  function prop(name, g2, s2) {"
    "    Object.defineProperty(El.prototype, name, { get: g2, set: s2 });"
    "  }"
    "  prop('innerHTML', function() { return get(this.id); },"
    "       function(v) { set(this.id, String(v)); });"
    "  prop('textContent', function() {"
    "         return get(this.id).replace(/<[^>]*>/g, '').replace(/&lt;/g, '<')"
    "                .replace(/&gt;/g, '>').replace(/&amp;/g, '&'); },"
    "       function(v) { set(this.id, String(v).replace(/&/g, '&amp;')"
    "                .replace(/</g, '&lt;').replace(/>/g, '&gt;')); });"
    "  prop('onclick', function() { return handlers[this.id] || null; },"
    "       function(f) {"
    "         handlers[this.id] = typeof f === 'function' ? f : undefined;"
    "         listen(this.id, !!handlers[this.id]); });"
    "  El.prototype.addEventListener = function(type, f) {"
    "    if (type === 'click') this.onclick = f; };"
    "  document.getElementById = function(id) {"
    "    id = String(id); return has(id) ? new El(id) : null; };"
    "  g.__click = function(id, code) {"
    "    var self = id === null ? g : new El(id);"
    "    if (id !== null && handlers[id]) handlers[id].call(self);"
    "    else if (code !== null) new Function(code).call(self);"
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

static void report(const char *e)
{
    serial_write_line(e);
    emit_str("<p>JS: ");
    for (; *e; ++e)                       /* the message is text, not HTML */
        if (*e == '<') emit_str("&lt;");
        else if (*e == '&') emit_str("&amp;");
        else emit(e, 1);
    emit_str("</p>");
    out[out_len] = '\0';
}

static void run(const char *src, unsigned int len)
{
    if (duk_peval_lstring(ctx, src, len) != 0)
        report(duk_safe_to_string(ctx, -1));
    duk_pop(ctx);
}

static void boot(void)
{
    static const duk_c_function natives[] = { js_has, js_get, js_set, js_listen };
    static const int nargs[] = { 1, 1, 2, 2 };
    int i;

    add_object(ctx, "document", "write", js_write);
    add_object(ctx, "console", "log", js_log);
    if (duk_peval_string(ctx, prelude) == 0) {
        duk_push_global_object(ctx);
        for (i = 0; i < 4; ++i)
            duk_push_c_function(ctx, natives[i], nargs[i]);
        if (duk_pcall(ctx, 5) != 0)
            report(duk_safe_to_string(ctx, -1));
    }
    duk_pop(ctx);
}

static void load(void *arg)
{
    const char *s = arg, *body, *end;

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
            run(body, end - body);
            s = html_tag_end(end);
            if (*s) ++s;
        } else {
            emit(s++, 1);
            out[out_len] = '\0';          /* scripts search the page so far */
        }
    }
}

static void click(void *arg)
{
    const char *t = arg;
    static char code[1024];
    char id[ID_MAX];
    int has_id = attr(t, "id", id, sizeof(id));
    int has_code = attr(t, "onclick", code, sizeof(code));

    duk_get_global_string(ctx, "__click");
    if (has_id) duk_push_string(ctx, id); else duk_push_null(ctx);
    if (has_code) duk_push_string(ctx, code); else duk_push_null(ctx);
    if (duk_pcall(ctx, 2) != 0)
        report(duk_safe_to_string(ctx, -1));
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
        if (script_open(s) || tag(s, "onclick"))
            return 1;
    return 0;
}

const char *js_open(const char *html)
{
    js_close();
    if (!uses_js(html))
        return html;
    out_len = used = 0;
    out[0] = '\0';
    memset(listening, 0, sizeof(listening));
    on_js_stack(load, html);
    return ctx ? out : html;
}

void js_click(const char *t)
{
    if (ctx)
        on_js_stack(click, t);
}

void js_close(void)
{
    if (ctx)
        on_js_stack(destroy, 0);
}

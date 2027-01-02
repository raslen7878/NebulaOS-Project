#include <lexbor/html/html.h>
#include <lexbor/dom/interfaces/text.h>
#include <lexbor/css/css.h>
#include <lexbor/selectors/selectors.h>
#include <stdio.h>
#include <string.h>
#include "dom.h"

/* the kernel heap (include/system.h) */
void *kmalloc(uint32_t size);
void kfree(void *ptr);

#define DOM_HEAP (4u * 1024u * 1024u)       /* the kernel heap is 16 MB */

/* Lexbor's memory functions. Each block remembers its size, so that the total
 * stays under DOM_HEAP: a huge page fails cleanly instead of eating the heap. */
typedef union { size_t size; long long align[2]; } head_t;
static size_t used;

void *lexbor_malloc(size_t n)
{
    head_t *h;
    if (n > DOM_HEAP || used + n > DOM_HEAP || !(h = kmalloc(n + sizeof(*h))))
        return 0;
    h->size = n;
    used += n;
    return h + 1;
}
void lexbor_free_raw(void *p)
{
    if (p) {
        head_t *h = (head_t *)p - 1;
        used -= h->size;
        kfree(h);
    }
}
void *lexbor_free(void *p) { lexbor_free_raw(p); return 0; }
void *lexbor_realloc(void *p, size_t n)
{
    void *q;
    size_t old;
    if (!p)
        return lexbor_malloc(n);
    old = ((head_t *)p - 1)->size;
    if (!(q = lexbor_malloc(n)))
        return 0;
    memcpy(q, p, old < n ? old : n);
    lexbor_free_raw(p);
    return q;
}
void *lexbor_calloc(size_t n, size_t size)
{
    void *p;
    if (size && n > DOM_HEAP / size)
        return 0;
    if ((p = lexbor_malloc(n * size)))
        memset(p, 0, n * size);
    return p;
}

static void add(char *line, unsigned *n, const char *s, size_t len)
{
    while (len-- && *n < 78u) {
        unsigned char c = *s++;
        line[(*n)++] = c >= 32 && c < 127 ? c : ' ';
    }
    line[*n] = '\0';
}
/* walks the tree without recursion: kernel stacks are small */
static void walk(lxb_dom_node_t *root, void (*print)(const char *))
{
    lxb_dom_node_t *node = root->first_child;
    int depth = 0;

    while (node) {
        char line[80];
        unsigned n = 0;
        int i;
        size_t len = 0, k;

        for (i = 0; i < depth && i < 20; ++i)
            add(line, &n, "  ", 2);
        if (node->type == LXB_DOM_NODE_TYPE_ELEMENT) {
            const lxb_char_t *name =
                lxb_dom_element_qualified_name(lxb_dom_interface_element(node), &len);
            add(line, &n, (const char *)name, len);
            print(line);
        } else if (node->type == LXB_DOM_NODE_TYPE_TEXT) {
            const lexbor_str_t *text = &lxb_dom_interface_text(node)->char_data.data;
            for (k = 0; k < text->length && text->data[k] <= ' '; ++k) ;
            if (k < text->length) {             /* not only white space */
                add(line, &n, "\"", 1);
                add(line, &n, (const char *)text->data + k, text->length - k);
                print(line);
            }
        }
        if (node->first_child) {
            node = node->first_child;
            ++depth;
            continue;
        }
        while (node != root && !node->next) {
            node = node->parent;
            --depth;
        }
        node = node == root ? 0 : node->next;
    }
}
static lxb_dom_node_t *by_id(lxb_dom_node_t *root, const char *id)
{
    lxb_dom_node_t *node = root->first_child;
    size_t want = strlen(id), len, k;

    if (!strcmp(id, "__page")) {                /* the whole page */
        for (; node; node = node->next)
            if (node->type == LXB_DOM_NODE_TYPE_ELEMENT)
                break;
        for (node = node ? node->first_child : 0; node && node->next; node = node->next) ;
        return node;                            /* <body> */
    }
    while (node) {
        if (node->type == LXB_DOM_NODE_TYPE_ELEMENT) {
            const lxb_char_t *v = lxb_dom_element_get_attribute(
                lxb_dom_interface_element(node), (const lxb_char_t *)"id", 2, &len);
            if (v && len == want) {
                for (k = 0; k < len && v[k] == (lxb_char_t)id[k]; ++k) ;
                if (k == len)
                    return node;
            }
        }
        if (node->first_child) { node = node->first_child; continue; }
        while (node != root && !node->next)
            node = node->parent;
        node = node == root ? 0 : node->next;
    }
    return 0;
}
static lxb_html_document_t *parse(const char *html, unsigned long len)
{
    lxb_html_document_t *doc;
    doc = lxb_html_document_create();
    if (doc && lxb_html_document_parse(doc, (const lxb_char_t *)html, len) != LXB_STATUS_OK) {
        lxb_html_document_destroy(doc);
        doc = 0;
    }
    return doc;
}
/* The tree of the open page. It is parsed once and used again until the
 * caller's `version` of the text changes. */
static lxb_html_document_t *live;
static unsigned long live_version;

void dom_close(void)
{
    if (live)
        lxb_html_document_destroy(live);
    live = 0;
}
static lxb_dom_node_t *find(const char *html, unsigned long len,
                            unsigned long version, const char *id)
{
    if (live && live_version != version)
        dom_close();
    if (!live) {
        live = parse(html, len);
        live_version = version;
    }
    return live ? by_id(lxb_dom_interface_node(live), id) : 0;
}
int dom_text_get(const char *html, unsigned long len, unsigned long version,
                 const char *id, char *to, int max)
{
    lxb_dom_node_t *node = find(html, len, version, id);
    lxb_char_t *text;
    size_t n = 0;
    int result = -1;

    if (node && (text = lxb_dom_node_text_content(node, &n))) {
        if (n < (size_t)max) {
            memcpy(to, text, n);
            result = (int)n;
        }
        /* the tree stays alive, so give the copy back */
        lxb_dom_document_destroy_text(node->owner_document, text);
    }
    return result;
}
struct sink { char *to; size_t len, max; };
static lxb_status_t collect(const lxb_char_t *data, size_t n, void *ctx)
{
    struct sink *s = ctx;
    if (n >= s->max - s->len)
        return LXB_STATUS_ERROR_SMALL_BUFFER;
    memcpy(s->to + s->len, data, n);
    s->len += n;
    return LXB_STATUS_OK;
}
/* writes the changed tree back as text; drops the tree if that fails */
static int save(int ok, char *to, int max)
{
    struct sink sink = { to, 0, (size_t)max };

    if (ok && lxb_html_serialize_tree_cb(lxb_dom_interface_node(live),
                                         collect, &sink) == LXB_STATUS_OK) {
        to[sink.len] = '\0';
        return (int)sink.len;
    }
    dom_close();            /* the tree may no longer match the text */
    return -1;
}
int dom_text_set(const char *html, unsigned long len, unsigned long version,
                 const char *id, const char *text, unsigned long n, char *to, int max)
{
    lxb_dom_node_t *node = find(html, len, version, id);

    if (!node)
        return -1;
    return save(lxb_dom_node_text_content_set(node, (const lxb_char_t *)text, n)
                == LXB_STATUS_OK, to, max);
}
/* -1: no such attribute, -2: the tree cannot tell */
int dom_attr_get(const char *html, unsigned long len, unsigned long version,
                 const char *id, const char *name, char *to, int max)
{
    lxb_dom_node_t *node = find(html, len, version, id);
    const lxb_char_t *v;
    size_t n = 0, k = strlen(name);

    if (!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT)
        return -2;
    if (!lxb_dom_element_has_attribute(lxb_dom_interface_element(node),
                                       (const lxb_char_t *)name, k))
        return -1;
    v = lxb_dom_element_get_attribute(lxb_dom_interface_element(node),
                                      (const lxb_char_t *)name, k, &n);
    if (n >= (size_t)max)
        return -2;
    if (n)
        memcpy(to, v, n);
    return (int)n;
}
int dom_attr_set(const char *html, unsigned long len, unsigned long version,
                 const char *id, const char *name, const char *value,
                 unsigned long n, char *to, int max)
{
    lxb_dom_node_t *node = find(html, len, version, id);

    if (!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT)
        return -1;
    return save(lxb_dom_element_set_attribute(lxb_dom_interface_element(node),
                    (const lxb_char_t *)name, strlen(name),
                    (const lxb_char_t *)value, n) != 0, to, max);
}
/* removes the element: its own text goes to `cut`, the new page to `to` */
int dom_take(const char *html, unsigned long len, unsigned long version,
             const char *id, char *cut, int cut_max, int *cut_len,
             char *to, int max)
{
    lxb_dom_node_t *node = find(html, len, version, id);
    struct sink sink = { cut, 0, (size_t)cut_max };

    if (!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT || !strcmp(id, "__page")
        || lxb_html_serialize_tree_cb(node, collect, &sink) != LXB_STATUS_OK)
        return -1;
    *cut_len = (int)sink.len;
    lxb_dom_node_destroy_deep(node);
    return save(1, to, max);
}
/* adds a piece of HTML: where 0 at the end of the element, 1 at its start,
 * 2 before it */
int dom_insert(const char *html, unsigned long len, unsigned long version,
               const char *id, const char *piece, unsigned long n, int where,
               char *to, int max)
{
    lxb_dom_node_t *node = find(html, len, version, id);
    lxb_dom_node_t *at, *frag, *child, *first;

    if (!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT)
        return -1;
    at = where >= 2 ? node->parent : node;  /* the element that gets it */
    if (!at || at->type != LXB_DOM_NODE_TYPE_ELEMENT || lxb_html_node_is_void(at))
        return -1;
    frag = lxb_html_document_parse_fragment(live, lxb_dom_interface_element(at),
                                            (const lxb_char_t *)piece, n);
    if (!frag) {
        dom_close();
        return -1;
    }
    first = where == 3 ? node->next : at->first_child;        /* prepend goes before the old first one */
    while ((child = frag->first_child)) {
        lxb_dom_node_remove(child);
        if (where == 3 && first)
            lxb_dom_node_insert_before(first, child);       /* after node */
        else if (where == 3)
            lxb_dom_node_insert_child(at, child);
        else if (where == 2)
            lxb_dom_node_insert_before(node, child);
        else if (where == 1 && first)
            lxb_dom_node_insert_before(first, child);
        else
            lxb_dom_node_insert_child(at, child);
    }
    lxb_dom_node_destroy(frag);
    return save(1, to, max);
}
/* replaces what is inside the element */
int dom_inner_set(const char *html, unsigned long len, unsigned long version,
                  const char *id, const char *piece, unsigned long n,
                  char *to, int max)
{
    lxb_dom_node_t *node = find(html, len, version, id);

    if (!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT
        || lxb_html_node_is_void(node))
        return -1;
    return save(lxb_html_element_inner_html_set(lxb_html_interface_element(node),
                    (const lxb_char_t *)piece, n) != 0, to, max);
}
#define QUERY_MAX 64
struct hits { lxb_dom_node_t *node[QUERY_MAX]; int n, max; };

static lxb_status_t hit(lxb_dom_node_t *node, lxb_css_selector_specificity_t s, void *ctx)
{
    struct hits *h = ctx;
    (void)s;
    if (h->n < h->max)
        h->node[h->n++] = node;
    return LXB_STATUS_OK;
}
int dom_query(const char *html, unsigned long len, unsigned long version,
              const char *selector, const char *scope, unsigned int *next_id,
              char (*ids)[64], int max, char *to, int to_max, int *new_len)
{
    static struct hits h;
    lxb_dom_node_t *root;
    lxb_css_parser_t *parser;
    lxb_selectors_t *selectors;
    lxb_css_selector_list_t *list = 0;
    int i, result = -1, added = 0;

    *new_len = -1;
    if (scope)
        root = find(html, len, version, scope);
    else {
        find(html, len, version, "__page");     /* makes sure there is a tree */
        root = live ? lxb_dom_interface_node(live) : 0;
    }
    if (!root)
        return -1;
    h.n = 0;
    h.max = max < QUERY_MAX ? max : QUERY_MAX;
    parser = lxb_css_parser_create();
    selectors = lxb_selectors_create();
    if (parser && selectors && lxb_css_parser_init(parser, NULL) == LXB_STATUS_OK
        && lxb_selectors_init(selectors) == LXB_STATUS_OK) {
        /* an element matching "a, b" twice is reported once */
        lxb_selectors_opt_set(selectors, LXB_SELECTORS_OPT_MATCH_FIRST);
        list = lxb_css_selectors_parse(parser, (const lxb_char_t *)selector,
                                       strlen(selector));
        if (list && parser->status == LXB_STATUS_OK
            && lxb_selectors_find(selectors, root, list, hit, &h) == LXB_STATUS_OK)
            result = h.n;
    }
    for (i = 0; i < result; ++i) {
        lxb_dom_element_t *e = lxb_dom_interface_element(h.node[i]);
        size_t n = 0;
        const lxb_char_t *v =
            lxb_dom_element_get_attribute(e, (const lxb_char_t *)"id", 2, &n);
        if (v && n && n < 64) {
            memcpy(ids[i], v, n);
            ids[i][n] = '\0';
        } else {
            snprintf(ids[i], 64, "_nb%u", ++*next_id);
            if (!lxb_dom_element_set_attribute(e, (const lxb_char_t *)"id", 2,
                    (const lxb_char_t *)ids[i], strlen(ids[i])))
                result = -1;
            added = 1;
        }
    }
    if (list)
        lxb_css_selector_list_destroy_memory(list);
    if (selectors)
        lxb_selectors_destroy(selectors, true);
    if (parser)
        lxb_css_parser_destroy(parser, true);
    if (added && (*new_len = save(result >= 0, to, to_max)) < 0)
        result = -1;
    return result;
}
int dom_attr_remove(const char *html, unsigned long len, unsigned long version,
                    const char *id, const char *name, char *to, int max)
{
    lxb_dom_node_t *node = find(html, len, version, id);

    if (!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT)
        return -1;
    return save(lxb_dom_element_remove_attribute(lxb_dom_interface_element(node),
                    (const lxb_char_t *)name, strlen(name)) == LXB_STATUS_OK, to, max);
}
int dom_dump(const char *html, unsigned long len, void (*print)(const char *line))
{
    lxb_html_document_t *doc;
    int ok = -1;

    doc = lxb_html_document_create();
    if (!doc)
        return -1;
    if (lxb_html_document_parse(doc, (const lxb_char_t *)html, len) == LXB_STATUS_OK) {
        walk(lxb_dom_interface_node(doc), print);
        ok = 0;
    }
    lxb_html_document_destroy(doc);
    return ok;
}

/* Lexbor counts bits in 64-bit words; the kernel does not link libgcc */
int __ctzdi2(unsigned long long v);
int __ctzdi2(unsigned long long v)
{
    uint32_t low = (uint32_t)v;
    return low ? __builtin_ctz(low) : 32 + __builtin_ctz((uint32_t)(v >> 32));
}

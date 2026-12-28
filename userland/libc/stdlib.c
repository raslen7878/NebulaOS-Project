#include <stdlib.h>
#include <string.h>
#include <unistd.h>

char **environ;

/* first-fit allocator: blocks form a list in address order */
typedef struct block {
    size_t size;            /* payload bytes, multiple of 16 */
    struct block *next;
    int free;
    int pad;                /* header = 16 bytes */
} block_t;

static block_t *head, *tail;

static void split(block_t *b, size_t size)
{
    block_t *r;
    if (b->size < size + sizeof(block_t) + 16) return;
    r = (block_t *)((char *)(b + 1) + size);
    r->size = b->size - size - sizeof(block_t);
    r->next = b->next;
    r->free = 1;
    b->size = size;
    b->next = r;
    if (tail == b) tail = r;
}

static void merge_next(block_t *b)
{
    block_t *n = b->next;
    if (!n || !n->free || (char *)(b + 1) + b->size != (char *)n) return;
    b->size += sizeof(block_t) + n->size;
    b->next = n->next;
    if (tail == n) tail = b;
}

void *malloc(size_t size)
{
    block_t *b;

    if (!size || size > 0x1000000u) return NULL;
    size = (size + 15u) & ~(size_t)15u;
    for (b = head; b; b = b->next)
        if (b->free && b->size >= size) {
            split(b, size);
            b->free = 0;
            return b + 1;
        }
    b = sbrk((int)(sizeof(block_t) + size));
    if (b == (void *)-1) return NULL;
    b->size = size;
    b->next = NULL;
    b->free = 0;
    if (tail) tail->next = b; else head = b;
    tail = b;
    return b + 1;
}

void free(void *p)
{
    block_t *b, *prev = NULL;

    if (!p) return;
    for (b = head; b && b + 1 != p; b = b->next) prev = b;
    if (!b || b->free) return;      /* bad pointer or double free: ignore */
    b->free = 1;
    merge_next(b);
    if (prev && prev->free) merge_next(prev);
}

void *calloc(size_t n, size_t size)
{
    void *p;
    if (size && n > (size_t)-1 / size) return NULL;
    p = malloc(n * size);
    if (p) memset(p, 0, n * size);
    return p;
}

void *realloc(void *p, size_t size)
{
    block_t *b;
    void *q;

    if (!p) return malloc(size);
    if (!size) { free(p); return NULL; }
    b = (block_t *)p - 1;
    if (b->size >= size) return p;
    q = malloc(size);
    if (!q) return NULL;
    memcpy(q, p, b->size);
    free(p);
    return q;
}

int atoi(const char *s)
{
    int sign = 1, v = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-' || *s == '+') sign = *s++ == '-' ? -1 : 1;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return sign * v;
}

char *getenv(const char *name)
{
    size_t n = strlen(name);
    char **e;
    for (e = environ; e && *e; e++)
        if (!strncmp(*e, name, n) && (*e)[n] == '=')
            return *e + n + 1;
    return NULL;
}

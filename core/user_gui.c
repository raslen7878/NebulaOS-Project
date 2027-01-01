/*
 *  Windows for user programs - see include/user_gui.h
 */
#include "../sdk/include/nebula.h"
#include "user_gui.h"
#include "process.h"
#include "string.h"

#define UGUI_MAX     4
#define UGUI_WIDGETS 12
#define UGUI_EVENTS  8

enum { G_FREE, G_WANT_OPEN, G_OPEN, G_WANT_CLOSE, G_CLOSED };

typedef struct {
    ugui_spec_t spec;      /* what the program sees: type, place, text */
    void *obj;             /* the SDK widget, once created */
    int owner, dirty, checked, failed;
} uwidget_t;

typedef struct {
    int state, slot, pid, waiting, width, height;
    int count, head, pending;
    int events[UGUI_EVENTS];
    nebula_window_t *win;
    char title[UGUI_TEXT_MAX];
    uwidget_t widgets[UGUI_WIDGETS];
} ugui_t;

static ugui_t g_gui[UGUI_MAX];

static uint32_t irq_off(void)
{
    uint32_t f;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(f) :: "memory");
    return f;
}

static void irq_back(uint32_t f)
{
    if (f & 0x200u)
        __asm__ volatile("sti" ::: "memory");
}

static void wake(ugui_t *g)
{
    uint32_t f = irq_off();
    if (g->waiting && g_processes[g->slot].pid == g->pid &&
        g_processes[g->slot].state == PROCESS_SLEEPING)
        g_processes[g->slot].state = PROCESS_READY;
    irq_back(f);
}

static void post(ugui_t *g, int id)
{
    uint32_t f = irq_off();
    if (g->pending < UGUI_EVENTS) {      /* a full queue drops the event */
        g->events[(g->head + g->pending) % UGUI_EVENTS] = id;
        g->pending++;
    }
    irq_back(f);
    wake(g);
}

static ugui_t *get(int slot, int handle)
{
    ugui_t *g;
    if (handle < 1 || handle > UGUI_MAX || slot < 0 || slot >= MAX_PROCESSES)
        return 0;
    g = &g_gui[handle - 1];
    return g->state != G_FREE && g->slot == slot &&
           g->pid == (int)g_processes[slot].pid ? g : 0;
}

static uwidget_t *widget(int slot, int handle, int id)
{
    ugui_t *g = get(slot, handle);
    return g && id >= 1 && id <= g->count && !g->widgets[id - 1].failed
           ? &g->widgets[id - 1] : 0;
}

int ugui_open(int slot, const char *title, int w, int h)
{
    int i;
    if (slot < 0 || slot >= MAX_PROCESSES || !title[0] ||
        w < 160 || w > 800 || h < 100 || h > 600)
        return -1;
    for (i = 0; i < UGUI_MAX; i++) {
        ugui_t *g = &g_gui[i];
        if (g->state != G_FREE)
            continue;
        memset(g, 0, sizeof(*g));
        g->slot = slot;
        g->pid = (int)g_processes[slot].pid;
        g->width = w;
        g->height = h;
        memcpy(g->title, title, strlen(title) + 1);
        g->state = G_WANT_OPEN;
        return i + 1;
    }
    return -1;
}

int ugui_add(int slot, int handle, const ugui_spec_t *spec)
{
    ugui_t *g = get(slot, handle);
    uwidget_t *u;
    if (!g || (g->state != G_WANT_OPEN && g->state != G_OPEN) ||
        g->count == UGUI_WIDGETS ||
        spec->type < UGUI_LABEL || spec->type > UGUI_CHECKBOX ||
        spec->x < 0 || spec->x > 800 || spec->y < 0 || spec->y > 600 ||
        spec->w < 0 || spec->w > 800 || spec->h < 0 || spec->h > 600)
        return -1;
    u = &g->widgets[g->count];
    u->spec = *spec;
    u->spec.text[UGUI_TEXT_MAX - 1] = 0;
    u->owner = handle - 1;
    return ++g->count;
}

int ugui_set(int slot, int handle, int id, const char *text)
{
    uwidget_t *u = widget(slot, handle, id);
    if (!u)
        return -1;
    memcpy(u->spec.text, text, strlen(text) + 1);
    u->dirty = 1;
    return 0;
}

int ugui_get(int slot, int handle, int id, char *out)
{
    uwidget_t *u = widget(slot, handle, id);
    if (!u)
        return -1;
    memcpy(out, u->spec.text, UGUI_TEXT_MAX);
    return u->checked;
}

int ugui_wait(int slot, int handle)
{
    ugui_t *g = get(slot, handle);
    int id;
    if (!g)
        return -1;
    /* same sleep pattern as uconsole_input_read() */
    while (!g->pending && (g->state == G_WANT_OPEN || g->state == G_OPEN)) {
        g->waiting = 1;
        g_processes[slot].state = PROCESS_SLEEPING;
        process_schedule();
        while (g_current_process == slot && g_processes[slot].state == PROCESS_SLEEPING) {
            __asm__ volatile("sti; hlt" ::: "memory");
            __asm__ volatile("cli" ::: "memory");
        }
    }
    g->waiting = 0;
    g_processes[slot].state = PROCESS_RUNNING;
    if (!g->pending)
        return 0;
    id = g->events[g->head];
    g->head = (g->head + 1) % UGUI_EVENTS;
    g->pending--;
    return id;
}

int ugui_close(int slot, int handle)
{
    ugui_t *g = get(slot, handle);
    if (!g)
        return -1;
    g->state = g->state == G_OPEN ? G_WANT_CLOSE : G_FREE;
    return 0;
}

/* read what the user typed or ticked; returns 1 if a checkbox changed */
static int pull(uwidget_t *u)
{
    int now;
    if (!u->obj || u->dirty)
        return 0;
    if (u->spec.type == UGUI_INPUT) {
        (void)ui_input_get_text(u->obj, u->spec.text, sizeof(u->spec.text));
    } else if (u->spec.type == UGUI_CHECKBOX) {
        now = ui_checkbox_is_checked(u->obj) ? 1 : 0;
        if (now != u->checked) {
            u->checked = now;
            return 1;
        }
    }
    return 0;
}

static void on_click(void *userdata)
{
    uwidget_t *u = userdata;
    ugui_t *g = &g_gui[u->owner];
    uint32_t f = irq_off();
    int i;
    for (i = 0; i < g->count; i++)      /* a form is read as it is now */
        if (g->widgets[i].spec.type == UGUI_INPUT)
            (void)pull(&g->widgets[i]);
    irq_back(f);
    post(g, (int)(u - g->widgets) + 1);
}

static void on_closed(void *userdata)
{
    ugui_t *g = userdata;
    int i;
    g->win = 0;
    for (i = 0; i < UGUI_WIDGETS; i++)
        g->widgets[i].obj = 0;
    if (g->state == G_OPEN) {          /* closed by the user */
        g->state = G_CLOSED;
        wake(g);
    }
}

static void create(ugui_t *g, uwidget_t *u)
{
    const ugui_spec_t *s = &u->spec;
    switch (s->type) {
    case UGUI_LABEL:
        u->obj = ui_label_create(g->win, s->text, s->x, s->y);
        break;
    case UGUI_BUTTON:
        u->obj = ui_button_create(g->win, s->text, s->x, s->y,
                                  (nebula_u32)s->w, (nebula_u32)s->h);
        if (u->obj)
            ui_button_set_callback(u->obj, on_click, u);
        break;
    case UGUI_INPUT:
        u->obj = ui_input_create(g->win, s->x, s->y,
                                 (nebula_u32)s->w, (nebula_u32)s->h);
        break;
    default:
        u->obj = ui_checkbox_create(g->win, s->text, s->x, s->y);
        break;
    }
    u->failed = !u->obj;
    u->dirty = 0;
}

static void push(uwidget_t *u)
{
    switch (u->spec.type) {
    case UGUI_LABEL:    ui_label_set_text(u->obj, u->spec.text);    break;
    case UGUI_BUTTON:   ui_button_set_text(u->obj, u->spec.text);   break;
    case UGUI_INPUT:    ui_input_set_text(u->obj, u->spec.text);    break;
    default:            ui_checkbox_set_text(u->obj, u->spec.text); break;
    }
    u->dirty = 0;
}

/* bring the screen and the program's view together; 1 = something changed */
static int sync(ugui_t *g)
{
    int i, changed = 0;
    for (i = 0; i < g->count; i++) {
        uwidget_t *u = &g->widgets[i];
        if (u->failed)
            continue;
        if (!u->obj) {
            create(g, u);
            changed = 1;
        } else if (u->dirty) {
            push(u);
            changed = 1;
        } else if (pull(u)) {
            post(g, i + 1);
        }
    }
    return changed;
}

int ugui_poll(void)
{
    int i, changed = 0;
    for (i = 0; i < UGUI_MAX; i++) {
        ugui_t *g = &g_gui[i];
        const process_t *p;
        uint32_t f;
        if (g->state == G_FREE)
            continue;
        p = &g_processes[g->slot];
        if ((int)p->pid != g->pid || p->state == PROCESS_ZOMBIE ||
            p->state == PROCESS_UNUSED || g->state == G_WANT_CLOSE) {
            g->state = G_WANT_CLOSE;           /* exit or gui_close() */
            if (g->win)
                window_destroy(g->win);
            g->state = G_FREE;
            continue;
        }
        if (g->state == G_WANT_OPEN) {
            g->win = window_create(g->title, (nebula_u32)g->width,
                                   (nebula_u32)g->height);
            if (!g->win) {
                g->state = G_CLOSED;
                wake(g);
                continue;
            }
            window_set_close_handler(g->win, on_closed, g);
            g->state = G_OPEN;
            changed = 1;
        }
        if (g->state == G_OPEN && g->win) {
            f = irq_off();                     /* syscalls use the same data */
            changed |= sync(g);
            irq_back(f);
        }
    }
    return changed;
}

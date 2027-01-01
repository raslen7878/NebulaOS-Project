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
#define UGUI_MENUS   4

enum { G_FREE, G_WANT_OPEN, G_OPEN, G_WANT_CLOSE, G_CLOSED };

typedef struct {
    ugui_spec_t spec;      /* what the program sees: type, place, text */
    void *obj;             /* the SDK widget, once created */
    int owner, dirty, value, failed;
} uwidget_t;

typedef struct {
    int state, slot, pid, waiting, width, height;
    int count, head, pending;
    int events[UGUI_EVENTS];
    nebula_window_t *win;
    char title[UGUI_TEXT_MAX];
    uwidget_t widgets[UGUI_WIDGETS];
    int menu_count, menu_ids[UGUI_MENUS];
    ui_menu_t menus[UGUI_MENUS];          /* the menu bar keeps pointers */
    const char *items[UGUI_MENUS][UI_MENU_ITEMS];
    char menu_text[UGUI_MENUS][UGUI_TEXT_MAX];
    char area[UGUI_AREA_MAX];             /* one textarea per window */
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
    int i, queued = 0;
    for (i = 0; i < g->pending; i++)     /* a dragged slider reports once */
        queued |= id < 100 && g->events[(g->head + i) % UGUI_EVENTS] == id;
    if (!queued && g->pending < UGUI_EVENTS) {      /* a full queue drops the event */
        g->events[(g->head + g->pending) % UGUI_EVENTS] = id;
        g->pending++;
    }
    irq_back(f);
    wake(g);
}

/* sleep until the desktop loop wakes us; same pattern as uconsole_input_read() */
static void doze(ugui_t *g, int slot)
{
    g->waiting = 1;
    g_processes[slot].state = PROCESS_SLEEPING;
    process_schedule();
    while (g_current_process == slot && g_processes[slot].state == PROCESS_SLEEPING) {
        __asm__ volatile("sti; hlt" ::: "memory");
        __asm__ volatile("cli" ::: "memory");
    }
    g->waiting = 0;
    g_processes[slot].state = PROCESS_RUNNING;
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
        spec->type < UGUI_LABEL || spec->type > UGUI_MENU ||
        spec->x < 0 || spec->x > 800 || spec->y < 0 || spec->y > 600 ||
        spec->w < 0 || spec->w > 800 || spec->h < 0 || spec->h > 600)
        return -1;
    {                                  /* one textarea, a few menus */
        int i, areas = 0, menus = 0;
        for (i = 0; i < g->count; i++) {
            areas += g->widgets[i].spec.type == UGUI_TEXTAREA &&
                     !g->widgets[i].failed;
            menus += g->widgets[i].spec.type == UGUI_MENU;
        }
        if ((spec->type == UGUI_TEXTAREA && areas) ||
            (spec->type == UGUI_MENU && menus == UGUI_MENUS))
            return -1;
    }
    u = &g->widgets[g->count];
    u->spec = *spec;
    u->spec.text[UGUI_TEXT_MAX - 1] = 0;
    u->owner = handle - 1;
    g->count++;
    while (!u->obj && !u->failed &&       /* tell the program if it fails */
           (g->state == G_WANT_OPEN || g->state == G_OPEN))
        doze(g, slot);
    return u->obj ? (int)(u - g->widgets) + 1 : -1;
}

int ugui_set(int slot, int handle, int id, const char *text)
{
    uwidget_t *u = widget(slot, handle, id);
    size_t n = strlen(text);
    char *to;
    if (!u || (u->spec.type > UGUI_CHECKBOX && u->spec.type != UGUI_TEXTAREA))
        return -1;
    if (u->spec.type == UGUI_TEXTAREA) {
        if (n >= UGUI_AREA_MAX)
            return -1;
        to = g_gui[handle - 1].area;
    } else {
        if (n >= UGUI_TEXT_MAX)
            return -1;
        to = u->spec.text;
    }
    memcpy(to, text, n + 1);
    u->dirty = 1;
    return 0;
}

int ugui_set_value(int slot, int handle, int id, int value)
{
    uwidget_t *u = widget(slot, handle, id);
    if (!u || value < 0 || value > 100 ||
        (u->spec.type != UGUI_SLIDER && u->spec.type != UGUI_PROGRESS))
        return -1;
    u->value = value;
    u->dirty = 1;
    return 0;
}

int ugui_get(int slot, int handle, int id, const char **out)
{
    uwidget_t *u = widget(slot, handle, id);
    if (!u)
        return -1;
    *out = u->spec.type == UGUI_TEXTAREA ? g_gui[handle - 1].area : u->spec.text;
    return u->value;
}

int ugui_wait(int slot, int handle)
{
    ugui_t *g = get(slot, handle);
    int id;
    if (!g)
        return -1;
    while (!g->pending && (g->state == G_WANT_OPEN || g->state == G_OPEN))
        doze(g, slot);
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

/* read what the user typed, ticked or dragged; 1 = an event for the program */
static int pull(uwidget_t *u)
{
    int now;
    if (!u->obj || u->dirty)
        return 0;
    switch (u->spec.type) {
    case UGUI_INPUT:
        (void)ui_input_get_text(u->obj, u->spec.text, sizeof(u->spec.text));
        return 0;
    case UGUI_CHECKBOX:
        now = ui_checkbox_is_checked(u->obj) ? 1 : 0;
        break;
    case UGUI_SLIDER:
        now = ui_slider_get_value(u->obj);
        break;
    default:
        return 0;
    }
    if (now == u->value)
        return 0;
    u->value = now;
    return 1;
}

/* an event with its own callback: read the whole form first */
static void report(ugui_t *g, int event)
{
    uint32_t f = irq_off();
    int i;
    for (i = 0; i < g->count; i++)
        if (pull(&g->widgets[i]))
            post(g, i + 1);
    post(g, event);
    irq_back(f);
}

static void on_click(void *userdata)
{
    uwidget_t *u = userdata;
    ugui_t *g = &g_gui[u->owner];
    report(g, (int)(u - g->widgets) + 1);
}

static void on_area(void *userdata)
{
    uwidget_t *u = userdata;
    const char *t = ui_textarea_text(u->obj);   /* copied only when it changes */
    size_t n = strlen(t);
    uint32_t f = irq_off();
    if (n < UGUI_AREA_MAX)
        memcpy(g_gui[u->owner].area, t, n + 1);
    irq_back(f);
    on_click(userdata);
}

static void on_menu(int menu, int item, void *userdata)
{
    ugui_t *g = userdata;
    if (menu >= 0 && menu < g->menu_count)
        report(g, g->menu_ids[menu] * 100 + item);
}

/* "Title|New|Open|-|Quit" becomes one more menu of the window's bar */
static int add_menu(ugui_t *g, int id, const char *text)
{
    int m = g->menu_count, n = 0;
    char *p;
    if (m == UGUI_MENUS)
        return 0;
    memcpy(g->menu_text[m], text, UGUI_TEXT_MAX);
    for (p = g->menu_text[m]; *p && n < UI_MENU_ITEMS; p++)
        if (*p == '|') {
            *p = 0;
            g->items[m][n++] = p + 1;
        }
    for (; *p; p++)                       /* cut what does not fit */
        if (*p == '|')
            *p = 0;
    if (!n)
        return 0;
    g->menus[m].title = g->menu_text[m];
    g->menus[m].items = g->items[m];
    g->menus[m].count = n;
    g->menu_ids[m] = id;
    if (!ui_menubar_create(g->win, g->menus, m + 1, on_menu, g))
        return 0;
    g->menu_count = m + 1;
    return 1;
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
    case UGUI_CHECKBOX:
        u->obj = ui_checkbox_create(g->win, s->text, s->x, s->y);
        break;
    case UGUI_SLIDER:
        u->obj = ui_slider_create(g->win, s->x, s->y,
                                  (nebula_u32)s->w, (nebula_u32)s->h);
        if (u->obj) {
            ui_slider_set_range(u->obj, 0, 100);
            ui_slider_set_value(u->obj, u->value);
        }
        break;
    case UGUI_PROGRESS:
        u->obj = ui_progress_create(g->win, s->x, s->y,
                                    (nebula_u32)s->w, (nebula_u32)s->h);
        if (u->obj)
            ui_progress_set_value(u->obj, u->value);
        break;
    case UGUI_TEXTAREA:
        u->obj = ui_textarea_create(g->win, s->x, s->y,
                                    (unsigned)s->w, (unsigned)s->h);
        if (u->obj) {
            ui_textarea_set_text(u->obj, g->area);
            ui_textarea_on_change(u->obj, on_area, u);
        }
        break;
    default:
        u->obj = add_menu(g, (int)(u - g->widgets) + 1, s->text) ? u : 0;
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
    case UGUI_CHECKBOX: ui_checkbox_set_text(u->obj, u->spec.text); break;
    case UGUI_SLIDER:   ui_slider_set_value(u->obj, u->value);      break;
    case UGUI_PROGRESS: ui_progress_set_value(u->obj, u->value);    break;
    case UGUI_TEXTAREA: ui_textarea_set_text(u->obj, g_gui[u->owner].area); break;
    default:            break;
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
            wake(g);                  /* gui_add() is waiting */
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

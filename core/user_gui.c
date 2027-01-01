/*
 *  Windows for user programs - see include/user_gui.h
 */
#include "../sdk/include/nebula.h"
#include "user_gui.h"
#include "process.h"
#include "string.h"

#define UGUI_MAX 4

enum { G_FREE, G_WANT_OPEN, G_OPEN, G_WANT_CLOSE, G_CLOSED };

typedef struct {
    int state, slot, waiting;
    int pid;
    uint32_t clicks;
    nebula_window_t *win;
    char title[UGUI_TEXT_MAX], button[UGUI_TEXT_MAX];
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

static ugui_t *get(int slot, int handle)
{
    ugui_t *g;
    if (handle < 1 || handle > UGUI_MAX || slot < 0 || slot >= MAX_PROCESSES)
        return 0;
    g = &g_gui[handle - 1];
    return g->state != G_FREE && g->slot == slot &&
           g->pid == g_processes[slot].pid ? g : 0;
}

int ugui_open(int slot, const char *title, const char *button)
{
    int i;
    if (slot < 0 || slot >= MAX_PROCESSES || !title[0] || !button[0])
        return -1;
    for (i = 0; i < UGUI_MAX; i++) {
        ugui_t *g = &g_gui[i];
        if (g->state != G_FREE)
            continue;
        memset(g, 0, sizeof(*g));
        g->slot = slot;
        g->pid = g_processes[slot].pid;
        memcpy(g->title, title, strlen(title) + 1);
        memcpy(g->button, button, strlen(button) + 1);
        g->state = G_WANT_OPEN;
        return i + 1;
    }
    return -1;
}

int ugui_wait(int slot, int handle)
{
    ugui_t *g = get(slot, handle);
    if (!g)
        return -1;
    /* same sleep pattern as uconsole_input_read() */
    while (!g->clicks && (g->state == G_WANT_OPEN || g->state == G_OPEN)) {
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
    if (g->clicks) {
        g->clicks--;
        return 1;
    }
    return 0;
}

int ugui_close(int slot, int handle)
{
    ugui_t *g = get(slot, handle);
    if (!g)
        return -1;
    g->state = g->state == G_OPEN ? G_WANT_CLOSE : G_FREE;
    return 0;
}

static void on_click(void *userdata)
{
    ugui_t *g = userdata;
    g->clicks++;
    wake(g);
}

static void on_closed(void *userdata)
{
    ugui_t *g = userdata;
    g->win = 0;
    if (g->state == G_OPEN) {          /* closed by the user */
        g->state = G_CLOSED;
        wake(g);
    }
}

static void create(ugui_t *g)
{
    nebula_button_t *b = 0;
    g->win = window_create(g->title, 300u, 160u);
    if (g->win)
        b = ui_button_create(g->win, g->button, 80, 80, 140u, 36u);
    if (!b) {
        if (g->win)
            window_destroy(g->win);
        g->win = 0;
        g->state = G_CLOSED;
        wake(g);
        return;
    }
    ui_button_set_callback(b, on_click, g);
    window_set_close_handler(g->win, on_closed, g);
    g->state = G_OPEN;
}

void ugui_poll(void)
{
    int i;
    for (i = 0; i < UGUI_MAX; i++) {
        ugui_t *g = &g_gui[i];
        const process_t *p;
        int gone;
        if (g->state == G_FREE)
            continue;
        p = &g_processes[g->slot];
        gone = p->pid != g->pid || p->state == PROCESS_ZOMBIE ||
               p->state == PROCESS_UNUSED;
        if (gone || g->state == G_WANT_CLOSE) {   /* exit or gui_close() */
            g->state = G_WANT_CLOSE;
            if (g->win)
                window_destroy(g->win);
            g->state = G_FREE;
        } else if (g->state == G_WANT_OPEN) {
            create(g);
        }
    }
}

/*
 *  NebulaOS console for user programs - see include/user_console.h
 */
#include "user_console.h"
#include "process.h"

static uint8_t  g_console[MAX_PROCESSES];
static char     g_ring[UCONSOLE_RING];
static uint32_t g_start, g_len;

static char     g_in[UCONSOLE_INPUT];
static uint32_t g_in_len;
static int      g_in_eof;
static uint8_t  g_waiting[MAX_PROCESSES];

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

int uconsole_is(int slot)
{
    return slot >= 0 && slot < MAX_PROCESSES && g_console[slot];
}

void uconsole_set(int slot, int on)
{
    if (slot >= 0 && slot < MAX_PROCESSES)
        g_console[slot] = on ? 1 : 0;
}

void uconsole_clear(int slot)
{
    uconsole_set(slot, 0);
    if (slot >= 0 && slot < MAX_PROCESSES)
        g_waiting[slot] = 0;
}

void uconsole_clone(int from_slot, int to_slot)
{
    if (from_slot >= 0 && from_slot < MAX_PROCESSES &&
        to_slot >= 0 && to_slot < MAX_PROCESSES)
        g_console[to_slot] = g_console[from_slot];
}

uint32_t uconsole_write(const char *buf, uint32_t count)
{
    uint32_t f, i, total = count;

    if (!buf || !count)
        return 0;
    f = irq_off();
    if (count >= UCONSOLE_RING) {              /* only the last bytes can survive */
        buf += count - UCONSOLE_RING;
        count = UCONSOLE_RING;
        g_start = 0;
        g_len = 0;
    }
    if (g_len + count > UCONSOLE_RING) {       /* drop the oldest */
        uint32_t drop = g_len + count - UCONSOLE_RING;
        g_start = (g_start + drop) % UCONSOLE_RING;
        g_len -= drop;
    }
    for (i = 0; i < count; i++)
        g_ring[(g_start + g_len + i) % UCONSOLE_RING] = buf[i];
    g_len += count;
    irq_back(f);
    return total;
}

uint32_t uconsole_read(char *dst, uint32_t max)
{
    uint32_t f, n, i;

    if (!dst || !max)
        return 0;
    f = irq_off();
    n = g_len < max ? g_len : max;
    for (i = 0; i < n; i++)
        dst[i] = g_ring[(g_start + i) % UCONSOLE_RING];
    g_start = (g_start + n) % UCONSOLE_RING;
    g_len -= n;
    irq_back(f);
    return n;
}

void uconsole_flush(void)
{
    uint32_t f = irq_off();
    g_start = g_len = 0;
    g_in_len = 0;
    g_in_eof = 0;
    irq_back(f);
}

/* interrupts must be off */
static void wake_readers(void)
{
    int i;
    for (i = 0; i < MAX_PROCESSES; i++)
        if (g_waiting[i] && g_processes[i].state == PROCESS_SLEEPING)
            g_processes[i].state = PROCESS_READY;
}

uint32_t uconsole_input_push(const char *buf, uint32_t count)
{
    uint32_t f, n = 0;

    f = irq_off();
    while (n < count && g_in_len < UCONSOLE_INPUT)
        g_in[g_in_len++] = buf[n++];
    wake_readers();
    irq_back(f);
    return n;
}

void uconsole_input_eof(void)
{
    uint32_t f = irq_off();
    g_in_eof = 1;
    wake_readers();
    irq_back(f);
}

uint32_t uconsole_input_read(int slot, char *dst, uint32_t max)
{
    uint32_t n = 0, i;

    if (slot < 0 || slot >= MAX_PROCESSES || !dst || !max)
        return 0;

    /* same sleep pattern as process_wait_status(): state is set with
       interrupts off, so no wake-up can be lost */
    while (!g_in_len && !g_in_eof) {
        g_waiting[slot] = 1;
        g_processes[slot].state = PROCESS_SLEEPING;
        process_schedule();
        while (g_current_process == slot && g_processes[slot].state == PROCESS_SLEEPING) {
            __asm__ volatile("sti; hlt" ::: "memory");
            __asm__ volatile("cli" ::: "memory");
        }
    }
    g_waiting[slot] = 0;
    g_processes[slot].state = PROCESS_RUNNING;

    if (!g_in_len) {            /* end of input: reported once */
        g_in_eof = 0;
        return 0;
    }
    while (n < max && n < g_in_len) {
        dst[n] = g_in[n];
        if (dst[n++] == '\n')
            break;
    }
    for (i = n; i < g_in_len; i++)
        g_in[i - n] = g_in[i];
    g_in_len -= n;
    return n;
}

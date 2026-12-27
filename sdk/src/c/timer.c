#include "../../include/nebula/timer.h"
#include "../../../include/pit.h"

#define UI_TIMER_MAX 16

static struct {
    int id;
    unsigned due, period;
    void (*callback)(void *);
    void *userdata;
} g_timers[UI_TIMER_MAX];
static int g_next_id = 1;

int ui_timer_start(unsigned ms, void (*callback)(void *), void *userdata,
                   int repeat)
{
    unsigned ticks = ms / 10u + (ms % 10u != 0u);     /* PIT runs at 100 Hz */
    int i;
    if (!callback)
        return 0;
    if (!ticks)
        ticks = 1u;
    for (i = 0; i < UI_TIMER_MAX; ++i)
        if (!g_timers[i].id) {
            g_timers[i].id = g_next_id++;
            g_timers[i].due = pit_get_ticks() + ticks;
            g_timers[i].period = repeat ? ticks : 0u;
            g_timers[i].callback = callback;
            g_timers[i].userdata = userdata;
            return g_timers[i].id;
        }
    return 0;
}

void ui_timer_stop(int id)
{
    int i;
    for (i = 0; id > 0 && i < UI_TIMER_MAX; ++i)
        if (g_timers[i].id == id)
            g_timers[i].id = 0;
}

int ui_timers_run(unsigned now)
{
    int i, fired = 0;
    for (i = 0; i < UI_TIMER_MAX; ++i) {
        void (*callback)(void *);
        void *userdata;
        if (!g_timers[i].id || (int)(now - g_timers[i].due) < 0)
            continue;
        callback = g_timers[i].callback;
        userdata = g_timers[i].userdata;
        if (g_timers[i].period)
            g_timers[i].due = now + g_timers[i].period;
        else
            g_timers[i].id = 0;          /* free before the call: it may restart */
        callback(userdata);
        fired = 1;
    }
    return fired;
}

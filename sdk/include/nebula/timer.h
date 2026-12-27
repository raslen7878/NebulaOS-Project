#ifndef SDK_NEBULA_TIMER_H
#define SDK_NEBULA_TIMER_H

/* Run callback(userdata) after ms milliseconds (10 ms resolution), once or
 * repeatedly. Returns an id (> 0), or 0 if all timers are in use. Timers are
 * not tied to a window: stop yours when you no longer need it. */
int  ui_timer_start(unsigned ms, void (*callback)(void *), void *userdata,
                    int repeat);
void ui_timer_stop(int id);
/* for the desktop loop: fires what is due, returns 1 if anything fired */
int  ui_timers_run(unsigned ticks);

#endif

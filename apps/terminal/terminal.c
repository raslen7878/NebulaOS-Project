/* NebulaOS graphical terminal: UI, input line, scrollback and command bridge. */

#include "terminal.h"
#include "../../include/framebuffer.h"
#include "../../include/shell.h"
#include "../../include/string.h"
#include "../../include/ui_font.h"
#include "../../include/vgacon.h"
#include "../../include/desktop.h"
#include "../../include/process.h"
#include "../../include/process_ext.h"
#include "../../include/user_console.h"
#include "../../include/fs.h"

/* core/shell.c: starts a program without waiting for it (1 started, 0 not a program, -1 failed) */
extern int shell_start_program(shell_cmd_t *cmd, int *pid_out);

#define TERM_INPUT_MAX  SHELL_MAX_CMD_LEN
#define TERM_OUTPUT_MAX 16384u
#define TERM_CAPTURE_MAX 8192
#define TERM_HISTORY_MAX 8u

#define TERM_BG       framebuffer_rgb(5u, 7u, 13u)
#define TERM_PANEL    framebuffer_rgb(10u, 13u, 22u)
#define TERM_TITLE    framebuffer_rgb(15u, 18u, 30u)
#define TERM_LINE     framebuffer_rgb(38u, 50u, 70u)
#define TERM_TEXT     framebuffer_rgb(222u, 232u, 246u)
#define TERM_MUTED    framebuffer_rgb(118u, 137u, 163u)
#define TERM_CYAN     framebuffer_rgb(48u, 221u, 245u)
#define TERM_MAGENTA  framebuffer_rgb(229u, 70u, 218u)
#define TERM_GREEN    framebuffer_rgb(98u, 226u, 171u)

static int g_open;
static uint32_t g_frame;      /* يزيد كل 100ms */
static uint32_t g_last_ms;
static uint32_t g_cur_x, g_cur_y, g_win_x, g_win_y, g_win_w, g_win_h;
static uint32_t g_scroll;     /* قداش من سطر طالعين للفوق (0 = اللخر) */
static char g_input[TERM_INPUT_MAX];
static uint32_t g_input_length;
static char g_output[TERM_OUTPUT_MAX];
static uint32_t g_output_length;
static char g_capture[TERM_CAPTURE_MAX];
static shell_cmd_t g_command;
static char g_history[TERM_HISTORY_MAX][TERM_INPUT_MAX];
static uint32_t g_history_count;
static uint32_t g_history_position;

/* المستطيل اللي يحدّدو الـ window manager (نفس النسخة اللي يرسم بيها الـ desktop).
 * كان g_rect_custom = 0 نستعملو الحساب الافتراضي متاع term_default_rect. */
static int g_rect_custom;
static uint32_t g_rect_x, g_rect_y, g_rect_w, g_rect_h;
static int g_focused = 1;

/* a user program started from this terminal (0 = none). It runs in the
   background: its output arrives through the console ring and is drained by
   terminal_app_tick(), so the desktop keeps running. */
static int g_job_pid;

/* what the last key press changed: 0 nothing, 1 only the input line, 2 the whole window.
   The desktop asks with terminal_app_take_dirty() so it repaints as little as possible. */
static int g_dirty;
static void term_window_rect(uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h);

#define TERM_MIN_W 480u
#define TERM_MIN_H 300u

/* The desktop paints the screen in 24-pixel strips and calls terminal_app_draw()
 * once per strip. Anything outside the strip being painted is thrown away by the
 * framebuffer, so do not even compute it. */
static int term_visible(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t tx, ty, tw, th;
    if (!framebuffer_target_rect(&tx, &ty, &tw, &th))
        return 1;                       /* drawing straight to the screen */
    return x < tx + tw && x + w > tx && y < ty + th && y + h > ty;
}

static uint32_t term_glyph_index(char ch)
{
    return ch >= 32 && ch <= 126 ? (uint32_t)(ch - 32) : (uint32_t)('?' - 32);
}

static uint32_t term_char_width(char ch)
{
    return ui_regular_width[term_glyph_index(ch)];
}

static uint32_t term_text_width(const char *text)
{
    uint32_t width = 0u;
    while (text && *text)
        width += term_char_width(*text++);
    return width;
}

static void term_draw_pixel(uint32_t x, uint32_t y, uint32_t color, uint32_t alpha)
{
    uint32_t under, result = 0u, shift;
    if (!alpha || x >= framebuffer_get_width() || y >= framebuffer_get_height())
        return;
    if (alpha >= 255u) {
        framebuffer_put_pixel(x, y, color);
        return;
    }
    under = framebuffer_get_pixel(x, y);    /* the strip being composed, else the screen */
    for (shift = 0u; shift < 24u; shift += 8u) {
        uint32_t a = (color >> shift) & 0xFFu;
        uint32_t b = (under >> shift) & 0xFFu;
        result |= ((a * alpha + b * (255u - alpha)) / 255u) << shift;
    }
    framebuffer_put_pixel(x, y, result);
}

static void term_draw_text(uint32_t x, uint32_t y, const char *text,
                           uint32_t max_width, uint32_t color)
{
    uint32_t used = 0u;
    if (!term_visible(x, y, max_width, UI_FONT_HEIGHT))
        return;
    while (text && *text) {
        char ch = *text++;
        uint32_t glyph, gx, gy, width;
        if (ch < 32 || ch > 126)
            ch = '?';
        glyph = term_glyph_index(ch);
        width = ui_regular_width[glyph];
        if (used + width > max_width)
            break;
        for (gy = 0u; gy < UI_FONT_HEIGHT; ++gy) {
            for (gx = 0u; gx < width; ++gx) {
                term_draw_pixel(x + used + gx, y + gy, color,
                    ui_regular_alpha[ui_regular_offset[glyph] + gy * width + gx]);
            }
        }
        used += width;
    }
}

static void term_draw_outline(uint32_t x, uint32_t y, uint32_t w,
                              uint32_t h, uint32_t color)
{
    if (w < 2u || h < 2u)
        return;
    framebuffer_fill_rect(x, y, w, 1u, color);
    framebuffer_fill_rect(x, y + h - 1u, w, 1u, color);
    framebuffer_fill_rect(x, y, 1u, h, color);
    framebuffer_fill_rect(x + w - 1u, y, 1u, h, color);
}

/* t من 0 إلى max: تدرج cyan -> magenta */
static uint32_t term_mix(uint32_t t, uint32_t max)
{
    if (!max) max = 1u;
    if (t > max) t = max;
    return framebuffer_rgb(48u + 181u * t / max,
                           221u - 151u * t / max,
                           245u - 27u * t / max);
}

static void term_gradient_line(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t i;
    if (!term_visible(x, y, w, h))
        return;
    for (i = 0u; i < w; i += 8u)
        framebuffer_fill_rect(x + i, y, w - i < 8u ? w - i : 8u, h,
                              term_mix((i + g_frame * 24u) % (2u * w) > w
                                  ? 2u * w - (i + g_frame * 24u) % (2u * w)
                                  : (i + g_frame * 24u) % (2u * w), w));
}

/* خلفية فضاء: تدرج عمودي + نجوم ثابتة (نفس الأماكن في كل رسم) */
static void term_draw_space(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t i, seed = 0x4E42554Cu, first = 0u, last;
    uint32_t tx, ty, tw, th;
    if (w < 8u || h < 8u)
        return;
    last = h;
    if (framebuffer_target_rect(&tx, &ty, &tw, &th)) {   /* only the rows inside this strip */
        if (ty + th <= y || ty >= y + h)
            return;                                      /* this strip does not touch the area */
        if (ty > y)
            first = ty - y;
        if (ty + th < y + h)
            last = ty + th - y;
    }
    for (i = first; i < last; ++i)
        framebuffer_fill_rect(x, y + i, w, 1u,
            framebuffer_rgb(7u + 15u * i / h, 9u, 20u + 18u * i / h));
    for (i = 0u; i < 110u; ++i) {
        uint32_t sx, sy, size;
        seed = seed * 1664525u + 1013904223u;
        sx = (seed >> 8) % (w - 2u);
        seed = seed * 1664525u + 1013904223u;
        sy = (seed >> 8) % (h - 2u);
        size = i % 17u == 0u ? 2u : 1u;
        if (!term_visible(x + sx, y + sy, size, size))
            continue;
        framebuffer_fill_rect(x + sx, y + sy, size, size,
            size == 2u ? term_mix(sx, w)
            : framebuffer_rgb(80u, 92u, 130u));
    }
}

/* شعار NEBULA كبير بتدرج لوني */
static void term_draw_logo(uint32_t cx, uint32_t y, uint32_t scale)
{
    const char *p = "NEBULA";
    uint32_t total = term_text_width(p) * scale + 5u * 2u * scale;
    uint32_t x = cx - total / 2u, start = x;
    if (!term_visible(x, y, total + 2u * scale, UI_FONT_HEIGHT * scale))
        return;
    for (; *p; ++p) {
        uint32_t glyph = term_glyph_index(*p), width = ui_regular_width[glyph];
        uint32_t gx, gy;
        for (gy = 0u; gy < UI_FONT_HEIGHT; ++gy)
            for (gx = 0u; gx < width; ++gx)
                if (ui_regular_alpha[ui_regular_offset[glyph] + gy * width + gx] > 100u)
                    framebuffer_fill_rect(x + gx * scale, y + gy * scale,
                        scale - 1u, scale - 1u,
                        term_mix(x + gx * scale - start, total));
        x += (width + 2u) * scale;
    }
}

static void term_append(const char *text)
{
    uint32_t length, discard;
    if (!text || !text[0])
        return;
    length = (uint32_t)strlen(text);
    if (length >= TERM_OUTPUT_MAX) {
        text += length - (TERM_OUTPUT_MAX - 1u);
        length = TERM_OUTPUT_MAX - 1u;
        g_output_length = 0u;
    } else if (g_output_length + length >= TERM_OUTPUT_MAX) {
        discard = g_output_length + length - (TERM_OUTPUT_MAX - 1u);
        memmove(g_output, g_output + discard, g_output_length - discard);
        g_output_length -= discard;
    }
    memcpy(g_output + g_output_length, text, length);
    g_output_length += length;
    g_output[g_output_length] = '\0';
}

static int term_input_is_sensitive(void)
{
    const char *command = g_input;
    while (*command == ' ' || *command == '\t')
        ++command;
    return (command[0] == 's' && command[1] == 'u' &&
            (command[2] == ' ' || command[2] == '\t')) ||
           (command[0] == 'u' && command[1] == 's' && command[2] == 'e' &&
            command[3] == 'r' && command[4] == 'a' && command[5] == 'd' &&
            command[6] == 'd' && (command[7] == ' ' || command[7] == '\t'));
}

static void term_append_prompt(void)
{
    char prompt[300];
    uint32_t used = 0u;
    const char *cwd = shell_get_current_dir();
    const char *prefix = "nebula:";
    while (*prefix && used + 1u < sizeof(prompt))
        prompt[used++] = *prefix++;
    while (cwd && *cwd && used + 1u < sizeof(prompt))
        prompt[used++] = *cwd++;
    prefix = "$ ";
    while (*prefix && used + 1u < sizeof(prompt))
        prompt[used++] = *prefix++;
    prompt[used] = '\0';
    term_append(prompt);
    term_append(term_input_is_sensitive() ? "[protected command]" : g_input);
    term_append("\n");
}

#define TERM_HISTORY_FILE "/etc/nebula/terminal.hist"

/* one command per line, oldest first */
static void term_history_save(void)
{
    static char buf[TERM_HISTORY_MAX * (TERM_INPUT_MAX + 1u)];
    uint32_t i, len, n = 0u;

    for (i = 0u; i < g_history_count; ++i) {
        len = (uint32_t)strlen(g_history[i]);
        memcpy(buf + n, g_history[i], len);
        n += len;
        buf[n++] = '\n';
    }
    (void)fs_mkdir("/etc");
    (void)fs_mkdir("/etc/nebula");
    (void)fs_write_data(TERM_HISTORY_FILE, buf, (int)n);
}

static void term_history_load(void)
{
    static char buf[TERM_HISTORY_MAX * (TERM_INPUT_MAX + 1u)];
    static int loaded;
    int fd, n, i, start = 0;

    if (loaded)
        return;
    loaded = 1;
    fd = fs_open(TERM_HISTORY_FILE);
    if (fd < 0)
        return;
    n = fs_read(fd, buf, (int)sizeof(buf));
    (void)fs_close(fd);
    for (i = 0; i < n && g_history_count < TERM_HISTORY_MAX; ++i) {
        if (buf[i] != '\n')
            continue;
        if (i > start && (uint32_t)(i - start) < TERM_INPUT_MAX) {
            memcpy(g_history[g_history_count], buf + start, (uint32_t)(i - start));
            g_history[g_history_count++][i - start] = '\0';
        }
        start = i + 1;
    }
}

static void term_remember_command(void)
{
    if (!g_input_length || term_input_is_sensitive())
        return;
    if (g_history_count == TERM_HISTORY_MAX) {
        memmove(g_history, g_history + 1,
                (TERM_HISTORY_MAX - 1u) * sizeof(g_history[0]));
        --g_history_count;
    }
    strcpy(g_history[g_history_count++], g_input);
    g_history_position = g_history_count;
    term_history_save();
}

/* Moves what the program printed into the scrollback. Returns 1 if there was something. */
static int term_drain_job_output(void)
{
    char chunk[257];
    uint32_t n, total = 0u;

    while ((n = uconsole_read(chunk, 256u)) > 0u) {
        uint32_t i, w = 0u;
        for (i = 0u; i < n; ++i) {          /* keep printable text, tabs and newlines */
            char ch = chunk[i];
            if (ch == '\r')
                continue;
            if (ch == '\t')
                ch = ' ';
            if (ch == '\n' || (ch >= 32 && ch <= 126))
                chunk[w++] = ch;
        }
        chunk[w] = '\0';
        term_append(chunk);
        total += n;
        if (total > 4096u)
            break;                          /* the rest comes next frame */
    }
    return total > 0u;
}

static void term_job_finished(int status)
{
    char text[40];
    uint32_t used = 0u, value;
    const char *prefix;
    char digits[12];
    int count = 0;

    if (g_output_length && g_output[g_output_length - 1u] != '\n')
        term_append("\n");
    if (status == 0)
        return;
    if (status >= 128 && status < 160) {
        prefix = "[killed by exception ";
        value = (uint32_t)(status - 128);
    } else {
        prefix = "[exit ";
        value = (uint32_t)status;
    }
    while (*prefix)
        text[used++] = *prefix++;
    if (!value)
        digits[count++] = '0';
    while (value) {
        digits[count++] = (char)('0' + value % 10u);
        value /= 10u;
    }
    while (count)
        text[used++] = digits[--count];
    text[used++] = ']';
    text[used++] = '\n';
    text[used] = '\0';
    term_append(text);
}

/* Kills every program started (directly or not) by the running one.
 * Returns how many there were. */
static int term_stop_children(void)
{
    int i, depth, killed = 0, pids[MAX_PROCESSES];
    int count = 0;

    for (i = 0; i < MAX_PROCESSES; i++) {
        process_t *p = &g_processes[i], *up;
        if (p->state == PROCESS_UNUSED || p->state == PROCESS_ZOMBIE)
            continue;
        for (up = p->parent, depth = 0; up && depth < MAX_PROCESSES; up = up->parent, depth++)
            if (up->pid == g_job_pid) {
                pids[count++] = p->pid;
                break;
            }
    }
    for (i = 0; i < count; i++)
        killed += process_kill(pids[i], 9) >= 0;
    return killed;
}

static void term_stop_job(void)
{
    int status = 0;

    if (!g_job_pid)
        return;
    (void)term_stop_children();
    process_kill(g_job_pid, 9);
    (void)process_wait_status(g_job_pid, &status, 0);
    g_job_pid = 0;
    g_input_length = 0u;
    g_input[0] = '\0';
    (void)term_drain_job_output();
    uconsole_flush();
}

/* A key typed while a program runs: line editing here, the program gets the
 * whole line on Enter. Ctrl+D on an empty line means end of input. */
static void term_job_key(char key)
{
    g_scroll = 0u;
    if (key == '\n' || key == '\r') {
        (void)term_drain_job_output();      /* prompt first, then the echo */
        term_append(g_input);
        term_append("\n");
        g_input[g_input_length] = '\n';
        (void)uconsole_input_push(g_input, g_input_length + 1u);
        g_input_length = 0u;
        g_input[0] = '\0';
    } else if (key == 0x04) {
        if (!g_input_length)
            uconsole_input_eof();
    } else if ((key == '\b' || key == 0x7F) && g_input_length) {
        g_input[--g_input_length] = '\0';
    } else if (key >= 0x20 && key <= 0x7E &&
               g_input_length < TERM_INPUT_MAX - 2u) {   /* room for \n */
        g_input[g_input_length++] = key;
        g_input[g_input_length] = '\0';
    }
}

static void term_run_command(void)
{
    int result, captured;
    term_append_prompt();
    if (!g_input_length) {
        g_input[0] = '\0';
        return;
    }
    term_remember_command();
    if (shell_parse(g_input, &g_command) == 0) {
        if (strcmp(g_command.cmd, "clear") == 0 ||
            strcmp(g_command.cmd, "cls") == 0) {
            g_output[0] = '\0';
            g_output_length = 0u;
        } else if (strcmp(g_command.cmd, "exit") == 0) {
            g_input[0] = '\0';
            g_input_length = 0u;
            terminal_app_close();
            return;
        } else if (strcmp(g_command.cmd, "login") == 0) {
            term_append("login: interactive login is unavailable in this window.\n");
        } else if (strcmp(g_command.cmd, "files") == 0) {
            char path[256];
            const char *cwd = shell_get_current_dir();
            const char *requested = g_command.argc > 1 ? g_command.args[1] : cwd;
            uint32_t length;
            if (g_command.argc > 2 || !requested) {
                term_append("Usage: files [folder]\n");
            } else if (requested[0] == '/') {
                if (strlen(requested) >= sizeof(path)) {
                    term_append("files: path is too long.\n");
                } else {
                    strcpy(path, requested);
                    if (desktop_open_file_manager_at(path) < 0)
                        term_append("files: folder not found.\n");
                }
            } else {
                length = (uint32_t)strlen(cwd);
                if (length + strlen(requested) + 2u > sizeof(path)) {
                    term_append("files: path is too long.\n");
                } else {
                    strcpy(path, cwd);
                    if (length > 1u && path[length - 1u] != '/')
                        path[length++] = '/';
                    strcpy(path + length, requested);
                    if (desktop_open_file_manager_at(path) < 0)
                        term_append("files: folder not found.\n");
                }
            }
        } else {
            int started, pid = 0;
            vgacon_capture_begin(g_capture, sizeof(g_capture));
            started = shell_start_program(&g_command, &pid);
            captured = vgacon_capture_end();
            if (started != 0) {                 /* program (or its error message) */
                if (captured > 0) {
                    g_capture[captured] = '\0';
                    term_append(g_capture);
                }
                if (started > 0) {
                    uconsole_flush();
                    g_job_pid = pid;
                }
                g_input_length = 0u;
                g_input[0] = '\0';
                return;
            }
            vgacon_capture_begin(g_capture, sizeof(g_capture));
            result = shell_execute(&g_command);
            captured = vgacon_capture_end();
            if (captured > 0) {
                g_capture[captured] = '\0';
                term_append(g_capture);
                if (g_capture[captured - 1] != '\n')
                    term_append("\n");
                if (strcmp(g_command.cmd, "help") == 0)
                    term_append("Terminal commands: files [folder], clear, exit.\n");
            } else if (result < 0) {
                term_append("Command failed.\n");
            }
        }
    }
    g_input_length = 0u;
    g_input[0] = '\0';
}

void terminal_app_open(void)
{
    if (!g_open) {
        g_open = 1;
        g_focused = 1;
        g_input_length = 0u;
        g_input[0] = '\0';
        term_history_load();
        g_history_position = g_history_count;
        if (!g_output_length) {
            term_append("Type 'help' for shell commands; 'files [folder]' opens File Manager.\n\n");
        }
    }
}

void terminal_app_close(void)
{
    term_stop_job();
    g_open = 0;
    g_rect_custom = 0;   /* الفتحة الجاية تبدا بالمستطيل الافتراضي */
}

int terminal_app_is_open(void)
{
    return g_open;
}

/* returns 0 = nothing to do, 1 = only the animation (cursor, gradient lines)
 * needs repainting, 2 = the text changed (program output / program finished):
 * the whole window must be redrawn */
int terminal_app_tick(uint32_t now_ms)
{
    int redraw = 0;

    if (g_open && g_job_pid) {
        int status = 0;
        if (term_drain_job_output())
            redraw = 1;
        if (process_wait_status(g_job_pid, &status, WNOHANG) == g_job_pid) {
            (void)term_drain_job_output();
            g_job_pid = 0;
            g_input_length = 0u;            /* unsent input is dropped */
            g_input[0] = '\0';
            term_job_finished(status);
            redraw = 1;
        }
        if (redraw) {
            g_scroll = 0u;
            return 2;
        }
    }
    if (!g_open || now_ms - g_last_ms < 100u)
        return redraw;
    g_last_ms = now_ms;
    ++g_frame;
    return 1; /* لازم تعاود ترسم */
}

void terminal_app_handle_key(char key)
{
    int input_only = 0;
    uint32_t old_scroll;

    if (!g_open)
        return;
    g_dirty = 2;
    if (g_job_pid && key == 0x03 && term_stop_children()) {
        term_append("^C\n");             /* a shell keeps running */
        return;
    }
    if (g_job_pid && key == 0x03) {     /* Ctrl+C stops the running program */
        term_stop_job();
        term_append("^C\n");
        g_scroll = 0u;
        return;
    }
    if (g_job_pid && key != 0x15 && key != 0x1B && key != 0x0C &&
        !(key == 0x04 && g_scroll)) {   /* typing goes to the program */
        term_job_key(key);
        return;
    }
    if (key == 0x15) {            /* Ctrl+U: للفوق */
        g_scroll += 8u;
        return;
    }
    if (key == 0x04) {            /* Ctrl+D: للوطا */
        g_scroll = g_scroll > 8u ? g_scroll - 8u : 0u;
        return;
    }
    old_scroll = g_scroll;
    g_scroll = 0u;                /* أي زر آخر يرجعك للخر */
    if (key == 0x1B) {
        terminal_app_close();
    } else if (key == 0x0C) {
        g_output[0] = '\0';
        g_output_length = 0u;
    } else if (key == 0x10) {
        if (g_history_position > 0u) {
            --g_history_position;
            strcpy(g_input, g_history[g_history_position]);
            g_input_length = (uint32_t)strlen(g_input);
        }
        input_only = 1;
    } else if (key == 0x0E) {
        if (g_history_position < g_history_count)
            ++g_history_position;
        if (g_history_position == g_history_count) {
            g_input[0] = '\0';
            g_input_length = 0u;
        } else {
            strcpy(g_input, g_history[g_history_position]);
            g_input_length = (uint32_t)strlen(g_input);
        }
        input_only = 1;
    } else if (key == '\n' || key == '\r') {
        term_run_command();
    } else if ((key == '\b' || key == 0x7F) && g_input_length) {
        g_input[--g_input_length] = '\0';
        input_only = 1;
    } else if (key >= 0x20 && key <= 0x7E &&
               g_input_length < TERM_INPUT_MAX - 1u) {
        g_input[g_input_length++] = key;
        g_input[g_input_length] = '\0';
        g_history_position = g_history_count;
        input_only = 1;
    }
    if (input_only && !old_scroll)
        g_dirty = 1;                    /* only the input line changed */
}

/* The area the last key press changed (always sets the rectangle). */
int terminal_app_take_dirty(uint32_t *rx, uint32_t *ry, uint32_t *rw, uint32_t *rh)
{
    uint32_t x, y, w, h;
    term_window_rect(&x, &y, &w, &h);
    if (g_dirty == 1 && h > 120u) {     /* separator line + input band, above the footer */
        *rx = x + 1u; *ry = y + h - 68u; *rw = w - 2u; *rh = 40u;
    } else {
        *rx = x; *ry = y; *rw = w; *rh = h;
    }
    g_dirty = 0;
    return 1;
}

static int term_contains(const char *text, const char *word)
{
    uint32_t n = (uint32_t)strlen(word);
    for (; *text; ++text)
        if (strlen(text) >= n && memcmp(text, word, n) == 0)
            return 1;
    return 0;
}

static void term_flush_display_line(const char *line, uint32_t length,
                                    uint32_t row, uint32_t first_row,
                                    uint32_t visible_rows, uint32_t x,
                                    uint32_t y, uint32_t max_width)
{
    char buffer[256];
    if (row < first_row || row >= first_row + visible_rows)
        return;
    if (length >= sizeof(buffer))
        length = sizeof(buffer) - 1u;
    memcpy(buffer, line, length);
    buffer[length] = '\0';
    y += (row - first_row) * 18u;
    if (length >= 7u && memcmp(buffer, "nebula:", 7u) == 0) {
        framebuffer_fill_rect(x - 10u, y, 3u, 15u, TERM_MAGENTA);
        term_draw_text(x, y, buffer, max_width, TERM_CYAN);
    } else if (term_contains(buffer, "failed") || term_contains(buffer, "not found") ||
               term_contains(buffer, "Usage:")) {
        term_draw_text(x, y, buffer, max_width, TERM_MAGENTA);
    } else {
        term_draw_text(x, y, buffer, max_width, TERM_TEXT);
    }
}

static uint32_t term_total_output_rows(uint32_t max_width)
{
    uint32_t i, rows = 0u, used = 0u;
    for (i = 0u; i < g_output_length; ++i) {
        char ch = g_output[i];
        uint32_t width;
        if (ch == '\r')
            continue;
        if (ch == '\n') {
            ++rows;
            used = 0u;
            continue;
        }
        if (ch < 32 || ch > 126)
            ch = '?';
        width = term_char_width(ch);
        if (used && used + width > max_width) {
            ++rows;
            used = 0u;
        }
        used += width;
    }
    if (used || (g_output_length && g_output[g_output_length - 1u] != '\n'))
        ++rows;
    return rows;
}

static void term_draw_output(uint32_t x, uint32_t y, uint32_t max_width,
                             uint32_t visible_rows)
{
    char line[256];
    uint32_t i, length = 0u, row = 0u, used = 0u;
    uint32_t total = term_total_output_rows(max_width);
    uint32_t hidden = total > visible_rows ? total - visible_rows : 0u;
    uint32_t first_row;
    if (g_scroll > hidden)
        g_scroll = hidden;
    first_row = hidden - g_scroll;
    if (hidden) {   /* scrollbar */
        uint32_t track = visible_rows * 18u;
        uint32_t thumb = track * visible_rows / total;
        if (thumb < 16u) thumb = 16u;
        if (thumb > track) thumb = track;
        framebuffer_fill_rect(x + max_width + 10u,
            y + (track - thumb) * first_row / hidden, 4u, thumb,
            g_scroll ? TERM_MAGENTA : TERM_LINE);
    }
    for (i = 0u; i < g_output_length; ++i) {
        char ch = g_output[i];
        uint32_t width;
        if (ch == '\r')
            continue;
        if (ch == '\n') {
            term_flush_display_line(line, length, row++, first_row,
                                    visible_rows, x, y, max_width);
            length = 0u;
            used = 0u;
            continue;
        }
        if (ch < 32 || ch > 126)
            ch = '?';
        width = term_char_width(ch);
        if ((used && used + width > max_width) || length + 1u >= sizeof(line)) {
            term_flush_display_line(line, length, row++, first_row,
                                    visible_rows, x, y, max_width);
            length = 0u;
            used = 0u;
        }
        line[length++] = ch;
        used += width;
    }
    if (length)
        term_flush_display_line(line, length, row, first_row,
                                visible_rows, x, y, max_width);
}

static void term_default_rect(uint32_t *x, uint32_t *y,
                              uint32_t *w, uint32_t *h)
{
    uint32_t screen_w = framebuffer_get_width();
    uint32_t screen_h = framebuffer_get_height();
    *w = screen_w > 64u ? screen_w - 64u : screen_w;
    if (*w > 1120u) *w = 1120u;
    *h = screen_h > 150u ? screen_h - 150u : screen_h;
    if (*h > 660u) *h = 660u;
    *x = (screen_w - *w) / 2u;
    *y = 50u + (screen_h > *h + 140u ?
                (screen_h - *h - 140u) / 2u : 0u);
}

static void term_window_rect(uint32_t *x, uint32_t *y,
                             uint32_t *w, uint32_t *h)
{
    if (g_rect_custom) {
        *x = g_rect_x; *y = g_rect_y; *w = g_rect_w; *h = g_rect_h;
        return;
    }
    term_default_rect(x, y, w, h);
}

void terminal_app_get_rect(uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h)
{
    uint32_t rx, ry, rw, rh;
    term_window_rect(&rx, &ry, &rw, &rh);
    if (x) *x = rx;
    if (y) *y = ry;
    if (w) *w = rw;
    if (h) *h = rh;
}

void terminal_app_set_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    if (w < TERM_MIN_W) w = TERM_MIN_W;
    if (h < TERM_MIN_H) h = TERM_MIN_H;
    g_rect_x = x; g_rect_y = y; g_rect_w = w; g_rect_h = h;
    g_rect_custom = 1;
    /* الـ cursor يتحسب من جديد في أول terminal_app_draw */
    g_win_w = 0u;
}

void terminal_app_set_focused(int focused)
{
    g_focused = focused != 0;
}

void terminal_app_handle_click(uint32_t px, uint32_t py)
{
    uint32_t x, y, w, h;
    if (!g_open)
        return;
    term_window_rect(&x, &y, &w, &h);
    if (py >= y && py < y + 40u && px >= x + w - 40u && px < x + w)
        terminal_app_close();
}

/* الأنيميشن: cursor والخطوط المتدرجة برك (بلا إعادة رسم الكل) */
static void term_draw_cursor_blink(void)
{
    framebuffer_fill_rect(g_cur_x, g_cur_y, 8u, 15u,
                          g_focused && g_frame % 10u < 6u ? TERM_GREEN : TERM_BG);
}

void terminal_app_draw_anim(void)
{
    if (!g_open || !g_win_w)
        return;
    term_gradient_line(g_win_x, g_win_y, g_win_w, 3u);
    term_gradient_line(g_win_x, g_win_y + g_win_h - 2u, g_win_w, 2u);
    term_draw_cursor_blink();
}

void terminal_app_draw(void)
{
    uint32_t x, y, w, h, content_y, content_bottom, output_rows;
    char prompt[300];
    char masked_input[TERM_INPUT_MAX];
    const char *visible_input = g_input;
    const char *cwd, *prefix;
    uint32_t used = 0u, max_width, prompt_width, input_start = 0u;
    if (!g_open || !framebuffer_is_available())
        return;
    term_window_rect(&x, &y, &w, &h);
    framebuffer_fill_rect(x + 5u, y + 8u, w, h, framebuffer_rgb(0u, 0u, 0u));
    framebuffer_fill_rect(x, y, w, h, TERM_PANEL);
    term_draw_outline(x, y, w, h, g_focused ? TERM_CYAN : TERM_LINE);
    framebuffer_fill_rect(x + 1u, y + 1u, w - 2u, 38u, TERM_TITLE);
    term_gradient_line(x, y, w, 3u);
    term_gradient_line(x, y + h - 2u, w, 2u);
    framebuffer_fill_rect(x + 1u, y + 39u, w - 2u, 1u, TERM_LINE);
    framebuffer_fill_rect(x + w - 36u, y + 12u, 18u, 18u, TERM_TITLE);
    {
        uint32_t d;
        for (d = 0u; d < 9u; ++d) {
            framebuffer_fill_rect(x + w - 32u + d, y + 16u + d,
                                  2u, 2u, TERM_MAGENTA);
            framebuffer_fill_rect(x + w - 22u - d, y + 16u + d,
                                  2u, 2u, TERM_MAGENTA);
        }
    }
    term_draw_text(x + 18u, y + 12u, "Nebula Terminal", w > 300u ? w - 300u : 0u,
                   g_focused ? TERM_TEXT : TERM_MUTED);
    if (w > 600u)
        term_draw_text(x + w - 270u, y + 12u, shell_get_current_dir(),
                       220u, TERM_MUTED);

    content_y = y + 54u;
    content_bottom = y + h - 76u;
    max_width = w - 44u;
    output_rows = content_bottom > content_y
                      ? (content_bottom - content_y) / 18u : 1u;
    term_draw_space(x + 1u, y + 40u, w - 2u, h - 108u);
    if (term_total_output_rows(max_width) <= 2u && h > 360u && w > 500u) {
        term_draw_logo(x + w / 2u, y + h / 2u - 70u, 6u);
        term_draw_text(x + w / 2u - term_text_width("your system, your universe") / 2u,
                       y + h / 2u + 40u, "your system, your universe",
                       max_width, TERM_MUTED);
    }
    term_draw_output(x + 22u, content_y, max_width, output_rows);

    framebuffer_fill_rect(x + 1u, y + h - 68u, w - 2u, 1u, TERM_LINE);
    framebuffer_fill_rect(x + 1u, y + h - 67u, w - 2u, 39u, TERM_BG);
    cwd = shell_get_current_dir();
    prefix = cwd ? cwd : "/";
    while (*prefix && used + 1u < sizeof(prompt) - 4u)
        prompt[used++] = *prefix++;
    prefix = "  > ";
    while (*prefix)
        prompt[used++] = *prefix++;
    prompt[used] = '\0';
    {
        uint32_t badge = term_text_width("nebula") + 20u;
        framebuffer_fill_rect(x + 14u, y + h - 59u, badge, 23u, TERM_CYAN);
        term_draw_text(x + 24u, y + h - 55u, "nebula", badge, TERM_BG);
        term_draw_text(x + 24u + badge, y + h - 55u, prompt, max_width / 2u, TERM_CYAN);
        prompt_width = badge + 4u + (term_text_width(prompt) < max_width / 2u
                           ? term_text_width(prompt) : max_width / 2u);
    }
    if (term_input_is_sensitive()) {
        uint32_t i;
        for (i = 0u; i < g_input_length; ++i)
            masked_input[i] = '*';
        masked_input[g_input_length] = '\0';
        visible_input = masked_input;
    }
    if (prompt_width + term_text_width(visible_input) > max_width) {
        while (visible_input[input_start] &&
               prompt_width + term_text_width(visible_input + input_start) > max_width - 14u)
            ++input_start;
    }
    term_draw_text(x + 20u + prompt_width, y + h - 55u,
                   visible_input + input_start,
                   max_width > prompt_width ? max_width - prompt_width : 0u,
                   TERM_TEXT);
    g_win_x = x; g_win_y = y; g_win_w = w; g_win_h = h;
    g_cur_x = x + 20u + prompt_width + term_text_width(visible_input + input_start);
    g_cur_y = y + h - 55u;
    term_draw_cursor_blink();
    framebuffer_fill_rect(x + 1u, y + h - 28u, w - 2u, 27u, TERM_TITLE);
    term_draw_text(x + 18u, y + h - 22u,
                   g_job_pid
                       ? "Program running   Enter Send   Ctrl+D End input   Ctrl+C Stop"
                       : "Enter Run   Ctrl+P/N History   Ctrl+U/D Scroll   Ctrl+L Clear   Esc Close",
                   w - 36u, TERM_MUTED);
}

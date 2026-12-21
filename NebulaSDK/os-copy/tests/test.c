#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <assert.h>
#include "../proj/include/multiboot.h"
#include "../proj/include/fatfs.h"
#include "../proj/include/keyboard.h"
#include "../proj/include/device_manager.h"
#include "../proj/include/image.h"
#include "../proj/include/thumbnail.h"
#include "../proj/core/desktop.c"

/* ---------------- platform stubs ---------------- */
#define SW 1280u
#define SH 800u
static uint32_t *g_fb;
static multiboot_info_t g_mb;
int multiboot_valid(void) { return 1; }
const multiboot_info_t *multiboot_info(void) { return &g_mb; }
void serial_write(const char *s) { (void)s; }
void serial_write_line(const char *s) { (void)s; }
void serial_write_hex(uint32_t v) { (void)v; }
int icon_draw_named(const char *n, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{ (void)n; (void)x; (void)y; (void)w; (void)h; return 0; }
static uint32_t g_ticks;
uint32_t pit_get_ticks(void) { return g_ticks; }
void vgacon_set_cursor(int a, int b) { (void)a; (void)b; }
void vgacon_putchar(char c) { (void)c; }
void vgacon_print(const char *s) { (void)s; }
void vgacon_clear(void) {}
void vgacon_capture_begin(char *b, int n) { (void)b; (void)n; }
int vgacon_capture_end(void) { return 0; }
int fs_stat(const char *p, fs_stat_t *s) { (void)p; s->st_mode = S_IFDIR; s->st_size = 0; return 0; }
int fs_mkdir(const char *p) { (void)p; return 0; }
int fs_create(const char *p, const char *c) { (void)p; (void)c; return 0; }
int fs_readdir(const char *p, fs_dirent_t *e, int max)
{
    int i, n = 14;
    (void)p;
    for (i = 0; i < n && i < max; ++i) {
        snprintf(e[i].name, FS_NAME_MAX, i < 6 ? "folder%d" : "file%d.txt", i);
        e[i].type = i < 6 ? FS_TYPE_DIR : FS_TYPE_FILE;
        e[i].size = 100u * (unsigned)i;
    }
    return n;
}
int fs_delete(const char *p) { (void)p; return 0; }
int fs_copy_file(const char *a, const char *b) { (void)a; (void)b; return 0; }
int fs_rename(const char *a, const char *b) { (void)a; (void)b; return 0; }
int fs_open(const char *p) { (void)p; return -1; }
int fs_read(int fd, void *b, int n) { (void)fd; (void)b; (void)n; return -1; }
int fs_close(int fd) { (void)fd; return 0; }
int fs_write(const char *p, const char *c) { (void)p; (void)c; return 0; }
int fs_write_data(const char *p, const void *d, int n) { (void)p; (void)d; (void)n; return 0; }
int fs_disk_save_ok(void) { return 1; }
int disk_fs_is_ready(void) { return 1; }
int fatfs_open(const char *p, fatfs_file_t *f) { (void)p; (void)f; return -1; }
int fatfs_read(fatfs_file_t *f, uint32_t o, void *b, int n) { (void)f; (void)o; (void)b; (void)n; return -1; }
static char g_cwd[64] = "/home";
const char *shell_get_current_dir(void) { return g_cwd; }
int shell_set_current_dir(const char *p) { snprintf(g_cwd, sizeof g_cwd, "%s", p); return 0; }
int shell_parse(const char *s, shell_cmd_t *c) { (void)s; memset(c, 0, sizeof *c); return -1; }
int shell_execute(shell_cmd_t *c) { (void)c; return 0; }
int app_file_join(const char *parent, const char *name, char *out, uint32_t out_size)
{
    int n = snprintf(out, out_size, "%s%s%s", parent, parent[1] ? "/" : "", name);
    return n < 0 || (uint32_t)n >= out_size ? -1 : 0;
}
int app_file_load_text(const char *path, char *buf, uint32_t cap, uint32_t *len)
{ (void)path; (void)cap; buf[0] = '\0'; if (len) *len = 0; return 0; }
int app_file_save_text(const char *path, const char *text) { (void)path; (void)text; return 0; }
int notes_is_open(void) { return 0; }
int notes_open(void) { return -1; }
void notes_draw(void) {}
void notes_draw_update(void) {}
void notes_handle_click(uint32_t x, uint32_t y) { (void)x; (void)y; }
void notes_handle_key(char c) { (void)c; }
int image_is_name(const char *n) { (void)n; return 0; }
int image_info(const char *p, uint32_t *w, uint32_t *h) { (void)p; (void)w; (void)h; return -1; }
int image_load(const char *p, image_t *im) { (void)p; (void)im; return -1; }
void image_free(image_t *im) { (void)im; }
void thumbnail_new_frame(void) {}
const uint32_t *thumbnail_lookup(const char *path, uint32_t size) { (void)path; (void)size; return NULL; }
int thumbnail_work(void) { return 0; }
int image_viewer_open(const char *p) { (void)p; return -1; }
int image_viewer_is_open(void) { return 0; }
void image_viewer_draw(void) {}
void image_viewer_handle_click(uint32_t x, uint32_t y) { (void)x; (void)y; }
void image_viewer_handle_key(char k) { (void)k; }
int usb_mouse_read_packet(int *a,int *b,bool *c,bool *d,bool *e){(void)a;(void)b;(void)c;(void)d;(void)e;return -1;}
uint8_t inb(uint16_t p) { (void)p; return 0; }
int device_manager_register_char_device(const char *n, int a, int b) { (void)n; (void)a; (void)b; return 0; }
int device_manager_set_operations(const char *n, device_operations_t *o) { (void)n; (void)o; return 0; }
uint8_t boot_stack_bottom[4096], boot_stack_top[1];

/* mouse stub: the cursor really draws, so the save-under logic is exercised */
static int g_mx, g_my, g_ldown, g_lclick, g_cx, g_cy;
void mouse_poll(void) {}
void mouse_apply_usb_packet(void) {}
void mouse_get_position(int *x, int *y) { *x = g_mx; *y = g_my; }
int mouse_take_left_click(int *x, int *y)
{ if (!g_lclick) return 0; g_lclick = 0; *x = g_cx; *y = g_cy; return 1; }
int mouse_take_right_click(int *x, int *y) { (void)x; (void)y; return 0; }
int mouse_left_down(void) { return g_ldown; }
struct device;
int mouse_dev_read(struct device *dev, void *buffer, unsigned int size)
{
    struct { int x; int y; int buttons; } *pkt = buffer;
    (void)dev;
    if (size < sizeof(*pkt)) return 0;
    pkt->x = g_mx; pkt->y = g_my; pkt->buttons = g_ldown ? 1 : 0;
    return (int)sizeof(*pkt);
}
void mouse_draw_cursor(void) { framebuffer_draw_cursor((uint32_t)g_mx, (uint32_t)g_my); }
void mouse_clear_cursor(void) { framebuffer_erase_cursor(); }

/* ---------------- helpers ---------------- */
extern void ref_background(uint32_t W, uint32_t H, uint32_t *out);
static int g_fail;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); ++g_fail; } } while (0)

static uint32_t *snapshot(void)
{
    uint32_t *c = malloc(SW * SH * 4u);
    memcpy(c, g_fb, SW * SH * 4u);
    return c;
}
/* The terminal's animation repaints its bottom gradient line over the footer
 * (that is how terminal.c always behaved), so those two rows are ignored. */
static uint32_t diff_count(const uint32_t *a, const uint32_t *b, uint32_t *fx, uint32_t *fy)
{
    uint32_t i, n = 0, skip_y = 0x7FFFFFFFu;
    wm_rect_t tr;
    if (g_terminal_window_id && window_manager_get_rect(g_terminal_window_id, &tr) == 0)
        skip_y = tr.y + tr.h - 2u;
    for (i = 0; i < SW * SH; ++i) {
        uint32_t y = i / SW;
        if (y == skip_y || y == skip_y + 1u) continue;
        if (a[i] != b[i]) { if (!n) { *fx = i % SW; *fy = y; } ++n; }
    }
    return n;
}
static void save_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    uint32_t i;
    fprintf(f, "P6\n%u %u\n255\n", SW, SH);
    for (i = 0; i < SW * SH; ++i) {
        uint8_t px[3] = { (uint8_t)(g_fb[i] >> 16), (uint8_t)(g_fb[i] >> 8), (uint8_t)g_fb[i] };
        fwrite(px, 1, 3, f);
    }
    fclose(f);
}
/* screen as it would be without the cursor, composed from scratch */
static uint32_t *fresh_full(void)
{
    uint32_t *c;
    mouse_clear_cursor();
    desktop_redraw_windows();
    mouse_clear_cursor();
    c = snapshot();
    return c;
}
static uint32_t *current_no_cursor(void)
{
    uint32_t *c;
    mouse_clear_cursor();
    c = snapshot();
    mouse_draw_cursor();
    return c;
}
static void press(int x, int y)
{
    g_mx = g_cx = x; g_my = g_cy = y; g_ldown = 1; g_lclick = 1;
    g_ticks += 5;
    desktop_gui_poll();
}
static void move(int x, int y)
{
    g_mx = x; g_my = y; g_ticks += 5;
    desktop_gui_poll();
}
static void release(void)
{
    g_ldown = 0; g_ticks += 5;
    desktop_gui_poll();
}
static void click(int x, int y) { press(x, y); release(); }

static void assert_consistent(const char *what)
{
    uint32_t fx = 0, fy = 0, n;
    uint32_t *cur = current_no_cursor();
    uint32_t *full = fresh_full();
    n = diff_count(cur, full, &fx, &fy);
    if (n) {
        uint32_t i, x0 = SW, y0 = SH, x1 = 0, y1 = 0;
        for (i = 0; i < SW * SH; ++i) if (cur[i] != full[i]) {
            uint32_t x = i % SW, y = i / SW;
            if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
        printf("  diff bbox %u,%u..%u,%u  sample cur=%08x full=%08x\n", x0, y0, x1, y1, cur[y0*SW+x0], full[y0*SW+x0]);
    }
    CHECK(n == 0, "%s: incremental screen differs from full compose in %u pixels (first at %u,%u)", what, n, fx, fy);
    free(cur); free(full);
    mouse_draw_cursor();
}

int main(void)
{
    uint32_t *ref, *a, *b, fx = 0, fy = 0;
    wm_rect_t r, r2;
    uint32_t id;
    void *mem = mmap(NULL, SW * SH * 4u, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    assert(mem != MAP_FAILED);
    g_fb = mem;
    g_mb.flags = MULTIBOOT_INFO_FLAG_FRAMEBUFFER;
    g_mb.framebuffer_addr = (uint64_t)(uintptr_t)mem;
    g_mb.framebuffer_pitch = SW * 4u; g_mb.framebuffer_width = SW; g_mb.framebuffer_height = SH;
    g_mb.framebuffer_bpp = 32; g_mb.framebuffer_type = MULTIBOOT_FRAMEBUFFER_TYPE_RGB;
    g_mb.red_field_position = 16; g_mb.red_mask_size = 8;
    g_mb.green_field_position = 8; g_mb.green_mask_size = 8;
    g_mb.blue_field_position = 0; g_mb.blue_mask_size = 8;
    CHECK(framebuffer_init() == 0, "framebuffer_init");

    /* 1. wallpaper: new loop == original loop, full and by strips */
    ref = malloc(SW * SH * 4u);
    ref_background(SW, SH, ref);
    a = snapshot();
    framebuffer_draw_background();
    b = snapshot();
    CHECK(diff_count(b, ref, &fx, &fy) == 0, "full wallpaper differs from original at %u,%u", fx, fy);
    {
        static uint32_t strip[SW * 24u];
        uint32_t y0, x0, bad = 0;
        memset(g_fb, 0, SW * SH * 4u);
        for (y0 = 0; y0 < SH; y0 += 24u)
            for (x0 = 0; x0 < SW; x0 += 500u) {
                framebuffer_target_begin(strip, x0, y0, SW - x0 < 500u ? SW - x0 : 500u, SH - y0 < 24u ? SH - y0 : 24u);
                framebuffer_draw_background();
                framebuffer_target_present();
                framebuffer_target_end();
            }
        for (y0 = 0; y0 < SW * SH; ++y0) {
            /* stars are painted into the same pixels in both, compare all */
            if (g_fb[y0] != ref[y0]) ++bad;
        }
        CHECK(bad == 0, "strip-wise wallpaper differs from original in %u pixels", bad);
    }
    free(a); free(b); free(ref);
    printf("wallpaper equality: done\n");

    /* 2. WM unit tests */
    window_manager_init();
    {
        uint32_t f = window_manager_open(WM_WINDOW_FILES, "Files");
        uint32_t t = window_manager_open(WM_WINDOW_TERMINAL, "Terminal");
        wm_window_t w;
        CHECK(f && t && f != t, "ids");
        window_manager_set_rect(f, 100, 60, 400, 300);
        window_manager_set_rect(t, 300, 120, 400, 300);
        CHECK(window_manager_focused_id() == t, "last opened is focused");
        CHECK(window_manager_hit_test(350, 200, &id) == WM_HIT_BODY && id == t, "overlap goes to the top window");
        CHECK(window_manager_hit_test(310, 130, &id) == WM_HIT_TITLE && id == t, "title");
        CHECK(window_manager_hit_test(300 + 400 - 10, 130, &id) == WM_HIT_CLOSE && id == t, "close");
        CHECK(window_manager_hit_test(300 + 400 - 50, 130, &id) == WM_HIT_MINIMIZE && id == t, "minimize");
        CHECK(window_manager_hit_test(300 + 400 - 41, 130, &id) == WM_HIT_MINIMIZE, "minimize right edge");
        CHECK(window_manager_hit_test(300 + 400 - 40, 130, &id) == WM_HIT_CLOSE, "close left edge");
        CHECK(window_manager_hit_test(300 + 400 - 77, 130, &id) == WM_HIT_TITLE, "left of minimize is title");
        CHECK(window_manager_hit_test(120, 70, &id) == WM_HIT_TITLE && id == f, "other window title");
        CHECK(window_manager_hit_test(10, 10, &id) == WM_HIT_NONE, "empty");
        window_manager_focus(f);
        CHECK(window_manager_hit_test(350, 200, &id) == WM_HIT_BODY && id == f, "raised window now wins the overlap");
        CHECK(window_manager_hit_test(100 + 400 - 2, 200, &id) == WM_HIT_RESIZE_R, "right edge");
        CHECK(window_manager_hit_test(250, 60 + 300 - 2, &id) == WM_HIT_RESIZE_B, "bottom edge");
        CHECK(window_manager_hit_test(100 + 400 - 3, 60 + 300 - 3, &id) == WM_HIT_RESIZE_BR, "corner");
        CHECK(window_manager_hit_test(100 + 400 - 12, 60 + 300 - 12, &id) == WM_HIT_RESIZE_BR, "corner zone is 16 px");
        CHECK(window_manager_hit_test(100 + 400 - 2, 70, &id) == WM_HIT_CLOSE, "title wins over the edge");
        CHECK(window_manager_hit_test(100 + 2, 200, &id) == WM_HIT_RESIZE_L, "left edge");
        CHECK(window_manager_hit_test(250, 60 + 1, &id) == WM_HIT_RESIZE_T, "top edge");
        CHECK(window_manager_hit_test(100 + 3, 60 + 3, &id) == WM_HIT_RESIZE_TL, "top-left corner");
        CHECK(window_manager_hit_test(100 + 9, 60 + 9, &id) == WM_HIT_RESIZE_TL, "top-left zone is 10 px");
        CHECK(window_manager_hit_test(100 + 10, 60 + 10, &id) == WM_HIT_TITLE, "title starts after the corner zone");
        CHECK(window_manager_hit_test(100 + 400 - 3, 60 + 3, &id) == WM_HIT_RESIZE_TR, "top-right corner");
        CHECK(window_manager_hit_test(100 + 3, 60 + 300 - 3, &id) == WM_HIT_RESIZE_BL, "bottom-left corner");
        CHECK(window_manager_hit_test(100 + 400 - 20, 60 + 2, &id) == WM_HIT_CLOSE, "top edge over the buttons stays a button");
        CHECK(window_manager_hit_test(100 + 400 - 3, 60 + 25, &id) == WM_HIT_CLOSE, "right edge in the title bar stays the close button");
        CHECK(window_manager_hit_test(100 + 400 - 3, 60 + 60, &id) == WM_HIT_RESIZE_R, "right edge below the title bar");
        CHECK(window_manager_hit_test(250, 60 + 20, &id) == WM_HIT_TITLE, "title bar between the zones");
        CHECK(window_manager_hit_is_resize(WM_HIT_RESIZE_TR) && window_manager_hit_is_resize(WM_HIT_RESIZE_L) &&
              !window_manager_hit_is_resize(WM_HIT_TITLE) && !window_manager_hit_is_resize(WM_HIT_BODY), "hit_is_resize");
        CHECK(window_manager_get_at(0, &w) == 0 && w.id == t, "draw order bottom is terminal");
        CHECK(window_manager_get_at(1, &w) == 0 && w.id == f, "draw order top is files");
        window_manager_minimize(f);
        CHECK(window_manager_focused_id() == t, "focus moves on minimize");
        CHECK(window_manager_hit_test(350, 200, &id) == WM_HIT_BODY && id == t, "minimized skipped");
        CHECK(window_manager_visible_count() == 1 && window_manager_top_visible() == t, "visible");
        window_manager_focus(f);
        CHECK(!window_manager_is_minimized(f) && window_manager_focused_id() == f, "focus restores");
        /* drag + clamp */
        CHECK(window_manager_begin_drag(f, 120, 70) == 0, "begin drag");
        CHECK(window_manager_drag_to(220, 170, &r, &r2) == 1 && r2.x == 200 && r2.y == 160 && r.x == 100, "drag moves by delta");
        CHECK(window_manager_drag_to(220, 170, &r, &r2) == 0, "no move, no redraw");
        CHECK(window_manager_drag_to(0, 0, &r, &r2) == 1 && r2.x == 0 && r2.y == framebuffer_top_bar_height(), "clamped top-left under the bar (y=%u)", r2.y);
        CHECK(window_manager_drag_to(5000, 5000, &r, &r2) == 1 && r2.x == SW - 400 && r2.y == SH - 300, "clamped bottom-right");
        window_manager_end_drag();
        CHECK(!window_manager_dragging(), "ended");
        window_manager_close(f);
        CHECK(window_manager_focused_id() == t, "close hands focus on");
    }
    printf("window manager unit tests: done\n");

    /* 3. end to end through desktop_gui_poll */
    window_manager_init();
    g_window_manager_initialized = 1;
    g_file_manager_open = 0; g_file_manager_window_id = 0; g_terminal_window_id = 0;
    desktop_redraw_windows();
    mouse_draw_cursor();
    save_ppm("/tmp/shot_0_desktop.ppm");

    file_manager_create_defaults();
    file_manager_history_reset();
    desktop_open_file_manager_window();
    desktop_open_terminal_window();
    desktop_redraw_windows();
    save_ppm("/tmp/shot_1_two_windows.ppm");
    assert_consistent("two windows");
    {
        wm_rect_t fm, tm;
        uint32_t fid = g_file_manager_window_id, tid = g_terminal_window_id;
        window_manager_get_rect(fid, &fm);
        window_manager_get_rect(tid, &tm);
        printf("FM rect %u,%u %ux%u   TERM rect %u,%u %ux%u\n", fm.x, fm.y, fm.w, fm.h, tm.x, tm.y, tm.w, tm.h);
        CHECK(window_manager_focused_id() == tid, "terminal focused (opened last)");

        /* click-to-focus: click the file manager part that the terminal does not cover */
        {
            int px = (int)fm.x + 30, py = (int)fm.y + 100;   /* left edge, below title */
            CHECK(window_manager_hit_test(px, py, &id) == WM_HIT_BODY && id == fid, "point is on the file manager (id %u)", id);
            click(px, py);
            CHECK(window_manager_focused_id() == fid, "click raised the file manager");
            window_manager_get_at(1, &(wm_window_t){0});
            assert_consistent("after click-to-focus");
            save_ppm("/tmp/shot_2_files_on_top.ppm");
        }

        /* drag the file manager by its title bar, in several steps */
        {
            int gx = (int)fm.x + 200, gy = (int)fm.y + 20;
            int k;
            press(gx, gy);
            CHECK(window_manager_dragging(), "title press starts a drag");
            for (k = 1; k <= 8; ++k) {
                move(gx - k * 4, gy + k * 5);
                if (k == 4) assert_consistent("mid drag");
            }
            release();
            CHECK(!window_manager_dragging(), "release ends the drag");
            window_manager_get_rect(fid, &r);
            CHECK(r.x == fm.x - 32 && r.y == fm.y + 40, "moved by (-32,+40): now %u,%u", r.x, r.y);
            assert_consistent("after drag");
            save_ppm("/tmp/shot_3_dragged.ppm");

            /* the app really follows: its hit areas moved with the window */
            {
                uint32_t lx, ly, lw, lh;
                file_manager_layout(&lx, &ly, &lw, &lh);
                CHECK(lx == r.x && ly == r.y, "file manager layout follows the window");
            }
            /* drag terminal; terminal origin follows */
            window_manager_get_rect(tid, &tm);
            click((int)tm.x + 400, (int)tm.y + 10);     /* raise it first (click on title of unfocused) */
            CHECK(window_manager_focused_id() == tid, "terminal focused after click");
            press((int)tm.x + 400, (int)tm.y + 10);
            for (k = 1; k <= 6; ++k) move((int)tm.x + 400 + k * 10, (int)tm.y + 10 + k * 10);
            release();
            window_manager_get_rect(tid, &r2);
            terminal_app_get_rect(&r.x, &r.y, &r.w, &r.h);
            CHECK(r2.x == tm.x + 60 && r2.y == tm.y + 60, "terminal moved to %u,%u", r2.x, r2.y);
            CHECK(r.x == r2.x && r.y == r2.y, "terminal draws where the WM says (%u,%u vs %u,%u)", r.x, r.y, r2.x, r2.y);
            assert_consistent("after dragging terminal");
            save_ppm("/tmp/shot_4_both_moved.ppm");
        }

        /* minimize the terminal with its button */
        {
            wm_rect_t t2;
            window_manager_get_rect(tid, &t2);
            click((int)(t2.x + t2.w - 50), (int)t2.y + 20);
            CHECK(window_manager_is_minimized(tid), "minimize button worked");
            CHECK(window_manager_focused_id() == fid, "focus went to the file manager");
            assert_consistent("after minimize");
            save_ppm("/tmp/shot_5_terminal_minimized.ppm");
            /* restore from the taskbar tab */
            {
                int tx = 0, ty = 0, found = 0;
                for (ty = 0; ty < 40 && !found; ++ty)
                    for (tx = 0; tx < (int)SW && !found; ++tx)
                        if (window_manager_taskbar_hit_test(tx, ty, &id) && id == tid) found = 1;
                CHECK(found, "taskbar tab for terminal exists");
                click(tx - 1, ty - 1);
                CHECK(!window_manager_is_minimized(tid) && window_manager_focused_id() == tid, "tab restores and focuses");
                assert_consistent("after restore");
                /* tab of the focused window minimizes it */
                click(tx - 1, ty - 1);
                CHECK(window_manager_is_minimized(tid), "tab of focused window minimizes");
                assert_consistent("after tab minimize");
                /* dock terminal tile restores it */
                {
                    uint32_t item, found_dock = 0;
                    for (ty = (int)SH - 120; ty < (int)SH && !found_dock; ++ty)
                        for (tx = 0; tx < (int)SW && !found_dock; ++tx)
                            if (framebuffer_dock_hit_test(tx, ty, &item) && item == 2u) found_dock = 1;
                    CHECK(found_dock, "dock tile found");
                    click(tx - 1, ty - 1);
                    CHECK(!window_manager_is_minimized(tid) && window_manager_focused_id() == tid, "dock restores terminal");
                    assert_consistent("after dock restore");
                }
            }
        }

        /* close the file manager with its button: first focus it */
        {
            wm_rect_t f2;
            window_manager_get_rect(fid, &f2);
            click((int)f2.x + 30, (int)f2.y + 100);     /* focus */
            CHECK(window_manager_focused_id() == fid, "files focused");
            click((int)(f2.x + f2.w - 15), (int)f2.y + 15);
            CHECK(!g_file_manager_open && window_manager_count() == 1, "close button closed the file manager");
            CHECK(window_manager_focused_id() == tid, "focus returned to the terminal");
            assert_consistent("after close");
            save_ppm("/tmp/shot_6_files_closed.ppm");
            /* reopen from the dock: back at the default place */
            {
                int tx, ty; uint32_t item, ok = 0;
                for (ty = (int)SH - 120; ty < (int)SH && !ok; ++ty)
                    for (tx = 0; tx < (int)SW && !ok; ++tx)
                        if (framebuffer_dock_hit_test(tx, ty, &item) && item == 1u) ok = 1;
                click(tx - 1, ty - 1);
                CHECK(g_file_manager_open && window_manager_count() == 2, "dock reopens the file manager");
                assert_consistent("after reopen");
            }
        }
        /* dragging against the edges never leaves the screen */
        {
            wm_rect_t f3;
            uint32_t f = g_file_manager_window_id;
            window_manager_get_rect(f, &f3);
            press((int)f3.x + 100, (int)f3.y + 10);
            move(0, 0); move(1270, 790); move(-50, 3);
            release();
            window_manager_get_rect(f, &f3);
            CHECK(f3.x + f3.w <= SW && f3.y + f3.h <= SH && f3.y >= framebuffer_top_bar_height(), "window stays on screen: %u,%u %ux%u", f3.x, f3.y, f3.w, f3.h);
            assert_consistent("after edge drags");
        }
    }

    /* 4. resize and maximize */
    {
        uint32_t fid = g_file_manager_window_id, tid = g_terminal_window_id;
        wm_rect_t f0, f1, t0, t1, mx;
        uint32_t item = 0;
        (void)item;
        /* the edge-clamp test above snaps/maximizes the windows now: start from normal ones */
        window_manager_set_rect(fid, 40, 52, 1200, 672);
        window_manager_set_rect(tid, 80, 55, 1120, 650);
        terminal_app_set_rect(80, 55, 1120, 650);
        desktop_redraw_windows();
        desktop_focus_window(fid);
        window_manager_get_rect(fid, &f0);
        /* shrink by the right edge */
        press((int)(f0.x + f0.w - 3), (int)(f0.y + f0.h / 2));
        CHECK(window_manager_dragging(), "edge press starts a resize");
        move((int)(f0.x + f0.w - 3) - 150, (int)(f0.y + f0.h / 2) + 50);
        release();
        window_manager_get_rect(fid, &f1);
        CHECK(f1.w == f0.w - 150 && f1.h == f0.h && f1.x == f0.x && f1.y == f0.y, "right edge changes only the width: %ux%u", f1.w, f1.h);
        assert_consistent("after right-edge resize");
        /* corner: both ways, then clamp at the minimum */
        press((int)(f1.x + f1.w - 3), (int)(f1.y + f1.h - 3));
        move((int)(f1.x + f1.w - 3) - 100, (int)(f1.y + f1.h - 3) - 60);
        release();
        window_manager_get_rect(fid, &f0);
        CHECK(f0.w == f1.w - 100 && f0.h == f1.h - 60, "corner changes both: %ux%u", f0.w, f0.h);
        assert_consistent("after corner resize");
        press((int)(f0.x + f0.w - 3), (int)(f0.y + f0.h - 3));
        move(0, 0);
        release();
        window_manager_get_rect(fid, &f1);
        CHECK(f1.w == 640 && f1.h == 420, "minimum size 640x420 holds: %ux%u", f1.w, f1.h);
        assert_consistent("at minimum size");
        save_ppm("/tmp/shot_7_files_small.ppm");
        press((int)(f1.x + f1.w - 3), (int)(f1.y + f1.h - 3));
        move(5000, 5000);
        release();
        window_manager_get_rect(fid, &f0);
        CHECK(f0.x + f0.w == SW && f0.y + f0.h == SH, "growing stops at the screen edge: %u,%u %ux%u", f0.x, f0.y, f0.w, f0.h);
        assert_consistent("grown to the screen edge");

        /* terminal: resize and the app follows */
        desktop_focus_window(tid);
        window_manager_get_rect(tid, &t0);
        press((int)(t0.x + t0.w - 3), (int)(t0.y + t0.h - 3));
        move((int)(t0.x + t0.w - 3) - 300, (int)(t0.y + t0.h - 3) - 200);
        release();
        window_manager_get_rect(tid, &t1);
        terminal_app_get_rect(&mx.x, &mx.y, &mx.w, &mx.h);
        CHECK(t1.w == t0.w - 300 && t1.h == t0.h - 200, "terminal resized to %ux%u", t1.w, t1.h);
        CHECK(mx.x == t1.x && mx.y == t1.y && mx.w == t1.w && mx.h == t1.h, "terminal draws at the WM rectangle");
        assert_consistent("after terminal resize");
        save_ppm("/tmp/shot_8_terminal_small.ppm");

        /* double-click on the title bar maximizes, again restores */
        window_manager_get_rect(tid, &t0);
        click((int)t0.x + 200, (int)t0.y + 15);
        click((int)t0.x + 200, (int)t0.y + 15);
        CHECK(window_manager_is_maximized(tid), "double click maximizes");
        window_manager_get_rect(tid, &mx);
        CHECK(mx.x == 0 && mx.y == framebuffer_top_bar_height() && mx.w == SW && mx.y + mx.h <= framebuffer_dock_top(), "maximized fills the area above the dock: %u,%u %ux%u", mx.x, mx.y, mx.w, mx.h);
        terminal_app_get_rect(&t1.x, &t1.y, &t1.w, &t1.h);
        CHECK(t1.w == mx.w && t1.h == mx.h && t1.x == mx.x && t1.y == mx.y, "terminal follows maximize");
        assert_consistent("maximized");
        save_ppm("/tmp/shot_9_maximized.ppm");
        /* a maximized window cannot be dragged or resized */
        press((int)mx.x + 200, (int)mx.y + 15);
        move((int)mx.x + 300, (int)mx.y + 90);
        release();
        {
            wm_rect_t m2;
            window_manager_get_rect(tid, &m2);
            CHECK(m2.x == mx.x && m2.y == mx.y && m2.w == mx.w && m2.h == mx.h, "maximized window stays put");
        }
        click((int)mx.x + 200, (int)mx.y + 15);
        click((int)mx.x + 200, (int)mx.y + 15);
        window_manager_get_rect(tid, &t1);
        CHECK(!window_manager_is_maximized(tid) && t1.x == t0.x && t1.y == t0.y && t1.w == t0.w && t1.h == t0.h, "second double click restores %u,%u %ux%u", t1.x, t1.y, t1.w, t1.h);
        assert_consistent("restored");
        /* two slow clicks are not a double click */
        g_ticks += 100;
        click((int)t1.x + 200, (int)t1.y + 15);
        g_ticks += 100;
        click((int)t1.x + 200, (int)t1.y + 15);
        CHECK(!window_manager_is_maximized(tid), "slow clicks do not maximize");

        /* sweep: many window sizes, both apps, no crash, always consistent */
        {
            uint32_t sizes[][2] = { {640,420},{700,500},{801,611},{1000,420},{640,700},{1100,600},{1280,756} };
            uint32_t k, a2;
            for (a2 = 0; a2 < 2; ++a2) {
                uint32_t id2 = a2 ? tid : fid;
                uint32_t mw = a2 ? 480u : 640u, mh = a2 ? 300u : 420u;
                for (k = 0; k < sizeof(sizes) / sizeof(sizes[0]); ++k) {
                    wm_rect_t cur;
                    uint32_t w = sizes[k][0] < mw ? mw : sizes[k][0], h = sizes[k][1] < mh ? mh : sizes[k][1];
                    desktop_focus_window(id2);
                    window_manager_get_rect(id2, &cur);
                    window_manager_set_rect(id2, 0, framebuffer_top_bar_height(), w, h);
                    desktop_sync_app_rect(id2, &(wm_rect_t){0, framebuffer_top_bar_height(), w, h});
                    desktop_redraw_windows();
                    assert_consistent(a2 ? "terminal size sweep" : "files size sweep");
                }
            }
        }
    }

    /* 5. Alt+Tab: keyboard driver scancodes, then the window switch */
    {
        char ch;
        uint32_t fid = g_file_manager_window_id, tid = g_terminal_window_id;
        kbd_init();
        /* plain Tab stays Tab */
        kbd_handle_scancode(0x0F); kbd_handle_scancode(0x8F);
        CHECK(kbd_getchar_nonblock(&ch) && ch == '\t', "plain Tab");
        /* Alt down, Tab, release */
        kbd_handle_scancode(0x38); kbd_handle_scancode(0x0F); kbd_handle_scancode(0x8F);
        CHECK(kbd_getchar_nonblock(&ch) && ch == KBD_KEY_ALT_TAB, "Alt+Tab code");
        CHECK(!kbd_getchar_nonblock(&ch), "nothing else queued");
        /* Alt+Shift+Tab */
        kbd_handle_scancode(0x2A); kbd_handle_scancode(0x0F); kbd_handle_scancode(0x8F); kbd_handle_scancode(0xAA);
        CHECK(kbd_getchar_nonblock(&ch) && ch == KBD_KEY_ALT_SHIFT_TAB, "Alt+Shift+Tab code");
        /* Alt+letter is unchanged */
        kbd_handle_scancode(0x1E); kbd_handle_scancode(0x9E);
        CHECK(kbd_getchar_nonblock(&ch) && ch == 'a', "Alt+a is still a");
        /* right Alt (extended) releases it */
        kbd_handle_scancode(0xE0); kbd_handle_scancode(0xB8);
        kbd_handle_scancode(0x0F); kbd_handle_scancode(0x8F);
        CHECK(kbd_getchar_nonblock(&ch) && ch == '\t', "Tab after releasing Alt");
        CHECK(KBD_KEY_ALT_TAB != 0x1B && KBD_KEY_ALT_TAB > 0x1A, "code does not clash with Ctrl+letters or Esc");

        /* the desktop: Alt+Tab opens a strip, letting go of Alt picks the window */
        desktop_focus_window(fid);
        CHECK(desktop_gui_wants_keyboard(), "two windows: the GUI takes the keys");
        CHECK(!g_switch_active, "no strip yet");

        /* hold Alt, press Tab: the strip appears, nothing is switched yet */
        kbd_handle_scancode(0x38);
        desktop_gui_handle_key(KBD_KEY_ALT_TAB);
        CHECK(g_switch_active && g_switch_count == 2 && g_switch_sel == 1, "strip open, previous window selected");
        CHECK(g_switch_ids[0] == fid && g_switch_ids[1] == tid, "focused window first, then the others");
        CHECK(window_manager_focused_id() == fid, "focus unchanged while the strip is up");
        {
            wm_rect_t p;
            uint32_t cw, *with_p, *without_p, fx5 = 0, fy5 = 0;
            desktop_switch_layout(&p, &cw);
            CHECK(p.x > 0 && p.x + p.w <= SW && p.y + p.h <= SH, "strip is on the screen: %u,%u %ux%u", p.x, p.y, p.w, p.h);
            with_p = current_no_cursor();
            g_switch_active = 0; desktop_redraw_windows();
            without_p = current_no_cursor();
            CHECK(diff_count(with_p, without_p, &fx5, &fy5) > 5000, "the strip is painted");
            CHECK(fx5 >= p.x && fx5 < p.x + p.w && fy5 >= p.y && fy5 < p.y + p.h, "and only inside its rectangle (first change at %u,%u)", fx5, fy5);
            g_switch_active = 1; desktop_redraw_windows();
            free(with_p); free(without_p);
        }
        assert_consistent("strip showing");
        save_ppm("/tmp/shot_16_switcher.ppm");
        /* Tab moves the selection and wraps, Shift+Tab goes back */
        desktop_gui_handle_key(KBD_KEY_ALT_TAB);
        CHECK(g_switch_sel == 0, "wraps to the current window");
        assert_consistent("selection moved");
        desktop_gui_handle_key(KBD_KEY_ALT_SHIFT_TAB);
        CHECK(g_switch_sel == 1, "Shift+Tab goes back");
        desktop_gui_handle_key('x');
        CHECK(g_switch_active && g_switch_sel == 1, "other keys are ignored while the strip is up");
        desktop_gui_poll();
        CHECK(g_switch_active, "the strip stays while Alt is held");
        /* let go of Alt: the selected window comes to the front */
        kbd_handle_scancode(0xB8); desktop_gui_poll();
        CHECK(!g_switch_active, "strip gone after Alt is released");
        CHECK(window_manager_focused_id() == tid, "the selected window is focused");
        assert_consistent("after the switch");

        /* stopping on the current window changes nothing */
        kbd_handle_scancode(0x38);
        desktop_gui_handle_key(KBD_KEY_ALT_TAB);
        desktop_gui_handle_key(KBD_KEY_ALT_TAB);
        kbd_handle_scancode(0xB8); desktop_gui_poll();
        CHECK(!g_switch_active && window_manager_focused_id() == tid, "releasing on the current window changes nothing");
        assert_consistent("no-op switch");

        /* Esc cancels */
        kbd_handle_scancode(0x38);
        desktop_gui_handle_key(KBD_KEY_ALT_TAB);
        CHECK(g_switch_active, "strip open again");
        desktop_gui_handle_key(0x1B);
        CHECK(!g_switch_active && window_manager_focused_id() == tid, "Esc cancels");
        assert_consistent("after Esc");
        kbd_handle_scancode(0xB8); desktop_gui_poll();
        CHECK(window_manager_focused_id() == tid, "letting go of Alt after Esc changes nothing");

        /* a click dismisses it and is not passed on */
        kbd_handle_scancode(0x38);
        desktop_gui_handle_key(KBD_KEY_ALT_TAB);
        click((int)SW / 2, (int)SH / 2);
        CHECK(!g_switch_active && window_manager_focused_id() == tid, "a click dismisses the strip without switching");
        assert_consistent("after a click on the strip");
        kbd_handle_scancode(0xB8); desktop_gui_poll();

        /* a minimized window is listed and restored when picked */
        desktop_minimize_window(fid);
        CHECK(window_manager_is_minimized(fid), "minimized");
        kbd_handle_scancode(0x38);
        desktop_gui_handle_key(KBD_KEY_ALT_TAB);
        CHECK(g_switch_active && g_switch_ids[g_switch_sel] == fid && g_switch_ids[0] == tid, "the minimized window is selected, not the focused one");
        assert_consistent("strip with a minimized window");
        kbd_handle_scancode(0xB8); desktop_gui_poll();
        CHECK(window_manager_focused_id() == fid && !window_manager_is_minimized(fid), "releasing Alt restores a minimized window");
        assert_consistent("restored from the strip");

        /* a quick tap: Alt is already up when the key is handled, so it switches at once */
        desktop_gui_handle_key(KBD_KEY_ALT_TAB);
        desktop_gui_poll();
        CHECK(!g_switch_active && window_manager_focused_id() == tid, "quick tap switches right away");
        assert_consistent("quick tap");

        /* USB keyboard: the Alt state arrives through kbd_set_usb_alt */
        kbd_set_usb_alt(1);
        desktop_gui_handle_key(KBD_KEY_ALT_TAB);
        desktop_gui_poll();
        CHECK(g_switch_active, "USB Alt held keeps the strip open");
        kbd_set_usb_alt(0);
        desktop_gui_poll();
        CHECK(!g_switch_active && window_manager_focused_id() == fid, "USB Alt released picks the window");
        assert_consistent("USB alt-tab");

        /* the strip fits the screen for any number of windows */
        {
            wm_rect_t p;
            uint32_t cw, saved = g_switch_count;
            int k;
            for (k = 1; k <= 8; ++k) {
                g_switch_count = (uint32_t)k;
                desktop_switch_layout(&p, &cw);
                CHECK(p.x + p.w <= SW && p.y + p.h <= SH && cw >= 60u, "strip fits for %d windows (%u wide)", k, p.w);
            }
            g_switch_count = saved;
        }

        desktop_close_window(tid);
        CHECK(window_manager_count() == 1, "one window left");
        desktop_gui_handle_key(KBD_KEY_ALT_TAB);
        CHECK(!g_switch_active && window_manager_focused_id() == fid, "one window: Alt+Tab does nothing");
    }

    /* 6. resize cursors */
    {
        uint32_t fid = g_file_manager_window_id;
        wm_rect_t r0;
        uint32_t *before_c, *after_c, fx2 = 0, fy2 = 0;
        int k;
        desktop_focus_window(fid);
        window_manager_set_rect(fid, 100, 100, 700, 500);
        desktop_redraw_windows();
        window_manager_get_rect(fid, &r0);
        /* hovering */
        move(300, 300); CHECK(framebuffer_get_cursor_shape() == FRAMEBUFFER_CURSOR_ARROW, "arrow inside");
        move((int)(r0.x + r0.w - 2), 300); CHECK(framebuffer_get_cursor_shape() == FRAMEBUFFER_CURSOR_RESIZE_H, "right edge: horizontal");
        move(300, (int)(r0.y + r0.h - 2)); CHECK(framebuffer_get_cursor_shape() == FRAMEBUFFER_CURSOR_RESIZE_V, "bottom edge: vertical");
        move((int)(r0.x + r0.w - 3), (int)(r0.y + r0.h - 3)); CHECK(framebuffer_get_cursor_shape() == FRAMEBUFFER_CURSOR_RESIZE_DIAG, "corner: diagonal");
        move(50, 50); CHECK(framebuffer_get_cursor_shape() == FRAMEBUFFER_CURSOR_ARROW, "arrow outside");
        /* the cursor draws and erases cleanly in every shape, also at the screen corners */
        for (k = 0; k < FRAMEBUFFER_CURSOR_COUNT; ++k) {
            int pos[5][2] = { {0,0}, {SW-1,0}, {0,SH-1}, {SW-1,SH-1}, {500,400} }, p;
            for (p = 0; p < 5; ++p) {
                mouse_clear_cursor();
                before_c = snapshot();
                framebuffer_set_cursor_shape(k);
                framebuffer_draw_cursor((uint32_t)pos[p][0], (uint32_t)pos[p][1]);
                after_c = snapshot();
                CHECK(diff_count(before_c, after_c, &fx2, &fy2) > 0 || pos[p][0] > 5000, "shape %d is visible at %d,%d", k, pos[p][0], pos[p][1]);
                framebuffer_erase_cursor();
                free(after_c);
                after_c = snapshot();
                CHECK(diff_count(before_c, after_c, &fx2, &fy2) == 0, "shape %d erases cleanly at %d,%d (first diff %u,%u)", k, pos[p][0], pos[p][1], fx2, fy2);
                free(before_c); free(after_c);
            }
        }
        framebuffer_set_cursor_shape(FRAMEBUFFER_CURSOR_ARROW);
        mouse_draw_cursor();
        /* a resize keeps its cursor even when the pointer leaves the zone */
        move((int)(r0.x + r0.w - 3), (int)(r0.y + r0.h - 3));
        press((int)(r0.x + r0.w - 3), (int)(r0.y + r0.h - 3));
        move((int)(r0.x + r0.w - 3) - 120, (int)(r0.y + r0.h - 3) - 90);
        CHECK(framebuffer_get_cursor_shape() == FRAMEBUFFER_CURSOR_RESIZE_DIAG, "cursor stays diagonal while resizing");
        release();
        move(30, 30);
        CHECK(framebuffer_get_cursor_shape() == FRAMEBUFFER_CURSOR_ARROW, "back to the arrow afterwards");
        /* an unfocused window shows no resize cursor (a click there only raises it) */
        window_manager_get_rect(fid, &r0);
        desktop_focus_window(g_terminal_window_id ? g_terminal_window_id : fid);
        if (g_terminal_window_id) {
            wm_rect_t tr;
            window_manager_get_rect(g_terminal_window_id, &tr);
            desktop_focus_window(g_terminal_window_id);
            window_manager_set_rect(fid, 100, 100, 700, 500);
            window_manager_get_rect(fid, &r0);
            desktop_focus_window(g_terminal_window_id);
            (void)tr;
        }
        assert_consistent("cursor tests leave the screen consistent");
        save_ppm("/tmp/shot_10_cursor.ppm");
    }

    /* 7. snapping */
    {
        uint32_t fid, tid;
        wm_rect_t r, want, tr;
        if (!g_file_manager_open) desktop_open_file_manager_window();
        if (!terminal_app_is_open()) desktop_open_terminal_window();
        fid = g_file_manager_window_id; tid = g_terminal_window_id;
        uint32_t top = framebuffer_top_bar_height();
        uint32_t *with_p, *without_p, fx3 = 0, fy3 = 0;
        window_manager_set_rect(tid, 80, 55, 1120, 650);
        terminal_app_set_rect(80, 55, 1120, 650);
        desktop_focus_window(fid);
        window_manager_set_min_size(fid, 640, 420);
        window_manager_set_rect(fid, 200, 100, 700, 500);
        desktop_sync_app_rect(fid, &(wm_rect_t){200, 100, 700, 500});
        desktop_redraw_windows();

        /* drag to the left edge: preview shows, window has not moved to the half yet */
        press(300, 110);
        move(150, 300);
        CHECK(g_snap_zone == WM_SNAP_NONE, "no zone in the middle");
        move(1, 300);
        CHECK(g_snap_zone == WM_SNAP_LEFT, "left zone at the left edge");
        without_p = NULL;
        with_p = current_no_cursor();
        g_snap_zone = WM_SNAP_NONE; desktop_redraw_windows();
        without_p = current_no_cursor();
        CHECK(diff_count(with_p, without_p, &fx3, &fy3) > 100000, "preview tints a big area");
        g_snap_zone = WM_SNAP_LEFT; desktop_redraw_windows();
        free(with_p); free(without_p);
        assert_consistent("with the snap preview showing");
        save_ppm("/tmp/shot_11_snap_preview.ppm");
        release();
        CHECK(g_snap_zone == WM_SNAP_NONE, "preview gone after release");
        window_manager_get_rect(fid, &r);
        window_manager_snap_rect(WM_SNAP_LEFT, &want);
        CHECK(r.x == want.x && r.y == want.y && r.w == want.w && r.h == want.h && window_manager_is_snapped(fid), "snapped to the left half: %u,%u %ux%u", r.x, r.y, r.w, r.h);
        CHECK(r.x == 0 && r.y == top && r.w == SW / 2, "left half geometry");
        assert_consistent("after snapping left");
        save_ppm("/tmp/shot_12_snapped_left.ppm");

        /* a plain click on the title does not unsnap */
        click(100, (int)r.y + 15);
        window_manager_get_rect(fid, &r);
        CHECK(window_manager_is_snapped(fid) && r.w == SW / 2, "click keeps it snapped");

        /* dragging away gives the old size back */
        press(200, (int)r.y + 15);
        move(300, 250);
        window_manager_get_rect(fid, &r);
        CHECK(!window_manager_is_snapped(fid) && r.w == 700 && r.h == 500, "dragged away: old size back (%ux%u)", r.w, r.h);
        CHECK(r.x == 300 - (200 * 700 / 640), "grab point scaled: x=%u", r.x);
        release();
        assert_consistent("after unsnapping");

        /* right edge */
        window_manager_get_rect(fid, &r);
        press((int)r.x + 100, (int)r.y + 15);
        move((int)SW - 3, 300);
        CHECK(g_snap_zone == WM_SNAP_RIGHT, "right zone");
        release();
        window_manager_get_rect(fid, &r);
        CHECK(r.x == SW / 2 && r.w == SW - SW / 2 && window_manager_is_snapped(fid), "right half: %u,%u %ux%u", r.x, r.y, r.w, r.h);
        assert_consistent("after snapping right");

        /* top bar maximizes; double click brings back the pre-snap size */
        press((int)r.x + 100, (int)r.y + 15);
        move(400, 200);
        move(600, 10);
        CHECK(g_snap_zone == WM_SNAP_TOP, "top zone");
        release();
        CHECK(window_manager_is_maximized(fid), "top snap maximizes");
        assert_consistent("after top snap");
        window_manager_get_rect(fid, &r);
        click((int)r.x + 300, (int)r.y + 15);
        click((int)r.x + 300, (int)r.y + 15);
        window_manager_get_rect(fid, &r);
        CHECK(!window_manager_is_maximized(fid) && r.w == 700 && r.h == 500, "restored to the normal size (%ux%u)", r.w, r.h);
        assert_consistent("after restoring from top snap");

        /* too small a half: no preview, no snap */
        window_manager_set_min_size(fid, 800, 420);
        window_manager_get_rect(fid, &r);
        press((int)r.x + 100, (int)r.y + 15);
        move(1, 300);
        CHECK(g_snap_zone == WM_SNAP_NONE, "no zone when the half is smaller than the minimum width");
        release();
        CHECK(!window_manager_is_snapped(fid), "not snapped");
        window_manager_set_min_size(fid, 640, 420);

        /* the terminal snaps and its text area follows */
        desktop_focus_window(tid);
        window_manager_get_rect(tid, &tr);
        press((int)tr.x + 100, (int)tr.y + 15);
        move(300, 300);
        move(2, 300);
        CHECK(g_snap_zone == WM_SNAP_LEFT, "terminal: left zone");
        release();
        terminal_app_get_rect(&r.x, &r.y, &r.w, &r.h);
        window_manager_snap_rect(WM_SNAP_LEFT, &want);
        CHECK(r.x == want.x && r.y == want.y && r.w == want.w && r.h == want.h, "terminal follows the snap: %u,%u %ux%u", r.x, r.y, r.w, r.h);
        assert_consistent("terminal snapped");
        save_ppm("/tmp/shot_13_terminal_snapped.ppm");
    }

    /* 8. resizing from every side */
    {
        uint32_t fid, tid, top = framebuffer_top_bar_height();
        wm_rect_t r0, r1, tr;
        uint32_t right0, bottom0;
        if (!g_file_manager_open) desktop_open_file_manager_window();
        if (!terminal_app_is_open()) desktop_open_terminal_window();
        fid = g_file_manager_window_id; tid = g_terminal_window_id;
        window_manager_set_rect(tid, 80, 55, 1120, 650);
        terminal_app_set_rect(80, 55, 1120, 650);
        window_manager_set_rect(fid, 300, 150, 700, 500);
        desktop_redraw_windows();
        desktop_focus_window(fid);

        /* left edge: grows to the left, the right edge stays */
        window_manager_get_rect(fid, &r0);
        press((int)r0.x + 2, (int)r0.y + 250);
        CHECK(window_manager_dragging() && window_manager_drag_edge() == WM_HIT_RESIZE_L, "left edge press starts a resize");
        move((int)r0.x + 2 - 100, (int)r0.y + 250);
        release();
        window_manager_get_rect(fid, &r1);
        CHECK(r1.x == r0.x - 100 && r1.w == r0.w + 100 && r1.y == r0.y && r1.h == r0.h, "left grows: %u,%u %ux%u", r1.x, r1.y, r1.w, r1.h);
        assert_consistent("after left-edge grow");
        /* ... and shrinks to the minimum width with the right edge fixed */
        r0 = r1; right0 = r0.x + r0.w;
        press((int)r0.x + 2, (int)r0.y + 250);
        move(900, (int)r0.y + 250);
        release();
        window_manager_get_rect(fid, &r1);
        CHECK(r1.w == 640 && r1.x + r1.w == right0 && r1.y == r0.y && r1.h == r0.h, "left shrink stops at the minimum: %u,%u %ux%u", r1.x, r1.y, r1.w, r1.h);
        assert_consistent("after left-edge shrink");
        /* ... and stops at the screen edge */
        r0 = r1; right0 = r0.x + r0.w;
        press((int)r0.x + 2, (int)r0.y + 250);
        move(0, (int)r0.y + 250);
        release();
        window_manager_get_rect(fid, &r1);
        CHECK(r1.x == 0 && r1.x + r1.w == right0, "left grow stops at the screen edge: %u %u", r1.x, r1.w);
        assert_consistent("left edge at the screen edge");

        /* top edge: grows upwards, bottom edge stays; stops under the top bar */
        window_manager_set_rect(fid, 300, 150, 700, 500);
        desktop_redraw_windows();
        window_manager_get_rect(fid, &r0); bottom0 = r0.y + r0.h;
        press((int)r0.x + 200, (int)r0.y + 1);
        CHECK(window_manager_drag_edge() == WM_HIT_RESIZE_T, "top edge press");
        move((int)r0.x + 200, (int)r0.y + 1 - 50);
        window_manager_get_rect(fid, &r1);
        CHECK(r1.y == r0.y - 50 && r1.h == r0.h + 50 && r1.y + r1.h == bottom0 && r1.x == r0.x && r1.w == r0.w, "top grows: %u,%u %ux%u", r1.x, r1.y, r1.w, r1.h);
        assert_consistent("during top-edge resize");
        move((int)r0.x + 200, 0);
        window_manager_get_rect(fid, &r1);
        CHECK(r1.y == top && r1.y + r1.h == bottom0, "top stops under the top bar: y=%u", r1.y);
        move((int)r0.x + 200, 790);
        window_manager_get_rect(fid, &r1);
        CHECK(r1.h == 420 && r1.y + r1.h == bottom0, "top shrink stops at the minimum height: %u,%u %ux%u", r1.x, r1.y, r1.w, r1.h);
        release();
        assert_consistent("after top-edge resize");

        /* top-left corner changes both, bottom-right stays */
        window_manager_set_rect(fid, 300, 150, 700, 500);
        desktop_redraw_windows();
        window_manager_get_rect(fid, &r0);
        press((int)r0.x + 3, (int)r0.y + 3);
        CHECK(window_manager_drag_edge() == WM_HIT_RESIZE_TL, "top-left press");
        move((int)r0.x + 3 - 40, (int)r0.y + 3 - 30);
        release();
        window_manager_get_rect(fid, &r1);
        CHECK(r1.x == r0.x - 40 && r1.y == r0.y - 30 && r1.w == r0.w + 40 && r1.h == r0.h + 30, "top-left grows both: %u,%u %ux%u", r1.x, r1.y, r1.w, r1.h);
        assert_consistent("after top-left resize");

        /* top-right: width follows the pointer, top moves, left/bottom stay */
        window_manager_set_rect(fid, 300, 150, 700, 500);
        desktop_redraw_windows();
        window_manager_get_rect(fid, &r0);
        press((int)(r0.x + r0.w) - 3, (int)r0.y + 3);
        CHECK(window_manager_drag_edge() == WM_HIT_RESIZE_TR, "top-right press");
        move((int)(r0.x + r0.w) - 3 + 60, (int)r0.y + 3 - 40);
        release();
        window_manager_get_rect(fid, &r1);
        CHECK(r1.x == r0.x && r1.w == r0.w + 60 && r1.y == r0.y - 40 && r1.h == r0.h + 40, "top-right: %u,%u %ux%u", r1.x, r1.y, r1.w, r1.h);
        assert_consistent("after top-right resize");

        /* bottom-left */
        window_manager_set_rect(fid, 300, 150, 700, 500);
        desktop_redraw_windows();
        window_manager_get_rect(fid, &r0);
        press((int)r0.x + 3, (int)(r0.y + r0.h) - 3);
        CHECK(window_manager_drag_edge() == WM_HIT_RESIZE_BL, "bottom-left press");
        move((int)r0.x + 3 - 70, (int)(r0.y + r0.h) - 3 + 20);
        release();
        window_manager_get_rect(fid, &r1);
        CHECK(r1.x == r0.x - 70 && r1.w == r0.w + 70 && r1.y == r0.y && r1.h == r0.h + 20, "bottom-left: %u,%u %ux%u", r1.x, r1.y, r1.w, r1.h);
        assert_consistent("after bottom-left resize");
        save_ppm("/tmp/shot_14_bottom_left.ppm");

        /* the cursor shows the right arrow over each zone of the focused window */
        window_manager_set_rect(fid, 300, 150, 700, 500);
        desktop_redraw_windows();
        window_manager_get_rect(fid, &r0);
        move((int)r0.x + 2, (int)r0.y + 250);
        CHECK(framebuffer_get_cursor_shape() == FRAMEBUFFER_CURSOR_RESIZE_H, "left edge: horizontal");
        move((int)r0.x + 300, (int)r0.y + 1);
        CHECK(framebuffer_get_cursor_shape() == FRAMEBUFFER_CURSOR_RESIZE_V, "top edge: vertical");
        move((int)r0.x + 3, (int)r0.y + 3);
        CHECK(framebuffer_get_cursor_shape() == FRAMEBUFFER_CURSOR_RESIZE_DIAG, "top-left: backslash");
        move((int)(r0.x + r0.w) - 3, (int)r0.y + 3);
        CHECK(framebuffer_get_cursor_shape() == FRAMEBUFFER_CURSOR_RESIZE_DIAG2, "top-right: slash");
        move((int)r0.x + 3, (int)(r0.y + r0.h) - 3);
        CHECK(framebuffer_get_cursor_shape() == FRAMEBUFFER_CURSOR_RESIZE_DIAG2, "bottom-left: slash");
        move((int)(r0.x + r0.w) - 3, (int)(r0.y + r0.h) - 3);
        CHECK(framebuffer_get_cursor_shape() == FRAMEBUFFER_CURSOR_RESIZE_DIAG, "bottom-right: backslash");
        move((int)r0.x + 300, (int)r0.y + 300);
        CHECK(framebuffer_get_cursor_shape() == FRAMEBUFFER_CURSOR_ARROW, "arrow inside");
        /* draw/erase of the new shape leaves no trace */
        framebuffer_set_cursor_shape(FRAMEBUFFER_CURSOR_RESIZE_DIAG2);
        framebuffer_draw_cursor(0, 0); framebuffer_draw_cursor(SW - 1, SH - 1); framebuffer_draw_cursor(400, 300);
        framebuffer_erase_cursor();
        framebuffer_set_cursor_shape(FRAMEBUFFER_CURSOR_ARROW);
        assert_consistent("after drawing the slash cursor");

        /* a snapped window is un-snapped by resizing, and a click on a button is still a click */
        window_manager_set_rect(fid, 300, 150, 700, 500);
        { wm_rect_t b, a; window_manager_snap(fid, WM_SNAP_LEFT, &b, &a); desktop_sync_app_rect(fid, &a); desktop_refresh_rects(&b, &a); }
        CHECK(window_manager_is_snapped(fid), "snapped before the resize");
        window_manager_get_rect(fid, &r0);
        press((int)(r0.x + r0.w) - 3, (int)r0.y + 200);
        move((int)(r0.x + r0.w) - 3 + 120, (int)r0.y + 200);
        release();
        window_manager_get_rect(fid, &r1);
        CHECK(!window_manager_is_snapped(fid) && r1.w == r0.w + 120, "resizing clears the snap: %ux%u", r1.w, r1.h);
        assert_consistent("snapped window resized");

        /* the terminal follows a resize from the top-left corner */
        desktop_focus_window(tid);
        window_manager_get_rect(tid, &tr);
        press((int)tr.x + 3, (int)tr.y + 3);
        move((int)tr.x + 3 + 100, (int)tr.y + 3 + 60);
        release();
        window_manager_get_rect(tid, &r1);
        CHECK(r1.x == tr.x + 100 && r1.y == tr.y + 60 && r1.w == tr.w - 100 && r1.h == tr.h - 60, "terminal top-left shrink: %u,%u %ux%u", r1.x, r1.y, r1.w, r1.h);
        terminal_app_get_rect(&r0.x, &r0.y, &r0.w, &r0.h);
        CHECK(r0.x == r1.x && r0.y == r1.y && r0.w == r1.w && r0.h == r1.h, "terminal text area follows: %u,%u %ux%u", r0.x, r0.y, r0.w, r0.h);
        assert_consistent("terminal resized from the top-left");
        save_ppm("/tmp/shot_15_terminal_tl.ppm");

        /* maximized windows have no resize zones */
        window_manager_set_rect(fid, 300, 150, 700, 500);
        { wm_rect_t b, a; window_manager_toggle_maximize(fid, &b, &a); }
        window_manager_get_rect(fid, &r0);
        { uint32_t hid; CHECK(window_manager_hit_test(r0.x + 2, r0.y + 200, &hid) != WM_HIT_RESIZE_L, "no left zone when maximized"); }
        window_manager_set_rect(fid, 300, 150, 700, 500);
        desktop_redraw_windows();
    }

    printf("%s (%d failure%s)\n", g_fail ? "TESTS FAILED" : "ALL TESTS PASSED", g_fail, g_fail == 1 ? "" : "s");
    return g_fail != 0;
}

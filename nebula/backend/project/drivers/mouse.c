/*
 * NebulaOS Mouse Driver
 *
 * Minimal text-mode pointer abstraction for early desktop UI testing.
 * This does not implement a full PS/2 mouse stack yet; it provides a
 * consistent mouse state interface for a desktop shell.
 */

#include "../include/mouse.h"
#include "../include/vgacon.h"
#include "../include/usb_mouse.h"
#include "../include/framebuffer.h"
#include "../include/io.h"
#include "../include/system.h"
#include "../include/device_manager.h"
#include "../include/string.h"

#define PS2_STATUS_PORT 0x64
#define PS2_COMMAND_PORT 0x64
#define PS2_DATA_PORT    0x60
#define PS2_STATUS_OUTPUT_FULL 0x01
#define PS2_STATUS_INPUT_FULL  0x02
#define PS2_STATUS_AUX_DATA    0x20

#define PS2_MOUSE_PACKET_MAX 4

/* من keyboard.c */
void kbd_inject_char(char c);
/* من xhci.c */
int xhci_poll(void);

static uint8_t g_packet_bytes = 3u;   /* 4 كان الماوس فيها wheel */

/* Forward declarations for device operations */
int mouse_dev_open(struct device *dev);
int mouse_dev_close(struct device *dev);
int mouse_dev_read(struct device *dev, void *buffer, size_t size);
int mouse_dev_write(struct device *dev, const void *buffer, size_t size);
int mouse_dev_ioctl(struct device *dev, int cmd, void *arg);

static mouse_state_t g_mouse = {
    .x = 40,
    .y = 12,
    .dx = 0,
    .dy = 0,
    .left = false,
    .right = false,
    .middle = false,
    .visible = true,
};

static int g_ps2_mouse_ready;
static uint8_t g_mouse_packet[PS2_MOUSE_PACKET_MAX];
static uint8_t g_mouse_packet_index;
static volatile int g_left_click_pending;
static volatile int g_left_click_x;
static volatile int g_left_click_y;
static volatile int g_right_click_pending;
static volatile int g_right_click_x;
static volatile int g_right_click_y;
static volatile int g_scroll_delta;

static int ps2_wait_input_empty(void)
{
    uint32_t timeout;
    for (timeout = 0; timeout < 100000u; ++timeout) {
        if ((inb(PS2_STATUS_PORT) & PS2_STATUS_INPUT_FULL) == 0u)
            return 0;
    }
    return -1;
}

static int ps2_wait_output_full(void)
{
    uint32_t timeout;
    for (timeout = 0; timeout < 100000u; ++timeout) {
        if (inb(PS2_STATUS_PORT) & PS2_STATUS_OUTPUT_FULL)
            return 0;
    }
    return -1;
}

static int ps2_mouse_command(uint8_t command)
{
    uint8_t response;
    uint32_t attempt;

    for (attempt = 0; attempt < 3u; ++attempt) {
        if (ps2_wait_input_empty() != 0)
            return -1;
        outb(0xD4u, PS2_COMMAND_PORT);
        if (ps2_wait_input_empty() != 0)
            return -1;
        outb(command, PS2_DATA_PORT);
        if (ps2_wait_output_full() != 0)
            return -1;
        response = inb(PS2_DATA_PORT);
        if (response == 0xFAu)
            return 0;
        if (response != 0xFEu)
            return -1;
    }
    return -1;
}

/* الحيلة متاع IntelliMouse: rate 200, 100, 80 تفعل الـ wheel */
static void ps2_mouse_enable_wheel(void)
{
    static const uint8_t rates[3] = { 200u, 100u, 80u };
    uint32_t i;

    g_packet_bytes = 3u;
    for (i = 0; i < 3u; ++i)
        if (ps2_mouse_command(0xF3u) != 0 || ps2_mouse_command(rates[i]) != 0)
            return;
    if (ps2_mouse_command(0xF2u) != 0 || ps2_wait_output_full() != 0)
        return;
    if (inb(PS2_DATA_PORT) == 3u)     /* ID 3 = فيها wheel */
        g_packet_bytes = 4u;
}

static int ps2_mouse_init(void)
{
    uint8_t command_byte;

    /* Enable the auxiliary PS/2 port, then enable IRQ12 in its controller. */
    if (ps2_wait_input_empty() != 0)
        return -1;
    outb(0xA8u, PS2_COMMAND_PORT);
    if (ps2_wait_input_empty() != 0)
        return -1;
    outb(0x20u, PS2_COMMAND_PORT);
    if (ps2_wait_output_full() != 0)
        return -1;
    command_byte = inb(PS2_DATA_PORT);
    command_byte = (uint8_t)((command_byte | 0x02u) & (uint8_t)~0x20u);
    if (ps2_wait_input_empty() != 0)
        return -1;
    outb(0x60u, PS2_COMMAND_PORT);
    if (ps2_wait_input_empty() != 0)
        return -1;
    outb(command_byte, PS2_DATA_PORT);

    if (ps2_mouse_command(0xF6u) != 0)
        return -1;
    ps2_mouse_enable_wheel();
    if (ps2_mouse_command(0xF4u) != 0)
        return -1;

    g_mouse_packet_index = 0;
    irq_register_handler(12u, mouse_irq_handler);
    pic_enable_irq(2u);  /* cascade from the master PIC to the slave PIC */
    pic_enable_irq(12u);
    return 0;
}

static void mouse_draw_cross(int x, int y)
{
    if (x < 0 || y < 0 || x >= 80 || y >= 25) {
        return;
    }

    vgacon_set_cursor(y, x);
    vgacon_putchar('+');
}

int mouse_init(void)
{
    g_scroll_delta = 0;
    usb_mouse_init();
    if (framebuffer_is_available()) {
        g_mouse.x = (int)(framebuffer_get_width() / 2u);
        g_mouse.y = (int)(framebuffer_get_height() / 2u);
    } else {
        g_mouse.x = 40;
        g_mouse.y = 12;
    }
    g_mouse.dx = 0;
    g_mouse.dy = 0;
    g_mouse.left = false;
    g_mouse.right = false;
    g_mouse.middle = false;
    g_mouse.visible = true;
    g_left_click_pending = 0;
    g_right_click_pending = 0;

    g_ps2_mouse_ready = (ps2_mouse_init() == 0);
    if (framebuffer_is_available())
        framebuffer_draw_cursor((uint32_t)g_mouse.x, (uint32_t)g_mouse.y);

    /* Register mouse character device for userspace */
    device_manager_register_char_device("mouse", 14, 0);

    static device_operations_t mouse_ops;
    mouse_ops.open = mouse_dev_open;
    mouse_ops.close = mouse_dev_close;
    mouse_ops.read = mouse_dev_read;
    mouse_ops.write = mouse_dev_write;
    mouse_ops.ioctl = mouse_dev_ioctl;
    device_manager_set_operations("mouse", &mouse_ops);
    return 0;
}

static void mouse_process_byte(uint8_t byte)
{
    int dx, dy;
    uint32_t width, height;
    bool was_left;
    bool was_right;

    if (g_mouse_packet_index == 0u && (byte & 0x08u) == 0u)
        return;

    g_mouse_packet[g_mouse_packet_index++] = byte;
    if (g_mouse_packet_index < g_packet_bytes)
        return;
    g_mouse_packet_index = 0u;

    if (g_packet_bytes == 4u) {
        int wheel = (int)(int8_t)g_mouse_packet[3];
        if (wheel < 0) {
            ++g_scroll_delta;          /* positive means scroll up */
            kbd_inject_char(0x15);    /* legacy desktop wheel event */
        } else if (wheel > 0) {
            --g_scroll_delta;
            kbd_inject_char(0x04);
        }
    }

    dx = (int)(int8_t)g_mouse_packet[1];
    dy = (int)(int8_t)g_mouse_packet[2];
    if (g_mouse_packet[0] & 0x40u) dx = 0;
    if (g_mouse_packet[0] & 0x80u) dy = 0;

    /* Convert PS/2's upward-positive Y axis to screen coordinates. */
    g_mouse.dx = dx * 2;
    g_mouse.dy = -dy * 2;
    g_mouse.x += g_mouse.dx;
    g_mouse.y += g_mouse.dy;
    was_left = g_mouse.left;
    was_right = g_mouse.right;
    g_mouse.left = (g_mouse_packet[0] & 0x01u) != 0u;
    g_mouse.right = (g_mouse_packet[0] & 0x02u) != 0u;
    g_mouse.middle = (g_mouse_packet[0] & 0x04u) != 0u;

    if (framebuffer_is_available()) {
        width = framebuffer_get_width();
        height = framebuffer_get_height();
        if (g_mouse.x < 0) g_mouse.x = 0;
        if (g_mouse.y < 0) g_mouse.y = 0;
        if ((uint32_t)g_mouse.x >= width) g_mouse.x = (int)(width - 1u);
        if ((uint32_t)g_mouse.y >= height) g_mouse.y = (int)(height - 1u);
        if (g_mouse.left && !was_left) {
            g_left_click_x = g_mouse.x;
            g_left_click_y = g_mouse.y;
            g_left_click_pending = 1;
        }
        if (g_mouse.right && !was_right) {
            g_right_click_x = g_mouse.x;
            g_right_click_y = g_mouse.y;
            g_right_click_pending = 1;
        }
        if (g_mouse.visible)
            framebuffer_draw_cursor((uint32_t)g_mouse.x, (uint32_t)g_mouse.y);
    } else {
        if (g_mouse.x < 0) g_mouse.x = 0;
        if (g_mouse.y < 0) g_mouse.y = 0;
        if (g_mouse.x >= 80) g_mouse.x = 79;
        if (g_mouse.y >= 25) g_mouse.y = 24;
        mouse_draw_cursor();
    }
}

void mouse_irq_handler(void *ignored)
{
    uint8_t status;
    (void)ignored;
    if (!g_ps2_mouse_ready)
        return;
    status = inb(PS2_STATUS_PORT);
    if ((status & (PS2_STATUS_OUTPUT_FULL | PS2_STATUS_AUX_DATA)) !=
        (PS2_STATUS_OUTPUT_FULL | PS2_STATUS_AUX_DATA))
        return;
    mouse_process_byte(inb(PS2_DATA_PORT));
}

/* Some firmware exposes USB mouse reports through the legacy i8042 port. */
void mouse_poll(void)
{
    uint32_t flags;
    uint8_t status;
    (void)xhci_poll();      /* ماوس USB */
    if (!g_ps2_mouse_ready)
        return;

    __asm__ volatile("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    status = inb(PS2_STATUS_PORT);
    if ((status & (PS2_STATUS_OUTPUT_FULL | PS2_STATUS_AUX_DATA)) ==
        (PS2_STATUS_OUTPUT_FULL | PS2_STATUS_AUX_DATA))
        mouse_process_byte(inb(PS2_DATA_PORT));
    if (flags & 0x200u)
        __asm__ volatile("sti" : : : "memory");
}

void mouse_set_position(int x, int y)
{
    uint32_t width = framebuffer_is_available() ? framebuffer_get_width() : 80u;
    uint32_t height = framebuffer_is_available() ? framebuffer_get_height() : 25u;

    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if ((uint32_t)x >= width) x = (int)(width - 1u);
    if ((uint32_t)y >= height) y = (int)(height - 1u);

    g_mouse.dx = x - g_mouse.x;
    g_mouse.dy = y - g_mouse.y;
    g_mouse.x = x;
    g_mouse.y = y;
    if (g_mouse.visible)
        mouse_draw_cursor();
}

void mouse_get_position(int *x, int *y)
{
    if (x) *x = g_mouse.x;
    if (y) *y = g_mouse.y;
}

void mouse_get_state(mouse_state_t *out)
{
    uint32_t flags;
    if (!out) return;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(flags) :: "memory");
    *out = g_mouse;
    if (flags & 0x200u)
        __asm__ volatile("sti" ::: "memory");
}

int mouse_take_scroll(void)
{
    uint32_t flags;
    int delta;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(flags) :: "memory");
    delta = g_scroll_delta;
    g_scroll_delta = 0;
    if (flags & 0x200u)
        __asm__ volatile("sti" ::: "memory");
    return delta;
}

int mouse_take_left_click(int *x, int *y)
{
    if (!g_left_click_pending)
        return 0;
    if (x) *x = g_left_click_x;
    if (y) *y = g_left_click_y;
    g_left_click_pending = 0;
    return 1;
}

int mouse_take_right_click(int *x, int *y)
{
    if (!g_right_click_pending)
        return 0;
    if (x) *x = g_right_click_x;
    if (y) *y = g_right_click_y;
    g_right_click_pending = 0;
    return 1;
}

int mouse_left_down(void)
{
    return g_mouse.left ? 1 : 0;
}

void mouse_set_visible(bool visible)
{
    if (!visible)
        mouse_clear_cursor();
    g_mouse.visible = visible;
    if (visible)
        mouse_draw_cursor();
}

void mouse_draw_cursor(void)
{
    if (!g_mouse.visible) {
        return;
    }

    if (framebuffer_is_available())
        framebuffer_draw_cursor((uint32_t)g_mouse.x, (uint32_t)g_mouse.y);
    else
        mouse_draw_cross(g_mouse.x, g_mouse.y);
}

void mouse_clear_cursor(void)
{
    if (framebuffer_is_available())
        framebuffer_erase_cursor();
    else {
        vgacon_set_cursor(g_mouse.y, g_mouse.x);
        vgacon_putchar(' ');
    }
}

void mouse_apply_usb_packet(void)
{
    int dx = 0;
    int dy = 0;
    bool left = false;
    bool right = false;
    bool middle = false;

    if (usb_mouse_read_packet(&dx, &dy, &left, &right, &middle) == 0) {
        bool was_left = g_mouse.left;
        bool was_right = g_mouse.right;
        bool moved = (dx != 0 || dy != 0);
        uint32_t width = framebuffer_is_available() ? framebuffer_get_width() : 80u;
        uint32_t height = framebuffer_is_available() ? framebuffer_get_height() : 25u;
        /* هامش من الحافة: الـ sprite متاع الـ cursor ما يطلعش برا الشاشة */
        uint32_t margin = framebuffer_is_available() ? 24u : 1u;
        int new_x = g_mouse.x + dx;
        int new_y = g_mouse.y - dy;

        if (new_x < 0) new_x = 0;
        if (new_y < 0) new_y = 0;
        if ((uint32_t)new_x + margin >= width) new_x = (int)(width - margin - 1u);
        if ((uint32_t)new_y + margin >= height) new_y = (int)(height - margin - 1u);

        /* نمسحو ونرسمو كان تحرك، وإلا ما نلمسوش الـ framebuffer */
        if (moved && g_mouse.visible)
            mouse_clear_cursor();
        g_mouse.x = new_x;
        g_mouse.y = new_y;
        g_mouse.left = left;
        g_mouse.right = right;
        g_mouse.middle = middle;
        if (left && !was_left) {
            g_left_click_x = new_x;
            g_left_click_y = new_y;
            g_left_click_pending = 1;
        }
        if (right && !was_right) {
            g_right_click_x = new_x;
            g_right_click_y = new_y;
            g_right_click_pending = 1;
        }
        if (moved && g_mouse.visible)
            mouse_draw_cursor();
    }
}

/* Simple device ops for mouse */
int mouse_dev_open(struct device *dev)
{
    (void)dev;
    return 0;
}

int mouse_dev_close(struct device *dev)
{
    (void)dev;
    return 0;
}

int mouse_dev_read(struct device *dev, void *buffer, size_t size)
{
    (void)dev;
    if (!buffer || size == 0)
        return 0;

    /* Provide x,y and buttons as three ints */
    struct {
        int x;
        int y;
        int buttons;
    } pkt;

    pkt.x = g_mouse.x;
    pkt.y = g_mouse.y;
    pkt.buttons = (g_mouse.left ? 1 : 0) | (g_mouse.right ? 2 : 0) | (g_mouse.middle ? 4 : 0);

    size_t tocopy = sizeof(pkt);
    if (size < tocopy) tocopy = size;
    memcpy(buffer, &pkt, tocopy);
    return (int)tocopy;
}

int mouse_dev_write(struct device *dev, const void *buffer, size_t size)
{
    (void)dev; (void)buffer; (void)size;
    return -1;
}

int mouse_dev_ioctl(struct device *dev, int cmd, void *arg)
{
    (void)dev; (void)cmd; (void)arg;
    return -1;
}

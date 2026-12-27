/*
 *  NebulaOS Keyboard Driver
 *
 *  مستخرج من linux/drivers/input/keyboard/atkbd.c + linux/drivers/tty/keyboard.c
 *  يتعامل مع IRQ1 ومنافذ 0x60/0x61 للوحة المفاتيح
 */

#include "../include/keyboard.h"
#include "../include/io.h"
#include "../include/vt.h"
#include "../include/types.h"
#include "../include/device_manager.h"
#include "../include/string.h"
#include "../include/serial.h"

/* ============================================================
   Hardware Constants (من atkbd.c)
   ============================================================ */
#define KBD_DATA_REG    0x60    /* منفذ بيانات لوحة المفاتيح */
#define KBD_STATUS_REG  0x64    /* منفذ حالة لوحة المفاتيح */
#define KBD_CMD_REG     0x64    /* منفذ أوامر المتحكم */

#define KBD_STATUS_OUT_BUF_FULL   0x01  /* buffer جاهز للقراءة */
#define KBD_STATUS_IN_BUF_FULL    0x02  /* buffer مشغول */

/* ============================================================
   Scan Code to ASCII conversion table
   (مستخرج من atkbd.c - atkbd_set0_keycodes)
   ============================================================ */
static unsigned char scancode_to_ascii[256] = {
    0,    /* 0x00 */
    0x1B, /* 0x01 ESC */
    '1',  /* 0x02 */
    '2',  /* 0x03 */
    '3',  /* 0x04 */
    '4',  /* 0x05 */
    '5',  /* 0x06 */
    '6',  /* 0x07 */
    '7',  /* 0x08 */
    '8',  /* 0x09 */
    '9',  /* 0x0A */
    '0',  /* 0x0B */
    '-',  /* 0x0C */
    '=',  /* 0x0D */
    '\b', /* 0x0E Backspace */
    '\t', /* 0x0F Tab */
    'q',  /* 0x10 */
    'w',  /* 0x11 */
    'e',  /* 0x12 */
    'r',  /* 0x13 */
    't',  /* 0x14 */
    'y',  /* 0x15 */
    'u',  /* 0x16 */
    'i',  /* 0x17 */
    'o',  /* 0x18 */
    'p',  /* 0x19 */
    '[',  /* 0x1A */
    ']',  /* 0x1B */
    '\n', /* 0x1C Enter */
    0,    /* 0x1D LCtrl */
    'a',  /* 0x1E */
    's',  /* 0x1F */
    'd',  /* 0x20 */
    'f',  /* 0x21 */
    'g',  /* 0x22 */
    'h',  /* 0x23 */
    'j',  /* 0x24 */
    'k',  /* 0x25 */
    'l',  /* 0x26 */
    ';',  /* 0x27 */
    '\'', /* 0x28 */
    '`',  /* 0x29 */
    0,    /* 0x2A LShift */
    '\\', /* 0x2B */
    'z',  /* 0x2C */
    'x',  /* 0x2D */
    'c',  /* 0x2E */
    'v',  /* 0x2F */
    'b',  /* 0x30 */
    'n',  /* 0x31 */
    'm',  /* 0x32 */
    ',',  /* 0x33 */
    '.',  /* 0x34 */
    '/',  /* 0x35 */
    0,    /* 0x36 RShift */
    0,    /* 0x37 */
    0,    /* 0x38 Alt */
    ' ',  /* 0x39 Space */
};

/* ============================================================
   Keyboard State (من keyboard.c)
   ============================================================ */
static bool shift_pressed = false;
static bool ctrl_pressed = false;
static bool alt_pressed = false;
static bool usb_alt_down = false;       /* set by the USB keyboard driver */
static bool caps_lock = false;
static char g_kbd_buffer[128];
static uint32_t g_kbd_head = 0;
static uint32_t g_kbd_tail = 0;

static void kbd_buffer_push(char c)
{
    uint32_t next = (g_kbd_head + 1) % sizeof(g_kbd_buffer);

    if (next == g_kbd_tail) {
        g_kbd_tail = (g_kbd_tail + 1) % sizeof(g_kbd_buffer);
    }

    g_kbd_buffer[g_kbd_head] = c;
    g_kbd_head = next;
}

int kbd_alt_down(void)
{
    return alt_pressed || usb_alt_down;
}

void kbd_set_usb_alt(int down)
{
    usb_alt_down = down != 0;
}

/* باش drivers أخرى (الماوس) تنجم تبعث أزرار */
void kbd_inject_char(char c)
{
    kbd_buffer_push(c);
}

static char apply_shift_symbol(char c)
{
    switch (c) {
        case '1': return '!';
        case '2': return '@';
        case '3': return '#';
        case '4': return '$';
        case '5': return '%';
        case '6': return '^';
        case '7': return '&';
        case '8': return '*';
        case '9': return '(';
        case '0': return ')';
        case '-': return '_';
        case '=': return '+';
        case '[': return '{';
        case ']': return '}';
        case ';': return ':';
        case '\'': return '"';
        case ',': return '<';
        case '.': return '>';
        case '/': return '?';
        case '\\': return '|';
        case '`': return '~';
        default: return c;
    }
}

/* ============================================================
   kbd_handle_scancode - معالجة scan code
   (مستخرج من keyboard.c - kbd_event)
   ============================================================ */
static bool extended = false;   /* وصلنا prefix 0xE0 */

/* Held keys for the SDK: [0] plain scancodes, [1] E0-prefixed ones */
static volatile uint8_t g_key_down[2][128];

int kbd_key_is_pressed(uint8_t scancode, int is_extended)
{
    return g_key_down[is_extended != 0][scancode & 0x7F];
}

int kbd_handle_scancode(uint8_t scancode)
{
    char c;
    bool was_extended;

    if (scancode == 0xE0) {
        extended = true;
        return 0;
    }
    was_extended = extended;
    extended = false;
    g_key_down[was_extended][scancode & 0x7F] = (scancode & 0x80) == 0;

    /* Scancode Set 1: key release is the same code + 0x80 */
    if (scancode & 0x80) {
        scancode &= 0x7F;
        if (scancode == 0x1D) ctrl_pressed = false;
        if (scancode == 0x38) alt_pressed = false;     /* left or right Alt */
        if (!was_extended && (scancode == 0x2A || scancode == 0x36))
            shift_pressed = false;
        return 0;
    }

    if (was_extended) {
        switch (scancode) {
        case 0x47: kbd_buffer_push(0x01); return 0; /* Home */
        case 0x49: kbd_buffer_push(0x15); return 0; /* PageUp   = Ctrl+U */
        case 0x4B: kbd_buffer_push(0x02); return 0; /* Left     = Ctrl+B */
        case 0x4D: kbd_buffer_push(0x06); return 0; /* Right    = Ctrl+F */
        case 0x4F: kbd_buffer_push(0x05); return 0; /* End */
        case 0x51: kbd_buffer_push(0x04); return 0; /* PageDown = Ctrl+D */
        case 0x53: kbd_buffer_push(0x7F); return 0; /* Delete */
        case 0x48: kbd_buffer_push(0x10); return 0; /* Up       = Ctrl+P */
        case 0x50: kbd_buffer_push(0x0E); return 0; /* Down     = Ctrl+N */
        case 0x2A: case 0x36: return 0;             /* fake shift */
        case 0x37: kbd_buffer_push(KBD_KEY_SCREENSHOT); return 0;  /* PrtSc */
        }
    }

    /* Caps Lock قبل فحص المدى، خاطر 0x3A > 0x39 */
    if (scancode == 0x3A) { caps_lock = !caps_lock; return 0; }

    /* Alt+Tab / Alt+Shift+Tab: the window manager switches windows. They are
     * sent as their own codes so a plain Tab keeps working. */
    if (alt_pressed && !was_extended && scancode == 0x0F) {
        kbd_buffer_push(shift_pressed ? KBD_KEY_ALT_SHIFT_TAB : KBD_KEY_ALT_TAB);
        return 0;
    }

    /* key press - تحويل scancode إلى حرف */
    if (scancode > 0x39)
        return 0;

    c = (char)scancode_to_ascii[scancode];
    if (c == 0) {
        /* modifier keys */
        if (scancode == 0x1D) { ctrl_pressed = true; return 0; }
        if (scancode == 0x38) { alt_pressed = true; return 0; }
        if (scancode == 0x2A || scancode == 0x36) { shift_pressed = true; return 0; }
        return 0;
    }

    if (ctrl_pressed && shift_pressed && !was_extended && scancode == 0x1F) {
        kbd_buffer_push(KBD_KEY_SCREENSHOT);        /* Ctrl+Shift+S */
        return 0;
    }

    /* Ctrl+Space opens Nebula Search: same code as Ctrl+K */
    if (ctrl_pressed && c == ' ') {
        kbd_buffer_push(0x0B);
        return 0;
    }

    /* تطبيق Ctrl */
    if (ctrl_pressed && c >= 'a' && c <= 'z') {
        c = c - 'a' + 1;
    }

    if (c >= 'a' && c <= 'z') {
        if (shift_pressed ^ caps_lock) {
            c = c - 'a' + 'A';
        }
    } else if (shift_pressed) {
        c = apply_shift_symbol(c);
    }

    kbd_buffer_push(c);

    return 0;
}

/* Forward declarations for device operations */
int kb_dev_open(struct device *dev);
int kb_dev_close(struct device *dev);
int kb_dev_read(struct device *dev, void *buffer, size_t size);
int kb_dev_write(struct device *dev, const void *buffer, size_t size);
int kb_dev_ioctl(struct device *dev, int cmd, void *arg);



/* ============================================================
   i8042 init: after the BIOS/GRUB the controller can be left with IRQ1 off,
   the keyboard clock disabled or the port disabled (real PCs); QEMU hides it.
   ============================================================ */
static int i8042_wait_in(void)
{
    uint32_t n;
    for (n = 0; n < 200000u; ++n)
        if ((inb(KBD_STATUS_REG) & KBD_STATUS_IN_BUF_FULL) == 0u)
            return 0;
    return -1;
}

static int i8042_wait_out(void)
{
    uint32_t n;
    for (n = 0; n < 200000u; ++n)
        if (inb(KBD_STATUS_REG) & KBD_STATUS_OUT_BUF_FULL)
            return 0;
    return -1;
}

static void i8042_flush(void)
{
    int n;
    for (n = 0; n < 64 && (inb(KBD_STATUS_REG) & KBD_STATUS_OUT_BUF_FULL); ++n)
        (void)inb(KBD_DATA_REG);
}

static int i8042_cmd(uint8_t cmd)
{
    if (i8042_wait_in() != 0) return -1;
    outb(cmd, KBD_CMD_REG);
    return 0;
}

/* sends a byte to the keyboard, waits for 0xFA (retries on 0xFE) */
static int kbd_send(uint8_t byte)
{
    int tries;
    for (tries = 0; tries < 3; ++tries) {
        uint8_t r;
        if (i8042_wait_in() != 0) return -1;
        outb(byte, KBD_DATA_REG);
        if (i8042_wait_out() != 0) return -1;
        r = inb(KBD_DATA_REG);
        if (r == 0xFAu) return 0;
        if (r != 0xFEu) return -1;
    }
    return -1;
}

static void kbd_hw_init(void)
{
    uint8_t cfg = 0;
    int have_cfg = 0;

    (void)i8042_cmd(0xADu);                 /* keyboard port off while we configure */
    (void)i8042_cmd(0xA7u);                 /* mouse port off (mouse_init turns it on) */
    i8042_flush();

    if (i8042_cmd(0x20u) == 0 && i8042_wait_out() == 0) {
        cfg = inb(KBD_DATA_REG);
        have_cfg = 1;
    }
    serial_write("[kbd] i8042 config before: ");
    if (have_cfg) serial_write_hex(cfg); else serial_write("none");
    serial_write("\n");

    cfg = (uint8_t)((cfg | 0x01u | 0x40u) & (uint8_t)~0x10u);   /* IRQ1 on, translate to set 1, kbd clock on */
    if (i8042_cmd(0x60u) == 0 && i8042_wait_in() == 0)
        outb(cfg, KBD_DATA_REG);

    (void)i8042_cmd(0xAEu);                 /* keyboard port on */
    i8042_flush();

    /* scancode set 2 (the controller translates it to set 1), then enable scanning */
    if (kbd_send(0xF0u) == 0)
        (void)kbd_send(0x02u);
    if (kbd_send(0xF4u) == 0)
        serial_write_line("[kbd] keyboard answered, scanning on");
    else
        serial_write_line("[kbd] no answer from a PS/2 keyboard (USB keyboard?)");
    i8042_flush();
}

/* ============================================================
   kbd_init - تهيئة لوحة المفاتيح
   (مستخرج من atkbd.c - atkbd_init)
   ============================================================ */
int kbd_init(void)
{
    shift_pressed = false;
    ctrl_pressed = false;
    alt_pressed = false;
    usb_alt_down = false;
    caps_lock = false;
    extended = false;
    g_kbd_head = 0;
    g_kbd_tail = 0;

    /* Register keyboard character device for userspace reads */
    device_manager_register_char_device("keyboard", 13, 0);

    static device_operations_t kb_ops;
    kb_ops.open = kb_dev_open;
    kb_ops.close = kb_dev_close;
    kb_ops.read = kb_dev_read;
    kb_ops.write = kb_dev_write;
    kb_ops.ioctl = kb_dev_ioctl;
    device_manager_set_operations("keyboard", &kb_ops);

    kbd_hw_init();
    return 0;
}

/* Simple device ops for keyboard */
int kb_dev_open(struct device *dev)
{
    (void)dev;
    return 0;
}

int kb_dev_close(struct device *dev)
{
    (void)dev;
    return 0;
}

int kb_dev_read(struct device *dev, void *buffer, size_t size)
{
    (void)dev;
    if (!buffer || size == 0)
        return 0;

    /* Read up to size bytes from internal keyboard ring buffer */
    int copied = 0;
    char ch;
    while ((size_t)copied < size && kbd_getchar_nonblock(&ch)) {
        ((char*)buffer)[copied++] = ch;
    }
    return copied;
}

int kb_dev_write(struct device *dev, const void *buffer, size_t size)
{
    (void)dev; (void)buffer; (void)size;
    return -1;
}

int kb_dev_ioctl(struct device *dev, int cmd, void *arg)
{
    (void)dev; (void)cmd; (void)arg;
    return -1;
}

int kbd_getchar_nonblock(char *out_char)
{
    if (!out_char || g_kbd_head == g_kbd_tail) {
        return 0;
    }

    *out_char = g_kbd_buffer[g_kbd_tail];
    g_kbd_tail = (g_kbd_tail + 1) % sizeof(g_kbd_buffer);
    return 1;
}

/* ============================================================
   IRQ1 Handler (تستدعى من interrupt handler)
   ============================================================ */
void keyboard_irq_handler(void *ignored)
{
    (void)ignored;

    int n;
    for (n = 0; n < 16; ++n) {              /* drain: one IRQ can carry several bytes */
        uint8_t status = inb(KBD_STATUS_REG);
        if (!(status & KBD_STATUS_OUT_BUF_FULL) || (status & 0x20u))
            break;                          /* empty, or mouse data (IRQ12 handler's) */
        kbd_handle_scancode(inb(KBD_DATA_REG));
    }
}

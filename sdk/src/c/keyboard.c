#include "../../include/nebula/keyboard.h"
#include "../../../include/keyboard.h"

int kbd_key_is_pressed(uint8_t scancode, int is_extended);

static char g_last_key;

nebula_bool keyboard_is_pressed(nebula_key_t key)
{
    nebula_u32 value = (nebula_u32)key;
    int extended = (value & NEBULA_KEY_EXTENDED) != 0u;
    nebula_u8 scancode = (nebula_u8)(value & 0xFFu);
    return kbd_key_is_pressed(scancode, extended) ? NEBULA_TRUE : NEBULA_FALSE;
}

char keyboard_get_char(void)
{
    char key;
    if (!kbd_getchar_nonblock(&key))
        return '\0';
    g_last_key = key;
    return key;
}

char keyboard_get_last_key(void)
{
    return g_last_key;
}

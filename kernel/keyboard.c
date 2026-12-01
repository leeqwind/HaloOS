#include "halo.h"

static const char plain[] =
    "\0\0331234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'\x60\0\\zxcvbnm,./\0*\0 ";
static const char shifted[] =
    "\0\033!@#$%^&*()_+\b\tQWERTYUIOP{}\r\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
int decode_scancode(unsigned s) {
    static unsigned shifts;
    static bool ext, caps, power_down;
    if (s == 0xe0) {
        ext = true;
        return 0;
    }
    bool ex = ext;
    ext = false;
    unsigned k = s & 127;
    bool down = !(s & 128);
    if (ex && k == 0x5e) {
        bool pressed = down && !power_down;
        power_down = down;
        return pressed ? KEY_POWER : 0;
    }
    if (k == 42 || k == 54) {
        unsigned bit = k == 42 ? 1 : 2;
        if (down)
            shifts |= bit;
        else
            shifts &= ~bit;
        return 0;
    }
    if (!down)
        return 0;
    if (ex) {
        switch (k) {
        case 72:
            return KEY_UP;
        case 80:
            return KEY_DOWN;
        case 75:
            return KEY_LEFT;
        case 77:
            return KEY_RIGHT;
        case 73:
            return KEY_PGUP;
        case 81:
            return KEY_PGDN;
        }
        return 0;
    }
    if (k == 58) {
        caps = !caps;
        return 0;
    }
    if (k == 59)
        return KEY_MODE;
    if (k == 60)
        return KEY_LANG;
    if (k == 41)
        return shifts ? '~' : 96;
    if (k >= sizeof plain - 1)
        return 0;
    int c = (shifts ? shifted : plain)[k];
    if (caps && ((c | 32) >= 'a' && (c | 32) <= 'z'))
        c ^= 32;
    return c;
}

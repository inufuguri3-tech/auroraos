/* AuroraOS kernel - PS/2 keyboard (polled, scancode set 1, US layout) */
#include "kernel.h"

static bool shift, e0;

static const char map_lo[128] = {
    0, 27, '1','2','3','4','5','6','7','8','9','0','-','=', '\b', '\t',
    'q','w','e','r','t','y','u','i','o','p','[',']','\n', 0, 'a','s',
    'd','f','g','h','j','k','l',';','\'','`', 0, '\\','z','x','c','v',
    'b','n','m',',','.','/', 0, '*', 0, ' ',
};
static const char map_hi[128] = {
    0, 27, '!','@','#','$','%','^','&','*','(',')','_','+', '\b', '\t',
    'Q','W','E','R','T','Y','U','I','O','P','{','}','\n', 0, 'A','S',
    'D','F','G','H','J','K','L',':','"','~', 0, '|','Z','X','C','V',
    'B','N','M','<','>','?', 0, '*', 0, ' ',
};

void kbd_init(void) {
    /* drain anything the firmware left in the controller */
    for (int i = 0; i < 64 && (inb(0x64) & 1); i++) (void)inb(0x60);
    shift = e0 = false;
}

int kbd_poll(void) {
    uint8_t st = inb(0x64);
    if (!(st & 1)) return KEY_NONE;
    uint8_t sc = inb(0x60);
    if (st & 0x20) return KEY_NONE;           /* byte from the mouse */
    if (sc == 0xE0) { e0 = true; return KEY_NONE; }
    bool rel = sc & 0x80;
    uint8_t code = sc & 0x7F;
    bool ext = e0;
    e0 = false;
    if (code == 0x2A || code == 0x36) { shift = !rel; return KEY_NONE; }
    if (rel) return KEY_NONE;
    if (ext) {
        switch (code) {
        case 0x48: return KEY_UP;
        case 0x50: return KEY_DOWN;
        case 0x4B: return KEY_LEFT;
        case 0x4D: return KEY_RIGHT;
        case 0x47: return KEY_HOME;
        case 0x4F: return KEY_END;
        case 0x49: return KEY_PGUP;
        case 0x51: return KEY_PGDN;
        case 0x53: return KEY_DELETE;
        case 0x1C: return KEY_ENTER;          /* keypad enter */
        case 0x5B: case 0x5C: return KEY_SUPER;
        default: return KEY_NONE;
        }
    }
    if (code >= 0x3B && code <= 0x44) return KEY_F1 + (code - 0x3B);
    if (code == 0x57) return KEY_F11;
    if (code == 0x58) return KEY_F12;
    char c = shift ? map_hi[code] : map_lo[code];
    return c ? (int)(unsigned char)c : KEY_NONE;
}

int kbd_wait(void) {
    for (;;) {
        int k = kbd_poll();
        if (k) return k;
        cpu_pause();
    }
}

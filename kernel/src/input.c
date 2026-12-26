/* AuroraOS kernel - PS/2 keyboard (scancode set 1, US layout) and PS/2 mouse */
#include "kernel.h"

extern volatile uint8_t kbd_q[256], mouse_q[256];
extern volatile uint32_t kbd_head, kbd_tail, mouse_head, mouse_tail;

bool mouse_present;
static int mods;
static bool e0;
static uint8_t mpkt[4];
static int mpkt_len = 3;          /* 4 with a scroll wheel (IntelliMouse) */
static int mlen;
static int mbuttons;

#define EVQ 128
static event_t evq[EVQ];
static int ev_head, ev_tail;

static void ev_push(const event_t *e) {
    int n = (ev_head + 1) % EVQ;
    if (n == ev_tail) return;
    evq[ev_head] = *e;
    ev_head = n;
}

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

/* ---------------- PS/2 controller helpers ---------------- */

static bool wait_write(void) {
    for (int i = 0; i < 100000; i++) if (!(inb(0x64) & 2)) return true;
    return false;
}

static bool wait_read(void) {
    for (int i = 0; i < 100000; i++) if (inb(0x64) & 1) return true;
    return false;
}

static void ctl_cmd(uint8_t c) { wait_write(); outb(0x64, c); }

static int mouse_cmd(uint8_t c) {
    ctl_cmd(0xD4);
    wait_write();
    outb(0x60, c);
    for (int tries = 0; tries < 8; tries++) {
        if (!wait_read()) return -1;
        uint8_t b = inb(0x60);
        if (b == 0xFA) return 0;
        if (b == 0xFE) return -2;
    }
    return -1;
}

void input_init(void) {
    __asm__ volatile("cli");
    for (int i = 0; i < 64 && (inb(0x64) & 1); i++) (void)inb(0x60);
    ctl_cmd(0xA8);                         /* enable the auxiliary (mouse) port */
    ctl_cmd(0x20);                         /* read controller configuration */
    uint8_t cfg = wait_read() ? inb(0x60) : 0x47;
    cfg |= 0x03;                           /* IRQ1 + IRQ12 */
    cfg &= ~0x20;                          /* mouse clock on */
    cfg |= 0x40;                           /* scancode translation (set 1) */
    ctl_cmd(0x60);
    wait_write();
    outb(0x60, cfg);
    mouse_present = mouse_cmd(0xF6) == 0;
    if (mouse_present) {
        /* the IntelliMouse "knock": sample rates 200, 100, 80, then ask for the ID */
        static const uint8_t rates[3] = { 200, 100, 80 };
        for (int i = 0; i < 3; i++) { mouse_cmd(0xF3); mouse_cmd(rates[i]); }
        if (mouse_cmd(0xF2) == 0 && wait_read()) { uint8_t id = inb(0x60); if (id == 3 || id == 4) mpkt_len = 4; }
        mouse_present = mouse_cmd(0xF4) == 0;
    }
    for (int i = 0; i < 64 && (inb(0x64) & 1); i++) (void)inb(0x60);
    kbd_head = kbd_tail = mouse_head = mouse_tail = 0;
    mods = 0; e0 = false; mlen = 0; mbuttons = 0;
    ev_head = ev_tail = 0;
    kprintf("input: PS/2 keyboard ready, mouse %s%s\n", mouse_present ? "ready" : "not found", mpkt_len == 4 ? " (wheel)" : "");
    if (irq_enabled) __asm__ volatile("sti");
}

void kbd_init(void) {
    for (int i = 0; i < 64 && (inb(0x64) & 1); i++) (void)inb(0x60);
    mods = 0; e0 = false;
}

/* ---------------- decoding ---------------- */

static void kbd_byte(uint8_t sc) {
    if (sc == 0xE0) { e0 = true; return; }
    if (sc == 0xE1) return;                  /* pause key prefix: ignored */
    bool rel = sc & 0x80;
    uint8_t code = sc & 0x7F;
    bool ext = e0;
    e0 = false;
    int key = 0, modbit = 0;
    if (ext) {
        switch (code) {
        case 0x48: key = KEY_UP; break;
        case 0x50: key = KEY_DOWN; break;
        case 0x4B: key = KEY_LEFT; break;
        case 0x4D: key = KEY_RIGHT; break;
        case 0x47: key = KEY_HOME; break;
        case 0x4F: key = KEY_END; break;
        case 0x49: key = KEY_PGUP; break;
        case 0x51: key = KEY_PGDN; break;
        case 0x53: key = KEY_DELETE; break;
        case 0x52: key = KEY_INSERT; break;
        case 0x1C: key = KEY_ENTER; break;
        case 0x1D: key = KEY_CTRL; modbit = MOD_CTRL; break;
        case 0x38: key = KEY_ALT; modbit = MOD_ALT; break;
        case 0x5B: case 0x5C: key = KEY_SUPER; modbit = MOD_SUPER; break;
        case 0x5D: key = KEY_MENU; break;
        case 0x35: key = '/'; break;
        default: return;                     /* fake shifts etc. */
        }
    } else {
        switch (code) {
        case 0x2A: case 0x36: key = KEY_SHIFT; modbit = MOD_SHIFT; break;
        case 0x1D: key = KEY_CTRL; modbit = MOD_CTRL; break;
        case 0x38: key = KEY_ALT; modbit = MOD_ALT; break;
        case 0x3A: key = KEY_CAPS; break;
        case 0x57: key = KEY_F11; break;
        case 0x58: key = KEY_F12; break;
        default:
            if (code >= 0x3B && code <= 0x44) key = KEY_F1 + (code - 0x3B);
            else if (code < 128 && map_lo[code]) key = (unsigned char)map_lo[code];
            break;
        }
    }
    if (!key) return;
    if (modbit) { if (rel) mods &= ~modbit; else mods |= modbit; }
    event_t e = { 0 };
    e.type = rel ? EV_KEY_UP : EV_KEY_DOWN;
    e.key = key;
    e.mods = mods;
    if (!ext && code < 128 && map_lo[code] && key < 0x100) {
        char c = (mods & MOD_SHIFT) ? map_hi[code] : map_lo[code];
        if (c >= ' ' && c < 127) e.ch = c;
    }
    ev_push(&e);
}

static void mouse_byte(uint8_t b) {
    if (mlen == 0 && !(b & 0x08)) return;    /* resynchronise on the "always 1" bit */
    mpkt[mlen++] = b;
    if (mlen < mpkt_len) return;
    mlen = 0;
    uint8_t f = mpkt[0];
    if (f & 0xC0) return;                    /* overflow: drop the packet */
    int dx = (int)mpkt[1] - ((f << 4) & 0x100);
    int dy = (int)mpkt[2] - ((f << 3) & 0x100);
    if (dx || dy) {
        event_t e = { 0 };
        e.type = EV_MOUSE_MOVE; e.dx = dx; e.dy = -dy; e.mods = mods;
        ev_push(&e);
    }
    int nb = f & 7;
    for (int bit = 1; bit <= 4; bit <<= 1) {
        if ((nb ^ mbuttons) & bit) {
            event_t e = { 0 };
            e.type = (nb & bit) ? EV_MOUSE_DOWN : EV_MOUSE_UP;
            e.button = bit; e.mods = mods;
            ev_push(&e);
        }
    }
    mbuttons = nb;
    if (mpkt_len == 4 && (mpkt[3] & 0x0F)) {
        int z = mpkt[3] & 0x0F;
        if (z & 8) z -= 16;
        event_t e = { 0 };
        e.type = EV_MOUSE_WHEEL; e.dy = z; e.mods = mods;
        ev_push(&e);
    }
}

void input_pump(void) {
    if (!irq_enabled) {
        for (int i = 0; i < 64 && (inb(0x64) & 1); i++) {
            uint8_t st = inb(0x64);
            uint8_t b = inb(0x60);
            if (st & 0x20) mouse_byte(b); else kbd_byte(b);
        }
    }
    while (kbd_tail != kbd_head) { uint8_t b = kbd_q[kbd_tail]; kbd_tail = (kbd_tail + 1) % 256; kbd_byte(b); }
    while (mouse_tail != mouse_head) { uint8_t b = mouse_q[mouse_tail]; mouse_tail = (mouse_tail + 1) % 256; mouse_byte(b); }
}

bool input_pending(void) {
    return ev_head != ev_tail || kbd_tail != kbd_head || mouse_tail != mouse_head;
}

bool input_next(event_t *ev) {
    input_pump();
    if (ev_head == ev_tail) return false;
    *ev = evq[ev_tail];
    ev_tail = (ev_tail + 1) % EVQ;
    return true;
}

int kbd_poll(void) {
    event_t e;
    while (input_next(&e)) {
        if (e.type != EV_KEY_DOWN) continue;
        if (e.key == KEY_SHIFT || e.key == KEY_CTRL || e.key == KEY_ALT) continue;
        return e.ch ? e.ch : e.key;
    }
    return KEY_NONE;
}

int kbd_wait(void) {
    for (;;) {
        int k = kbd_poll();
        if (k) return k;
        cpu_idle();
    }
}

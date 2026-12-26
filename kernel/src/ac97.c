/* AuroraOS - Intel ICH AC'97 sound driver (PCM out, polled, 48 kHz stereo 16-bit).
 * VirtualBox ("ICH AC97" audio controller) and QEMU (-device AC97) emulate it. */
#include "desktop.h"

#define NBUF 32
#define FRAMES 1024                    /* per buffer: about 21 ms */

typedef struct __attribute__((packed)) { uint32_t addr; uint16_t samples; uint16_t flags; } bdl_t;

static bool present;
static uint16_t nam, nabm;             /* mixer and bus-master I/O ports */
static bdl_t *bdl;
static uint64_t bdl_phys;
static int16_t *bufs[NBUF];
static uint64_t buf_phys[NBUF];
static audio_source_t source;
static bool running;
static int filled_upto;                /* next buffer index to fill */
static uint32_t rate = 48000;

#define PO_BDBAR 0x10
#define PO_CIV   0x14
#define PO_LVI   0x15
#define PO_SR    0x16
#define PO_CR    0x1B
#define GLOB_CNT 0x2C
#define GLOB_STA 0x30

bool audio_present(void) { return present; }
uint32_t audio_rate(void) { return rate; }
bool audio_playing(void) { return running && source; }

bool audio_init(void) {
    pci_dev_t d;
    if (!pci_find(0x8086, 0x2415, &d) && !pci_find_class(0x04, 0x01, &d)) { kprintf("audio: no AC'97 controller\n"); return false; }
    bool io0, io1;
    uint64_t b0 = pci_bar(&d, 0, &io0), b1 = pci_bar(&d, 1, &io1);
    if (!io0 || !io1 || !b0 || !b1) { kprintf("audio: unsupported controller (not I/O mapped)\n"); return false; }
    nam = (uint16_t)b0; nabm = (uint16_t)b1;
    pci_enable_busmaster(&d);
    /* cold reset, then wait for the codec */
    outl(nabm + GLOB_CNT, 0x2);
    sleep_ms(20);
    for (int i = 0; i < 100 && !(inl(nabm + GLOB_STA) & 0x100); i++) sleep_ms(2);
    outw(nam + 0x00, 0);               /* reset the mixer */
    sleep_ms(5);
    outw(nam + 0x02, 0x0000);          /* master volume: max, unmuted */
    outw(nam + 0x18, 0x0808);          /* PCM out volume: 0 dB */
    if (inw(nam + 0x28) & 1) {         /* variable rate audio supported: ask for 48 kHz */
        outw(nam + 0x2A, inw(nam + 0x2A) | 1);
        outw(nam + 0x2C, 48000);
        uint16_t r = inw(nam + 0x2C);
        if (r) rate = r;
    }
    bdl_phys = pmm_alloc(sizeof(bdl_t) * NBUF, 4096);
    if (!bdl_phys) return false;
    bdl = phys_to_virt(bdl_phys);
    for (int i = 0; i < NBUF; i++) {
        buf_phys[i] = pmm_alloc(FRAMES * 4, 4096);
        if (!buf_phys[i]) return false;
        bufs[i] = phys_to_virt(buf_phys[i]);
        bdl[i].addr = (uint32_t)buf_phys[i];
        bdl[i].samples = FRAMES * 2;   /* 16-bit samples, both channels */
        bdl[i].flags = 0;
    }
    present = true;
    kprintf("audio: AC'97 at %x/%x, %u Hz\n", nam, nabm, rate);
    return true;
}

static void box_reset(void) {
    outb(nabm + PO_CR, 0);
    outb(nabm + PO_CR, 0x02);
    for (int i = 0; i < 1000 && (inb(nabm + PO_CR) & 0x02); i++) io_wait();
    outw(nabm + PO_SR, 0x1C);          /* clear status bits */
}

static void fill(int i) {
    int16_t *b = bufs[i];
    int got = source ? source(b, FRAMES) : 0;
    int vol = S.volume;                /* 0..100, applied in software */
    for (int k = 0; k < got * 2; k++) b[k] = (int16_t)(b[k] * vol / 100);
    if (got < FRAMES) memset(b + got * 2, 0, (size_t)(FRAMES - got) * 4);
    if (!got) source = 0;
}

static uint64_t silent_ms;

void audio_play(audio_source_t src) {
    if (!present) { source = src; running = true; silent_ms = uptime_ms(); return; }
    box_reset();
    source = src;
    outl(nabm + PO_BDBAR, (uint32_t)bdl_phys);
    for (int i = 0; i < NBUF; i++) fill(i);
    filled_upto = 0;
    outb(nabm + PO_LVI, NBUF - 1);
    outb(nabm + PO_CR, 0x01);          /* run */
    running = true;
}

void audio_stop(void) {
    source = 0;
    running = false;
    if (present) box_reset();
    running = false;
}

/* refill buffers the controller has finished with; called from the main loop */
void audio_pump(void) {
    if (!running) return;
    if (!present) {
        /* no sound card: keep the music moving in time, silently */
        static int16_t scratch[FRAMES * 2];
        uint64_t now = uptime_ms();
        int frames = (int)((now - silent_ms) * rate / 1000);
        if (frames <= 0) return;
        silent_ms = now;
        while (frames > 0 && source) {
            int k = MIN(frames, FRAMES);
            if (!source(scratch, k)) source = 0;
            frames -= k;
        }
        if (!source) running = false;
        return;
    }
    int civ = inb(nabm + PO_CIV) & 31;
    int guard = 0;
    while (filled_upto != civ && guard++ < NBUF) {
        fill(filled_upto);
        filled_upto = (filled_upto + 1) % NBUF;
    }
    outb(nabm + PO_LVI, (uint8_t)((civ + NBUF - 1) % NBUF));
    uint16_t sr = inw(nabm + PO_SR);
    if (sr & 0x1C) outw(nabm + PO_SR, sr & 0x1C);
    if ((sr & 1) && source) outb(nabm + PO_CR, 0x01);   /* halted (ran dry): restart */
}

/* a short two-tone chime, used by the timer */
static int beep_pos;
static int beep_src(int16_t *out, int frames) {
    int total = (int)rate * 35 / 100;
    int n = 0;
    for (; n < frames && beep_pos < total; n++, beep_pos++) {
        int f = beep_pos < total / 2 ? 880 : 1320;
        int period = (int)rate / f;
        int ph = beep_pos % period;
        int tri = ph < period / 2 ? (ph * 4 * 6000 / period - 6000) : (6000 - (ph - period / 2) * 4 * 6000 / period);
        int env = (total - beep_pos) * 100 / total;
        int16_t v = (int16_t)(tri * env / 100);
        out[n * 2] = v; out[n * 2 + 1] = v;
    }
    return n;
}

void desktop_beep(void) {
    if (!present || audio_playing()) return;
    beep_pos = 0;
    audio_play(beep_src);
}

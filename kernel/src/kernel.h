/* AuroraOS kernel - shared declarations */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>

#ifdef AURORA_BUILD
#define AURORA_VERSION AURORA_BUILD
#else
#define AURORA_VERSION "dev"
#endif

/* ---- port I/O and CPU helpers ---- */
static inline void outb(uint16_t port, uint8_t v) { __asm__ volatile("outb %0, %1" :: "a"(v), "Nd"(port)); }
static inline uint8_t inb(uint16_t port) { uint8_t v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port)); return v; }
static inline void outw(uint16_t port, uint16_t v) { __asm__ volatile("outw %0, %1" :: "a"(v), "Nd"(port)); }
static inline uint16_t inw(uint16_t port) { uint16_t v; __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(port)); return v; }
static inline void outl(uint16_t port, uint32_t v) { __asm__ volatile("outl %0, %1" :: "a"(v), "Nd"(port)); }
static inline uint32_t inl(uint16_t port) { uint32_t v; __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(port)); return v; }
static inline void io_wait(void) { outb(0x80, 0); }
static inline void hcf(void) { for (;;) __asm__ volatile("cli; hlt"); }
static inline uint64_t rdtsc(void) { uint32_t lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); return ((uint64_t)hi << 32) | lo; }
static inline void cpu_pause(void) { __asm__ volatile("pause"); }
static inline uint64_t rdmsr(uint32_t msr) { uint32_t lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr)); return ((uint64_t)hi << 32) | lo; }
static inline void wrmsr(uint32_t msr, uint64_t v) { __asm__ volatile("wrmsr" :: "c"(msr), "a"((uint32_t)v), "d"((uint32_t)(v >> 32))); }

#define ALIGN_UP(x, a) (((x) + ((a) - 1)) & ~((uint64_t)(a) - 1))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : ((v) > (hi) ? (hi) : (v)))

/* ---- string.c ---- */
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
void *memmove(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
const char *strstr(const char *h, const char *n);
const char *stristr(const char *h, const char *n);
void strlcpy(char *d, const char *s, size_t n);
int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int snprintf(char *buf, size_t size, const char *fmt, ...);

/* ---- serial.c ---- */
void serial_init(void);
void serial_write(const char *s);
void kprintf(const char *fmt, ...);

/* ---- idt.c / irq.c ---- */
void idt_init(void);
void idt_set(int vec, uint64_t handler);
bool irq_init(void);            /* PIC + PIT + keyboard/mouse IRQs; false = use polling */
extern bool irq_enabled;
extern volatile uint64_t irq_ticks;
void irq_dispatch(int irq);
void cpu_idle(void);            /* waits for the next interrupt (or a short pause when polling) */

/* ---- mem.c ---- */
extern uint64_t hhdm_offset;
static inline void *phys_to_virt(uint64_t p) { return (void *)(p + hhdm_offset); }
void mem_init(void *memmap_response, uint64_t hhdm);
void heap_init(void);
uint64_t pmm_alloc(size_t bytes, size_t align);    /* physical, zeroed, below 4 GiB */
void *kmalloc(size_t bytes);                        /* heap, 16-byte aligned, not zeroed */
void *kzalloc(size_t bytes);
void kfree(void *p);
void *kalloc(size_t bytes);                         /* = kzalloc (kept for older call sites) */
void *map_mmio(uint64_t phys, size_t size);
uint64_t mem_usable_mib(void);
uint64_t heap_free_bytes(void);

/* ---- timer ---- */
void timer_init(void);
void sleep_ms(uint32_t ms);
uint64_t uptime_ms(void);

/* ---- rtc.c ---- */
typedef struct { int year, month, day, hour, minute, second, weekday; } datetime_t;
void rtc_read(datetime_t *t);
void rtc_read_local(datetime_t *t);         /* with the time-zone offset from the settings */
extern int rtc_offset_min;
int days_in_month(int year, int month);
int weekday_of(int year, int month, int day);   /* 0 = Sunday */

/* ---- pci.c ---- */
typedef struct {
    uint8_t bus, dev, fn;
    uint16_t vendor, device;
    uint8_t class_code, subclass, prog_if;
} pci_dev_t;
uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off);
void pci_write32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint32_t v);
int pci_scan(pci_dev_t *out, int max);
uint64_t pci_bar(const pci_dev_t *d, int bar, bool *is_io);
void pci_enable_busmaster(const pci_dev_t *d);
bool pci_find(uint16_t vendor, uint16_t device, pci_dev_t *out);
bool pci_find_class(uint8_t cls, uint8_t sub, pci_dev_t *out);

/* ---- input.c (PS/2 keyboard and mouse) ---- */
enum {
    KEY_NONE = 0, KEY_BACKSPACE = '\b', KEY_TAB = '\t', KEY_ENTER = '\n', KEY_ESC = 27, KEY_SPACE = ' ',
    KEY_UP = 0x100, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_HOME, KEY_END, KEY_PGUP, KEY_PGDN,
    KEY_DELETE, KEY_INSERT, KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8, KEY_F9,
    KEY_F10, KEY_F11, KEY_F12, KEY_SUPER, KEY_SHIFT, KEY_CTRL, KEY_ALT, KEY_CAPS, KEY_MENU,
};
enum { MOD_SHIFT = 1, MOD_CTRL = 2, MOD_ALT = 4, MOD_SUPER = 8 };
enum { EV_NONE, EV_KEY_DOWN, EV_KEY_UP, EV_MOUSE_MOVE, EV_MOUSE_DOWN, EV_MOUSE_UP, EV_MOUSE_WHEEL };
enum { BTN_LEFT = 1, BTN_RIGHT = 2, BTN_MIDDLE = 4 };
typedef struct {
    int type;
    int key;        /* key code (letters/digits as lowercase ASCII) */
    int ch;         /* printable character after Shift, or 0 */
    int mods;
    int dx, dy;     /* mouse movement */
    int button;     /* mouse button for down/up */
    int x, y;       /* pointer position, filled in by the window system */
} event_t;
void input_init(void);
void input_pump(void);              /* polls the controller when interrupts are not in use */
bool input_next(event_t *ev);
bool input_pending(void);
int kbd_poll(void);                 /* simple API for the installer: next pressed key or 0 */
int kbd_wait(void);
void kbd_init(void);
extern bool mouse_present;

/* ---- disks ---- */
typedef struct disk {
    char name[16];
    char model[41];
    uint64_t sectors;
    bool removable;
    bool (*read)(struct disk *d, uint64_t lba, uint32_t count, void *buf);
    bool (*write)(struct disk *d, uint64_t lba, uint32_t count, const void *buf);
    bool (*flush)(struct disk *d);
    void *priv;
} disk_t;
#define MAX_DISKS 8
extern disk_t disks[MAX_DISKS];
extern int disk_count;
disk_t *disk_register(void);
void disk_probe_all(void);
void ata_probe(void);
void ahci_probe(const pci_dev_t *pci);
bool disk_read(disk_t *d, uint64_t lba, uint32_t count, void *buf);
bool disk_write(disk_t *d, uint64_t lba, uint32_t count, const void *buf);

/* ---- gfx.c: surfaces and drawing ---- */
typedef struct {
    uint32_t *px;
    int w, h, pitch;            /* pitch in pixels */
    int cx0, cy0, cx1, cy1;     /* clip rectangle: x in [cx0, cx1), y in [cy0, cy1) */
} surface_t;

extern surface_t screen;        /* the real framebuffer */
bool fb_init(void *addr, uint64_t w, uint64_t h, uint64_t pitch_bytes, uint16_t bpp);
uint32_t rgb(uint8_t r, uint8_t g, uint8_t b);
uint32_t mix(uint32_t d, uint32_t c, unsigned a);
surface_t *surface_new(int w, int h);
void surface_free(surface_t *s);
void surface_view(surface_t *view, surface_t *parent, int x, int y, int w, int h);  /* sub-rectangle */
void clip_set(surface_t *s, int x, int y, int w, int h);
void clip_reset(surface_t *s);
void fill_rect(surface_t *s, int x, int y, int w, int h, uint32_t c);
void blend_rect(surface_t *s, int x, int y, int w, int h, uint32_t c, uint8_t alpha);
void fill_round(surface_t *s, int x, int y, int w, int h, int r, uint32_t c, uint8_t alpha);
void stroke_round(surface_t *s, int x, int y, int w, int h, int r, uint32_t c, uint8_t alpha);
void fill_circle(surface_t *s, int cx, int cy, int r, uint32_t c, uint8_t alpha);
void stroke_circle(surface_t *s, int cx, int cy, int r, int width, uint32_t c, uint8_t alpha);
void shadow_round(surface_t *s, int x, int y, int w, int h, int r, int spread, uint8_t strength);
void acrylic_round(surface_t *s, const surface_t *blur, int x, int y, int w, int h, int r, uint32_t tint, uint8_t alpha);
void blit(surface_t *d, const surface_t *src, int sx, int sy, int w, int h, int dx, int dy);
void blit_round(surface_t *d, const surface_t *src, int sx, int sy, int w, int h, int dx, int dy, int r);
void blit_scaled(surface_t *d, const surface_t *src, int dx, int dy, int dw, int dh);
void draw_gradient(surface_t *s, uint32_t top, uint32_t bottom);
void draw_logo(surface_t *s, int cx, int cy, int size);
/* the original 5x7 bitmap font, used when the asset fonts are unavailable */
void draw_text_5x7(surface_t *s, int x, int y, const char *t, uint32_t c, int scale);
int text_width_5x7(const char *t, int scale);
extern const uint8_t font5x7[95][7];

/* ---- assets.c: fonts, icons, images from assets.bin ---- */
enum { F_BODY, F_SMALL, F_LARGE, F_SEMI, F_SUBTITLE, F_TITLE, F_DISPLAY, F_DATE, F_CLOCK, F_COUNT };
typedef struct { int w, h, type; const uint8_t *data; uint32_t size; } asset_t;
bool assets_init(const void *data, uint64_t size);
bool assets_loaded(void);
const asset_t *asset_find(const char *name);
surface_t *asset_decode_image(const char *name);      /* QOI or RGBA -> new surface */
surface_t *qoi_decode_mem(const uint8_t *data, uint32_t size);
uint8_t *qoi_encode(const surface_t *s, uint32_t *out_size);   /* kmalloc'd */
int text_draw(surface_t *s, int font, int x, int y, const char *t, uint32_t color);
int text_draw_fit(surface_t *s, int font, int x, int y, int maxw, const char *t, uint32_t color);
void text_draw_center(surface_t *s, int font, int cx, int y, const char *t, uint32_t color);
int text_width(int font, const char *t);
int font_height(int font);
int font_ascent(int font);
void draw_icon(surface_t *s, const char *icon, int size, int x, int y);
void draw_icon_alpha(surface_t *s, const char *icon, int size, int x, int y, uint8_t alpha);
void draw_glyph(surface_t *s, const char *glyph, int size, int x, int y, uint32_t color);
void draw_image(surface_t *s, const char *name, int x, int y);

/* ---- boot information (main.c) ---- */
typedef struct { const char *name; const void *data; uint64_t size; } bootfile_t;
const bootfile_t *bootfile_find(const char *name);
const char *firmware_name(void);
const char *cmdline_get(void);
extern const char *boot_mode_name;

/* ---- installer ---- */
bool installer_run(void);     /* returns false if the user chose to try AuroraOS instead */
typedef void (*progress_fn)(int percent, const char *what);
bool install_to_disk(disk_t *d, progress_fn progress, char *err, size_t errlen);

/* ---- desktop (wm.c, shell.c, apps.c) ---- */
void desktop_run(void);

/* ---- power ---- */
void reboot(void);
void power_off(void);

/* AuroraOS kernel - shared declarations */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>

#define AURORA_VERSION "0.2.0"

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

#define ALIGN_UP(x, a) (((x) + ((a) - 1)) & ~((uint64_t)(a) - 1))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

/* ---- string.c ---- */
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
void *memmove(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
const char *strstr(const char *h, const char *n);
int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int snprintf(char *buf, size_t size, const char *fmt, ...);

/* ---- serial.c ---- */
void serial_init(void);
void serial_write(const char *s);
void kprintf(const char *fmt, ...);

/* ---- idt.c ---- */
void idt_init(void);

/* ---- mem.c ---- */
extern uint64_t hhdm_offset;
static inline void *phys_to_virt(uint64_t p) { return (void *)(p + hhdm_offset); }
static inline uint64_t virt_to_phys_hhdm(const void *v) { return (uint64_t)v - hhdm_offset; }
void mem_init(void *memmap_response, uint64_t hhdm);
uint64_t pmm_alloc(size_t bytes, size_t align);    /* physical address, zeroed, below 4 GiB; 0 on failure */
void *kalloc(size_t bytes);                         /* virtual (HHDM) pointer, zeroed, never freed */
void *map_mmio(uint64_t phys, size_t size);         /* maps uncached into the HHDM, returns virtual */
uint64_t mem_usable_mib(void);

/* ---- timer (tsc-based busy wait) ---- */
void timer_init(void);
void sleep_ms(uint32_t ms);
uint64_t uptime_ms(void);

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

/* ---- kbd.c ---- */
enum {
    KEY_NONE = 0, KEY_ENTER = '\n', KEY_BACKSPACE = '\b', KEY_ESC = 27, KEY_TAB = '\t',
    KEY_UP = 0x100, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_HOME, KEY_END, KEY_PGUP, KEY_PGDN,
    KEY_DELETE, KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8, KEY_F9,
    KEY_F10, KEY_F11, KEY_F12, KEY_SUPER,
};
void kbd_init(void);
int kbd_poll(void);     /* returns a key code or KEY_NONE */
int kbd_wait(void);     /* blocks until a key is pressed */

/* ---- disk.c / ata.c / ahci.c ---- */
typedef struct disk {
    char name[16];
    char model[41];
    uint64_t sectors;            /* 512-byte sectors */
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

/* ---- fb.c ---- */
typedef struct {
    uint32_t *pixels;
    uint32_t width, height, pitch; /* pitch in pixels */
} surface_t;

extern surface_t screen;
bool fb_init(void *addr, uint64_t w, uint64_t h, uint64_t pitch_bytes, uint16_t bpp);
uint32_t rgb(uint8_t r, uint8_t g, uint8_t b);
void fill_rect(surface_t *s, int x, int y, int w, int h, uint32_t c);
void fill_round_rect(surface_t *s, int x, int y, int w, int h, int r, uint32_t c);
void blend_rect(surface_t *s, int x, int y, int w, int h, uint32_t c, uint8_t alpha);
void draw_text(surface_t *s, int x, int y, const char *t, uint32_t c, int scale);
int text_width(const char *t, int scale);
void draw_gradient(surface_t *s, uint32_t top, uint32_t bottom);
void draw_logo(surface_t *s, int cx, int cy, int size);

/* ---- font.c ---- */
extern const uint8_t font5x7[95][7];

/* ---- boot information collected in main.c ---- */
typedef struct {
    const char *name;     /* module string, e.g. "limine-bios.sys" */
    const void *data;
    uint64_t size;
} bootfile_t;
const bootfile_t *bootfile_find(const char *name);
const char *firmware_name(void);
const char *cmdline_get(void);

/* ---- installer.c / install.c ---- */
void installer_run(void);
typedef void (*progress_fn)(int percent, const char *what);
bool install_to_disk(disk_t *d, progress_fn progress, char *err, size_t errlen);

/* ---- power ---- */
void reboot(void);

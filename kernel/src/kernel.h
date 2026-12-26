/* AuroraOS kernel - shared declarations */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>

#define AURORA_VERSION "0.1.0"

/* port I/O */
static inline void outb(uint16_t port, uint8_t v) { __asm__ volatile("outb %0, %1" :: "a"(v), "Nd"(port)); }
static inline uint8_t inb(uint16_t port) { uint8_t v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port)); return v; }
static inline void hcf(void) { for (;;) __asm__ volatile("cli; hlt"); }

/* string.c */
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
void *memmove(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int snprintf(char *buf, size_t size, const char *fmt, ...);

/* serial.c */
void serial_init(void);
void serial_write(const char *s);
void kprintf(const char *fmt, ...);

/* fb.c */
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

/* font.c */
extern const uint8_t font5x7[95][7];

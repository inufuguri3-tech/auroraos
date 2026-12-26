/* AuroraOS kernel - framebuffer drawing primitives (32-bit XRGB) */
#include "kernel.h"

surface_t screen;

bool fb_init(void *addr, uint64_t w, uint64_t h, uint64_t pitch_bytes, uint16_t bpp) {
    if (bpp != 32) return false;
    screen.pixels = addr;
    screen.width = (uint32_t)w;
    screen.height = (uint32_t)h;
    screen.pitch = (uint32_t)(pitch_bytes / 4);
    return true;
}

uint32_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b; }

static inline bool clip(surface_t *s, int *x, int *y, int *w, int *h) {
    if (*x < 0) { *w += *x; *x = 0; }
    if (*y < 0) { *h += *y; *y = 0; }
    if (*x + *w > (int)s->width) *w = (int)s->width - *x;
    if (*y + *h > (int)s->height) *h = (int)s->height - *y;
    return *w > 0 && *h > 0;
}

void fill_rect(surface_t *s, int x, int y, int w, int h, uint32_t c) {
    if (!clip(s, &x, &y, &w, &h)) return;
    for (int j = 0; j < h; j++) {
        uint32_t *row = s->pixels + (size_t)(y + j) * s->pitch + x;
        for (int i = 0; i < w; i++) row[i] = c;
    }
}

static inline uint32_t mix(uint32_t d, uint32_t c, unsigned a) {
    unsigned ia = 255 - a;
    uint32_t r = (((c >> 16) & 255) * a + ((d >> 16) & 255) * ia) / 255;
    uint32_t g = (((c >> 8) & 255) * a + ((d >> 8) & 255) * ia) / 255;
    uint32_t b = ((c & 255) * a + (d & 255) * ia) / 255;
    return (r << 16) | (g << 8) | b;
}

void blend_rect(surface_t *s, int x, int y, int w, int h, uint32_t c, uint8_t alpha) {
    if (!clip(s, &x, &y, &w, &h)) return;
    for (int j = 0; j < h; j++) {
        uint32_t *row = s->pixels + (size_t)(y + j) * s->pitch + x;
        for (int i = 0; i < w; i++) row[i] = mix(row[i], c, alpha);
    }
}

/* Rounded rectangle with a 1-pixel anti-aliased edge approximation. */
void fill_round_rect(surface_t *s, int x, int y, int w, int h, int r, uint32_t c) {
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    for (int j = 0; j < h; j++) {
        int py = y + j;
        if (py < 0 || py >= (int)s->height) continue;
        int dy = j < r ? r - j - 1 : (j >= h - r ? j - (h - r) : -1);
        for (int i = 0; i < w; i++) {
            int px = x + i;
            if (px < 0 || px >= (int)s->width) continue;
            int dx = i < r ? r - i - 1 : (i >= w - r ? i - (w - r) : -1);
            uint32_t *p = s->pixels + (size_t)py * s->pitch + px;
            if (dx < 0 || dy < 0) { *p = c; continue; }
            /* distance from corner centre, scaled by 16 for sub-pixel coverage */
            int d2 = (dx * 16 + 8) * (dx * 16 + 8) + (dy * 16 + 8) * (dy * 16 + 8);
            int rr = r * 16;
            if (d2 <= (rr - 16) * (rr - 16)) *p = c;
            else if (d2 < rr * rr) {
                int cov = (rr * rr - d2) * 255 / (rr * rr - (rr - 16) * (rr - 16));
                *p = mix(*p, c, (unsigned)(cov > 255 ? 255 : cov));
            }
        }
    }
}

void draw_text(surface_t *s, int x, int y, const char *t, uint32_t c, int scale) {
    for (; *t; t++, x += 6 * scale) {
        unsigned ch = (unsigned char)*t;
        if (ch < 0x20 || ch > 0x7E) ch = '?';
        const uint8_t *g = font5x7[ch - 0x20];
        for (int row = 0; row < 7; row++)
            for (int col = 0; col < 5; col++)
                if (g[row] & (0x10 >> col))
                    fill_rect(s, x + col * scale, y + row * scale, scale, scale, c);
    }
}

int text_width(const char *t, int scale) { return (int)strlen(t) * 6 * scale - scale; }

void draw_gradient(surface_t *s, uint32_t top, uint32_t bottom) {
    for (uint32_t j = 0; j < s->height; j++) {
        unsigned a = s->height > 1 ? j * 255 / (s->height - 1) : 0;
        uint32_t c = mix(top, bottom, a);
        uint32_t *row = s->pixels + (size_t)j * s->pitch;
        for (uint32_t i = 0; i < s->width; i++) row[i] = c;
    }
}

/* The AuroraOS mark: four rounded panes, the right column raised like an aurora band. */
void draw_logo(surface_t *s, int cx, int cy, int size) {
    int gap = size / 12, half = (size - gap) / 2, r = size / 10;
    int x0 = cx - size / 2, y0 = cy - size / 2;
    fill_round_rect(s, x0, y0 + gap, half, half, r, rgb(0x3d, 0xd6, 0xb5));
    fill_round_rect(s, x0 + half + gap, y0, half, half, r, rgb(0x4f, 0x9d, 0xff));
    fill_round_rect(s, x0, y0 + half + gap * 2, half, half, r, rgb(0x26, 0xb3, 0xe6));
    fill_round_rect(s, x0 + half + gap, y0 + half + gap, half, half, r, rgb(0x8a, 0x6c, 0xff));
}

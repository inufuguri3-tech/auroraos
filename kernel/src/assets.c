/* AuroraOS kernel - asset archive (assets.bin): fonts, icons, glyphs, images */
#include "kernel.h"

typedef struct __attribute__((packed)) {
    char name[40];
    uint32_t type, offset, size, w, h, extra;
} entry_t;

typedef struct __attribute__((packed)) {
    uint32_t cp, off;
    uint8_t w, h;
    int8_t xoff, yoff;
    uint8_t adv, pad[3];
} glyph_t;

typedef struct {
    int px, asc, desc, lh, count;
    const glyph_t *g;
    const uint8_t *bits;
    int16_t ascii[128];
} font_t;

#define MAX_ASSETS 512
static asset_t assets[MAX_ASSETS];
static const char *names[MAX_ASSETS];
static int nassets;
static font_t fonts[F_COUNT];
static bool loaded;

static const char *font_names[F_COUNT] = {
    "font/body", "font/small", "font/large", "font/semibold", "font/subtitle",
    "font/title", "font/display", "font/date", "font/clock",
};
static const int font_fallback_px[F_COUNT] = { 14, 12, 16, 14, 20, 28, 40, 22, 112 };

bool assets_loaded(void) { return loaded; }

bool assets_init(const void *data, uint64_t size) {
    const uint8_t *p = data;
    if (!p || size < 12 || memcmp(p, "AURA", 4)) { kprintf("assets: missing or invalid\n"); return false; }
    uint32_t count = *(const uint32_t *)(p + 8);
    const entry_t *e = (const entry_t *)(p + 12);
    for (uint32_t i = 0; i < count && nassets < MAX_ASSETS; i++) {
        if ((uint64_t)e[i].offset + e[i].size > size) continue;
        assets[nassets] = (asset_t){ (int)e[i].w, (int)e[i].h, (int)e[i].type, p + e[i].offset, e[i].size };
        names[nassets] = e[i].name;
        nassets++;
    }
    for (int f = 0; f < F_COUNT; f++) {
        const asset_t *a = asset_find(font_names[f]);
        font_t *ft = &fonts[f];
        ft->count = 0;
        for (int c = 0; c < 128; c++) ft->ascii[c] = -1;
        if (!a || a->type != 1) continue;
        const uint8_t *b = a->data;
        ft->px = *(const uint16_t *)b;
        ft->asc = *(const uint16_t *)(b + 2);
        ft->desc = *(const uint16_t *)(b + 4);
        ft->lh = *(const uint16_t *)(b + 6);
        ft->count = (int)*(const uint32_t *)(b + 8);
        ft->g = (const glyph_t *)(b + 12);
        ft->bits = b + 12 + (size_t)ft->count * sizeof(glyph_t);
        for (int i = 0; i < ft->count; i++)
            if (ft->g[i].cp < 128) ft->ascii[ft->g[i].cp] = (int16_t)i;
    }
    loaded = fonts[F_BODY].count > 0;
    kprintf("assets: %d items, fonts %s\n", nassets, loaded ? "ok" : "missing");
    return loaded;
}

const asset_t *asset_find(const char *name) {
    for (int i = 0; i < nassets; i++) if (!strcmp(names[i], name)) return &assets[i];
    return 0;
}

/* ---------------- images ---------------- */

static surface_t *qoi_decode(const asset_t *a) { return qoi_decode_mem(a->data, a->size); }

surface_t *qoi_decode_mem(const uint8_t *d, uint32_t size) {
    if (!d || size < 22 || memcmp(d, "qoif", 4)) return 0;
    int w = (d[4] << 24) | (d[5] << 16) | (d[6] << 8) | d[7];
    int h = (d[8] << 24) | (d[9] << 16) | (d[10] << 8) | d[11];
    if (w <= 0 || h <= 0 || (int64_t)w * h > 16 * 1024 * 1024) return 0;
    surface_t *s = surface_new(w, h);
    if (!s) return 0;
    uint32_t index[64] = { 0 };
    uint8_t r = 0, g = 0, b = 0, al = 255;
    uint32_t pos = 14, end = size - 8;
    int run = 0;
    size_t n = (size_t)w * h;
    for (size_t i = 0; i < n; i++) {
        if (run > 0) run--;
        else if (pos < end) {
            uint8_t b1 = d[pos++];
            if (b1 == 0xFE) { r = d[pos]; g = d[pos + 1]; b = d[pos + 2]; pos += 3; }
            else if (b1 == 0xFF) { r = d[pos]; g = d[pos + 1]; b = d[pos + 2]; al = d[pos + 3]; pos += 4; }
            else if ((b1 & 0xC0) == 0x00) { uint32_t v = index[b1]; r = v >> 16; g = v >> 8; b = v; al = v >> 24; }
            else if ((b1 & 0xC0) == 0x40) { r += ((b1 >> 4) & 3) - 2; g += ((b1 >> 2) & 3) - 2; b += (b1 & 3) - 2; }
            else if ((b1 & 0xC0) == 0x80) {
                uint8_t b2 = d[pos++];
                int vg = (b1 & 0x3F) - 32;
                r += vg - 8 + ((b2 >> 4) & 0x0F); g += vg; b += vg - 8 + (b2 & 0x0F);
            } else run = b1 & 0x3F;
            index[(r * 3 + g * 5 + b * 7 + al * 11) % 64] = ((uint32_t)al << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
        }
        s->px[i] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
    }
    return s;
}

uint8_t *qoi_encode(const surface_t *s, uint32_t *out_size) {
    size_t cap = 14 + (size_t)s->w * s->h * 4 + 8;
    uint8_t *o = kmalloc(cap);
    if (!o) return 0;
    size_t p = 0;
    memcpy(o, "qoif", 4); p = 4;
    o[p++] = (uint8_t)(s->w >> 24); o[p++] = (uint8_t)(s->w >> 16); o[p++] = (uint8_t)(s->w >> 8); o[p++] = (uint8_t)s->w;
    o[p++] = (uint8_t)(s->h >> 24); o[p++] = (uint8_t)(s->h >> 16); o[p++] = (uint8_t)(s->h >> 8); o[p++] = (uint8_t)s->h;
    o[p++] = 3; o[p++] = 0;
    uint32_t index[64] = { 0 };
    uint32_t prev = 0xFF000000u;
    int run = 0;
    for (int y = 0; y < s->h; y++)
        for (int x = 0; x < s->w; x++) {
            uint32_t px = (s->px[(size_t)y * s->pitch + x] & 0xFFFFFF) | 0xFF000000u;
            bool last = y == s->h - 1 && x == s->w - 1;
            if (px == prev) {
                run++;
                if (run == 62 || last) { o[p++] = (uint8_t)(0xC0 | (run - 1)); run = 0; }
                continue;
            }
            if (run) { o[p++] = (uint8_t)(0xC0 | (run - 1)); run = 0; }
            uint8_t r = px >> 16, g = px >> 8, b = px, a = 255;
            int h = (r * 3 + g * 5 + b * 7 + a * 11) % 64;
            if (index[h] == px) o[p++] = (uint8_t)h;
            else {
                index[h] = px;
                int vr = (int8_t)(r - (uint8_t)(prev >> 16)), vg = (int8_t)(g - (uint8_t)(prev >> 8)), vb = (int8_t)(b - (uint8_t)prev);
                int vgr = vr - vg, vgb = vb - vg;
                if (vr > -3 && vr < 2 && vg > -3 && vg < 2 && vb > -3 && vb < 2)
                    o[p++] = (uint8_t)(0x40 | (vr + 2) << 4 | (vg + 2) << 2 | (vb + 2));
                else if (vgr > -9 && vgr < 8 && vg > -33 && vg < 32 && vgb > -9 && vgb < 8) {
                    o[p++] = (uint8_t)(0x80 | (vg + 32));
                    o[p++] = (uint8_t)((vgr + 8) << 4 | (vgb + 8));
                } else { o[p++] = 0xFE; o[p++] = r; o[p++] = g; o[p++] = b; }
            }
            prev = px;
        }
    for (int i = 0; i < 7; i++) o[p++] = 0;
    o[p++] = 1;
    *out_size = (uint32_t)p;
    return o;
}

surface_t *asset_decode_image(const char *name) {
    const asset_t *a = asset_find(name);
    if (!a) return 0;
    if (a->type == 4) return qoi_decode(a);
    if (a->type == 2) {
        surface_t *s = surface_new(a->w, a->h);
        if (!s) return 0;
        for (int i = 0; i < a->w * a->h; i++)
            s->px[i] = rgb(a->data[4 * i], a->data[4 * i + 1], a->data[4 * i + 2]);
        return s;
    }
    return 0;
}

static void draw_rgba(surface_t *s, const asset_t *a, int x, int y, unsigned alpha) {
    for (int j = 0; j < a->h; j++) {
        int py = y + j;
        if (py < s->cy0 || py >= s->cy1) continue;
        const uint8_t *src = a->data + (size_t)j * a->w * 4;
        uint32_t *row = s->px + (size_t)py * s->pitch;
        for (int i = 0; i < a->w; i++) {
            int px = x + i;
            unsigned al = src[4 * i + 3] * alpha / 255;
            if (!al || px < s->cx0 || px >= s->cx1) continue;
            row[px] = mix(row[px], rgb(src[4 * i], src[4 * i + 1], src[4 * i + 2]), al);
        }
    }
}

static void draw_mask(surface_t *s, const uint8_t *m, int w, int h, int x, int y, uint32_t c) {
    int j0 = MAX(0, s->cy0 - y), j1 = MIN(h, s->cy1 - y);
    int i0 = MAX(0, s->cx0 - x), i1 = MIN(w, s->cx1 - x);
    for (int j = j0; j < j1; j++) {
        const uint8_t *mr = m + (size_t)j * w;
        uint32_t *row = s->px + (size_t)(y + j) * s->pitch + x;
        for (int i = i0; i < i1; i++) {
            unsigned a = mr[i];
            if (a == 255) row[i] = c;
            else if (a) row[i] = mix(row[i], c, a);
        }
    }
}

void draw_icon_alpha(surface_t *s, const char *icon, int size, int x, int y, uint8_t alpha) {
    char name[48];
    snprintf(name, sizeof name, "icon/%s/%d", icon, size);
    const asset_t *a = asset_find(name);
    if (!a) { fill_round(s, x, y, size, size, size / 5, rgb(0x6b, 0x7a, 0x90), alpha); return; }
    draw_rgba(s, a, x, y, alpha);
}

void draw_icon(surface_t *s, const char *icon, int size, int x, int y) { draw_icon_alpha(s, icon, size, x, y, 255); }

void draw_glyph(surface_t *s, const char *glyph, int size, int x, int y, uint32_t color) {
    char name[48];
    snprintf(name, sizeof name, "glyph/%s/%d", glyph, size);
    const asset_t *a = asset_find(name);
    if (!a) return;
    draw_mask(s, a->data, a->w, a->h, x, y, color);
}

void draw_image(surface_t *s, const char *name, int x, int y) {
    const asset_t *a = asset_find(name);
    if (a && a->type == 2) draw_rgba(s, a, x, y, 255);
}

/* ---------------- text ---------------- */

static uint32_t utf8_next(const char **p) {
    const uint8_t *s = (const uint8_t *)*p;
    uint32_t c = *s++;
    if (c >= 0xF0 && s[0] && s[1] && s[2]) { c = ((c & 7) << 18) | ((s[0] & 63) << 12) | ((s[1] & 63) << 6) | (s[2] & 63); s += 3; }
    else if (c >= 0xE0 && s[0] && s[1]) { c = ((c & 15) << 12) | ((s[0] & 63) << 6) | (s[1] & 63); s += 2; }
    else if (c >= 0xC0 && s[0]) { c = ((c & 31) << 6) | (s[0] & 63); s += 1; }
    *p = (const char *)s;
    return c;
}

static const glyph_t *find_glyph(const font_t *f, uint32_t cp) {
    if (cp < 128) { int i = f->ascii[cp]; return i >= 0 ? &f->g[i] : (f->ascii['?'] >= 0 ? &f->g[f->ascii['?']] : 0); }
    for (int i = 0; i < f->count; i++) if (f->g[i].cp == cp) return &f->g[i];
    return f->ascii['?'] >= 0 ? &f->g[f->ascii['?']] : 0;
}

static int fallback_scale(int font) { return MAX(1, font_fallback_px[font] / 8); }

int font_height(int font) { return fonts[font].count ? fonts[font].lh : 8 * fallback_scale(font); }
int font_ascent(int font) { return fonts[font].count ? fonts[font].asc : 7 * fallback_scale(font); }

int text_width(int font, const char *t) {
    const font_t *f = &fonts[font];
    if (!f->count) return text_width_5x7(t, fallback_scale(font));
    int w = 0;
    while (*t) { const glyph_t *g = find_glyph(f, utf8_next(&t)); if (g) w += g->adv; }
    return w;
}

int text_draw(surface_t *s, int font, int x, int y, const char *t, uint32_t color) {
    const font_t *f = &fonts[font];
    if (!f->count) {
        int sc = fallback_scale(font);
        draw_text_5x7(s, x, y, t, color, sc);
        return text_width_5x7(t, sc);
    }
    int x0 = x, base = y + f->asc;
    while (*t) {
        const glyph_t *g = find_glyph(f, utf8_next(&t));
        if (!g) continue;
        if (g->w && g->h) draw_mask(s, f->bits + g->off, g->w, g->h, x + g->xoff, base + g->yoff, color);
        x += g->adv;
    }
    return x - x0;
}

int text_draw_fit(surface_t *s, int font, int x, int y, int maxw, const char *t, uint32_t color) {
    if (text_width(font, t) <= maxw) return text_draw(s, font, x, y, t, color);
    char buf[256];
    int n = (int)MIN(strlen(t), sizeof buf - 4);
    const char *dots = "\xe2\x80\xa6";   /* U+2026 */
    while (n > 0) {
        memcpy(buf, t, (size_t)n);
        memcpy(buf + n, dots, 4);
        if (text_width(font, buf) <= maxw) break;
        n--;
    }
    if (n <= 0) return 0;
    return text_draw(s, font, x, y, buf, color);
}

void text_draw_center(surface_t *s, int font, int cx, int y, const char *t, uint32_t color) {
    text_draw(s, font, cx - text_width(font, t) / 2, y, t, color);
}

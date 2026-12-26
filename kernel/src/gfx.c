/* AuroraOS kernel - 32-bit surfaces and drawing: clipping, alpha blending,
 * anti-aliased rounded shapes, soft shadows, acrylic panels, scaling. */
#include "kernel.h"

surface_t screen;

bool fb_init(void *addr, uint64_t w, uint64_t h, uint64_t pitch_bytes, uint16_t bpp) {
    if (bpp != 32) return false;
    screen.px = addr;
    screen.w = (int)w;
    screen.h = (int)h;
    screen.pitch = (int)(pitch_bytes / 4);
    clip_reset(&screen);
    return true;
}

uint32_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b; }

/* d*(255-a)/255 + c*a/255, two channels at a time */
uint32_t mix(uint32_t d, uint32_t c, unsigned a) {
    if (a >= 255) return c;
    if (a == 0) return d;
    unsigned ia = 255 - a;
    uint32_t rb = (c & 0xFF00FF) * a + (d & 0xFF00FF) * ia;
    uint32_t g = (c & 0x00FF00) * a + (d & 0x00FF00) * ia;
    rb = (rb + 0x800080 + ((rb >> 8) & 0xFF00FF)) >> 8;
    g = (g + 0x008000 + ((g >> 8) & 0x00FF00)) >> 8;
    return (rb & 0xFF00FF) | (g & 0x00FF00);
}

surface_t *surface_new(int w, int h) {
    surface_t *s = kmalloc(sizeof *s);
    if (!s) return 0;
    s->px = kmalloc((size_t)w * h * 4);
    if (!s->px) { kfree(s); return 0; }
    s->w = w; s->h = h; s->pitch = w;
    clip_reset(s);
    return s;
}

void surface_free(surface_t *s) {
    if (!s) return;
    kfree(s->px);
    kfree(s);
}

void surface_view(surface_t *v, surface_t *p, int x, int y, int w, int h) {
    v->px = p->px + (size_t)y * p->pitch + x;
    v->w = w; v->h = h; v->pitch = p->pitch;
    clip_reset(v);
}

void clip_reset(surface_t *s) { s->cx0 = 0; s->cy0 = 0; s->cx1 = s->w; s->cy1 = s->h; }

void clip_set(surface_t *s, int x, int y, int w, int h) {
    s->cx0 = MAX(0, x); s->cy0 = MAX(0, y);
    s->cx1 = MIN(s->w, x + w); s->cy1 = MIN(s->h, y + h);
    if (s->cx1 < s->cx0) s->cx1 = s->cx0;
    if (s->cy1 < s->cy0) s->cy1 = s->cy0;
}

static inline bool clipr(const surface_t *s, int *x, int *y, int *w, int *h) {
    int x0 = MAX(*x, s->cx0), y0 = MAX(*y, s->cy0);
    int x1 = MIN(*x + *w, s->cx1), y1 = MIN(*y + *h, s->cy1);
    if (x1 <= x0 || y1 <= y0) return false;
    *x = x0; *y = y0; *w = x1 - x0; *h = y1 - y0;
    return true;
}

void fill_rect(surface_t *s, int x, int y, int w, int h, uint32_t c) {
    if (!clipr(s, &x, &y, &w, &h)) return;
    for (int j = 0; j < h; j++) {
        uint32_t *row = s->px + (size_t)(y + j) * s->pitch + x;
        for (int i = 0; i < w; i++) row[i] = c;
    }
}

void blend_rect(surface_t *s, int x, int y, int w, int h, uint32_t c, uint8_t alpha) {
    if (alpha == 255) { fill_rect(s, x, y, w, h, c); return; }
    if (!alpha || !clipr(s, &x, &y, &w, &h)) return;
    for (int j = 0; j < h; j++) {
        uint32_t *row = s->px + (size_t)(y + j) * s->pitch + x;
        for (int i = 0; i < w; i++) row[i] = mix(row[i], c, alpha);
    }
}

/* ---- corner coverage tables (4x4 supersampled quarter circles) ---- */
#define MAX_R 64
static struct { int r; uint8_t *t; } cov_cache[16];

static const uint8_t *corner_cov(int r) {
    for (int i = 0; i < 16; i++) if (cov_cache[i].r == r && cov_cache[i].t) return cov_cache[i].t;
    int slot = 0;
    for (int i = 0; i < 16; i++) if (!cov_cache[i].t) { slot = i; break; }
    if (cov_cache[slot].t) kfree(cov_cache[slot].t);
    uint8_t *t = kmalloc((size_t)r * r);
    if (!t) return 0;
    int64_t c8 = 8LL * r, rr = c8 * c8;
    for (int row = 0; row < r; row++)
        for (int col = 0; col < r; col++) {
            int in = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) {
                    int64_t px = 8LL * col + 2 * sx + 1, py = 8LL * row + 2 * sy + 1;
                    if ((c8 - px) * (c8 - px) + (c8 - py) * (c8 - py) <= rr) in++;
                }
            t[row * r + col] = (uint8_t)(in * 255 / 16);
        }
    cov_cache[slot].r = r;
    cov_cache[slot].t = t;
    return t;
}

/* coverage (0..255) of pixel (i,j) inside a w x h rounded rect with radius r */
static inline unsigned rr_cov(int w, int h, int r, const uint8_t *t, int i, int j) {
    if (i < 0 || j < 0 || i >= w || j >= h) return 0;
    if (r <= 0) return 255;
    int ry = j < r ? j : (j >= h - r ? h - 1 - j : -1);
    if (ry < 0) return 255;
    int rx = i < r ? i : (i >= w - r ? w - 1 - i : -1);
    if (rx < 0) return 255;
    return t[ry * r + rx];
}

static int fix_r(int w, int h, int r) {
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r > MAX_R) r = MAX_R;
    return r < 0 ? 0 : r;
}

void fill_round(surface_t *s, int x, int y, int w, int h, int r, uint32_t c, uint8_t alpha) {
    if (w <= 0 || h <= 0 || !alpha) return;
    r = fix_r(w, h, r);
    const uint8_t *t = r ? corner_cov(r) : 0;
    if (r && !t) r = 0;
    int j0 = MAX(0, s->cy0 - y), j1 = MIN(h, s->cy1 - y);
    int i0 = MAX(0, s->cx0 - x), i1 = MIN(w, s->cx1 - x);
    for (int j = j0; j < j1; j++) {
        uint32_t *row = s->px + (size_t)(y + j) * s->pitch + x;
        bool corner_row = r && (j < r || j >= h - r);
        for (int i = i0; i < i1; i++) {
            unsigned a = alpha;
            if (corner_row && (i < r || i >= w - r)) a = rr_cov(w, h, r, t, i, j) * alpha / 255;
            if (a) row[i] = mix(row[i], c, a);
        }
    }
}

void stroke_round(surface_t *s, int x, int y, int w, int h, int r, uint32_t c, uint8_t alpha) {
    if (w <= 2 || h <= 2) return;
    r = fix_r(w, h, r);
    int ri = r > 0 ? r - 1 : 0;
    const uint8_t *to = r ? corner_cov(r) : 0, *ti = ri ? corner_cov(ri) : 0;
    for (int j = 0; j < h; j++) {
        int py = y + j;
        if (py < s->cy0 || py >= s->cy1) continue;
        bool band = j <= r || j >= h - r - 1;
        for (int i = 0; i < w; i++) {
            if (!band && i > r && i < w - r - 1) { i = w - r - 2; continue; }
            int px = x + i;
            if (px < s->cx0 || px >= s->cx1) continue;
            int co = (int)rr_cov(w, h, r, to, i, j);
            int ci = (int)rr_cov(w - 2, h - 2, ri, ti, i - 1, j - 1);
            int a = (co - ci) * alpha / 255;
            if (a > 0) { uint32_t *p = s->px + (size_t)py * s->pitch + px; *p = mix(*p, c, (unsigned)a); }
        }
    }
}

static uint32_t isqrt64(uint64_t v) {
    uint64_t r = 0, bit = 1ULL << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return (uint32_t)r;
}

/* anti-aliased disc (r_in < 0) or ring between r_in and r_out, any size */
static void circle_span(surface_t *s, int cx, int cy, int r_out, int r_in, uint32_t c, uint8_t alpha) {
    int64_t ro = (int64_t)r_out * 16, ri = (int64_t)r_in * 16;
    int64_t full_o = (r_out - 1) * (int64_t)(r_out - 1) * 256, full_i = (r_in + 1) * (int64_t)(r_in + 1) * 256;
    int y0 = MAX(cy - r_out - 1, s->cy0), y1 = MIN(cy + r_out + 1, s->cy1);
    int x0 = MAX(cx - r_out - 1, s->cx0), x1 = MIN(cx + r_out + 1, s->cx1);
    for (int y = y0; y < y1; y++) {
        int64_t dy = (int64_t)(y - cy) * 16 + 8;
        uint32_t *row = s->px + (size_t)y * s->pitch;
        for (int x = x0; x < x1; x++) {
            int64_t dx = (int64_t)(x - cx) * 16 + 8, d2 = dx * dx + dy * dy;
            int a;
            if (d2 <= full_o && (r_in < 0 || d2 >= full_i)) a = 255;
            else {
                int64_t d = isqrt64((uint64_t)d2);
                int64_t ao = CLAMP((ro - d + 8) * 255 / 16, 0, 255);
                int64_t ai = r_in < 0 ? 0 : CLAMP((ri - d + 8) * 255 / 16, 0, 255);
                a = (int)(ao - ai);
                if (a <= 0) continue;
            }
            row[x] = mix(row[x], c, (unsigned)(a * alpha / 255));
        }
    }
}

void fill_circle(surface_t *s, int cx, int cy, int r, uint32_t c, uint8_t alpha) {
    if (r <= MAX_R) fill_round(s, cx - r, cy - r, 2 * r, 2 * r, r, c, alpha);
    else circle_span(s, cx, cy, r, -1, c, alpha);
}

void stroke_circle(surface_t *s, int cx, int cy, int r, int width, uint32_t c, uint8_t alpha) {
    circle_span(s, cx, cy, r, r - width, c, alpha);
}

/* ---- soft shadows: alpha falls off with the distance to the rounded rect ---- */
static uint8_t sqrt_tab[8192];
static bool sqrt_ready;

static void sqrt_init(void) {
    for (int v = 0, k = 0; v < 8192; v++) {
        while ((k + 1) * (k + 1) <= v * 16) k++;   /* sqrt(v) * 4, fixed point */
        sqrt_tab[v] = (uint8_t)MIN(k, 255);
    }
    sqrt_ready = true;
}

void shadow_round(surface_t *s, int x, int y, int w, int h, int r, int spread, uint8_t strength) {
    if (!sqrt_ready) sqrt_init();
    r = fix_r(w, h, r);
    int ex0 = x - spread, ey0 = y - spread, ex1 = x + w + spread, ey1 = y + h + spread;
    for (int py = MAX(ey0, s->cy0); py < MIN(ey1, s->cy1); py++) {
        uint32_t *row = s->px + (size_t)py * s->pitch;
        bool inner_row = py >= y + r && py < y + h - r;
        for (int px = MAX(ex0, s->cx0); px < MIN(ex1, s->cx1); px++) {
            if (inner_row && px >= x && px < x + w) { px = x + w - 1; continue; }   /* hidden behind the window */
            int dx = MAX(MAX(x + r - px, 0), px - (x + w - 1 - r));
            int dy = MAX(MAX(y + r - py, 0), py - (y + h - 1 - r));
            int d2 = dx * dx + dy * dy;
            int d4 = d2 < 8192 ? sqrt_tab[d2] : 255;    /* distance * 4 from the corner centre */
            int dist4 = d4 - r * 4;                      /* distance * 4 outside the shape */
            if (dist4 < 0) dist4 = 0;                     /* inside the offset shape: full strength */
            if (dist4 >= spread * 4) continue;
            int f = spread * 4 - dist4;
            unsigned a = (unsigned)(strength * f / (spread * 4)) * (unsigned)f / (unsigned)(spread * 4);
            if (a) row[px] = mix(row[px], 0, a);
        }
    }
}

void acrylic_round(surface_t *s, const surface_t *blur, int x, int y, int w, int h, int r, uint32_t tint, uint8_t alpha) {
    if (!blur || alpha == 255) { fill_round(s, x, y, w, h, r, tint, 255); return; }
    r = fix_r(w, h, r);
    const uint8_t *t = r ? corner_cov(r) : 0;
    if (r && !t) r = 0;
    int j0 = MAX(0, s->cy0 - y), j1 = MIN(h, s->cy1 - y);
    int i0 = MAX(0, s->cx0 - x), i1 = MIN(w, s->cx1 - x);
    for (int j = j0; j < j1; j++) {
        int py = y + j;
        if (py >= blur->h) break;
        uint32_t *row = s->px + (size_t)py * s->pitch + x;
        const uint32_t *brow = blur->px + (size_t)py * blur->pitch + x;
        bool corner_row = r && (j < r || j >= h - r);
        for (int i = i0; i < i1; i++) {
            if (x + i >= blur->w) break;
            uint32_t c = mix(brow[i], tint, alpha);
            unsigned a = 255;
            if (corner_row && (i < r || i >= w - r)) a = rr_cov(w, h, r, t, i, j);
            if (a) row[i] = mix(row[i], c, a);
        }
    }
}

void blit(surface_t *d, const surface_t *src, int sx, int sy, int w, int h, int dx, int dy) {
    int ox = dx, oy = dy;
    if (!clipr(d, &dx, &dy, &w, &h)) return;
    sx += dx - ox; sy += dy - oy;
    if (sx < 0 || sy < 0) return;
    w = MIN(w, src->w - sx); h = MIN(h, src->h - sy);
    for (int j = 0; j < h; j++)
        memcpy(d->px + (size_t)(dy + j) * d->pitch + dx, src->px + (size_t)(sy + j) * src->pitch + sx, (size_t)w * 4);
}

void blit_round(surface_t *d, const surface_t *src, int sx, int sy, int w, int h, int dx, int dy, int r) {
    r = fix_r(w, h, r);
    const uint8_t *t = r ? corner_cov(r) : 0;
    if (r && !t) r = 0;
    int j0 = MAX(0, d->cy0 - dy), j1 = MIN(h, d->cy1 - dy);
    int i0 = MAX(0, d->cx0 - dx), i1 = MIN(w, d->cx1 - dx);
    for (int j = j0; j < j1; j++) {
        uint32_t *drow = d->px + (size_t)(dy + j) * d->pitch + dx;
        const uint32_t *srow = src->px + (size_t)(sy + j) * src->pitch + sx;
        if (!r || (j >= r && j < h - r)) { memcpy(drow + i0, srow + i0, (size_t)(i1 - i0) * 4); continue; }
        for (int i = i0; i < i1; i++) {
            unsigned a = (i < r || i >= w - r) ? rr_cov(w, h, r, t, i, j) : 255;
            if (a) drow[i] = mix(drow[i], srow[i], a);
        }
    }
}

/* bilinear scaling of src into the rectangle (dx,dy,dw,dh) of d, 16.16 fixed point */
void blit_scaled(surface_t *d, const surface_t *src, int dx, int dy, int dw, int dh) {
    if (dw <= 0 || dh <= 0) return;
    uint32_t stepx = (uint32_t)(((uint64_t)(src->w - 1) << 16) / (uint32_t)MAX(1, dw - 1));
    uint32_t stepy = (uint32_t)(((uint64_t)(src->h - 1) << 16) / (uint32_t)MAX(1, dh - 1));
    int j0 = MAX(0, d->cy0 - dy), j1 = MIN(dh, d->cy1 - dy);
    int i0 = MAX(0, d->cx0 - dx), i1 = MIN(dw, d->cx1 - dx);
    for (int j = j0; j < j1; j++) {
        uint32_t fy = (uint32_t)j * stepy;
        int y0 = (int)(fy >> 16), y1 = MIN(y0 + 1, src->h - 1);
        unsigned wy = (fy >> 8) & 255;
        const uint32_t *r0 = src->px + (size_t)y0 * src->pitch, *r1 = src->px + (size_t)y1 * src->pitch;
        uint32_t *drow = d->px + (size_t)(dy + j) * d->pitch + dx;
        for (int i = i0; i < i1; i++) {
            uint32_t fx = (uint32_t)i * stepx;
            int x0 = (int)(fx >> 16), x1 = MIN(x0 + 1, src->w - 1);
            unsigned wx = (fx >> 8) & 255;
            uint32_t top = mix(r0[x0], r0[x1], wx), bot = mix(r1[x0], r1[x1], wx);
            drow[i] = mix(top, bot, wy);
        }
    }
}

void draw_gradient(surface_t *s, uint32_t top, uint32_t bottom) {
    for (int j = 0; j < s->h; j++) {
        unsigned a = s->h > 1 ? (unsigned)(j * 255 / (s->h - 1)) : 0;
        uint32_t c = mix(top, bottom, a);
        uint32_t *row = s->px + (size_t)j * s->pitch;
        for (int i = 0; i < s->w; i++) row[i] = c;
    }
}

/* The AuroraOS mark: four rounded panes, the right column raised like an aurora band. */
void draw_logo(surface_t *s, int cx, int cy, int size) {
    int gap = size / 12, half = (size - gap) / 2, r = size / 10;
    int x0 = cx - size / 2, y0 = cy - size / 2;
    fill_round(s, x0, y0 + gap, half, half, r, rgb(0x3d, 0xd6, 0xb5), 255);
    fill_round(s, x0 + half + gap, y0, half, half, r, rgb(0x4f, 0x9d, 0xff), 255);
    fill_round(s, x0, y0 + half + gap * 2, half, half, r, rgb(0x26, 0xb3, 0xe6), 255);
    fill_round(s, x0 + half + gap, y0 + half + gap, half, half, r, rgb(0x8a, 0x6c, 0xff), 255);
}

void draw_text_5x7(surface_t *s, int x, int y, const char *t, uint32_t c, int scale) {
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

int text_width_5x7(const char *t, int scale) { return (int)strlen(t) * 6 * scale - scale; }

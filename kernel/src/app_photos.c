/* AuroraOS - Photos (image viewer) and Paint */
#include "desktop.h"

/* ================================================================== Photos */

typedef struct {
    vnode_t *file;
    surface_t *img;
    bool actual;              /* 100% instead of fit */
    int panx, pany, dragx, dragy;
    bool dragging;
    char message[64];
} photos_t;

enum { P_PREV = 1, P_NEXT, P_ZOOM, P_WALL, P_IMG };

static bool is_image(vnode_t *n) { return n && !n->dir && !strcmp(vfs_ext(n->name), "qoi"); }

static void photos_load(window_t *w, vnode_t *f) {
    photos_t *p = w->state;
    surface_free(p->img);
    p->img = 0;
    p->file = f;
    p->actual = false;
    p->panx = p->pany = 0;
    p->message[0] = 0;
    if (f) p->img = qoi_decode_mem(f->data, f->size);
    snprintf(w->title, sizeof w->title, "%s - Photos", f ? f->name : "Photos");
    if (f) kprintf("PHOTOS: opened %s %s\n", f->name, p->img ? "ok" : "(could not decode)");
    wm_invalidate(w);
}

static vnode_t *sibling(vnode_t *f, int dir) {
    if (!f || !f->parent) return 0;
    vnode_t *list[128];
    int n = 0, cur = -1;
    for (vnode_t *c = f->parent->child; c && n < 128; c = c->next) if (is_image(c)) { if (c == f) cur = n; list[n++] = c; }
    if (cur < 0 || n < 2) return 0;
    return list[(cur + dir + n) % n];
}

static void photos_paint(window_t *w, surface_t *c) {
    photos_t *p = w->state;
    uint32_t bg = T.dark ? rgb(0x18, 0x1a, 0x1f) : rgb(0xe9, 0xec, 0xf1);
    fill_rect(c, 0, 0, c->w, c->h, bg);
    int bar = 52, vh = c->h - bar;
    hits_add(&w->hits, P_IMG, 0, 0, c->w, vh);
    if (!p->img) {
        text_draw_center(c, F_BODY, c->w / 2, vh / 2 - 8, p->file ? "This picture can't be shown." : "Open a picture from Files to view it here.", T.text2);
    } else {
        int iw = p->img->w, ih = p->img->h, dw, dh;
        if (p->actual) { dw = iw; dh = ih; }
        else {
            dw = c->w - 32; dh = (int)((int64_t)ih * dw / iw);
            if (dh > vh - 32) { dh = vh - 32; dw = (int)((int64_t)iw * dh / ih); }
            if (dw > iw && dh > ih) { dw = iw; dh = ih; }
        }
        int x = (c->w - dw) / 2 + p->panx, y = (vh - dh) / 2 + p->pany;
        clip_set(c, 0, 0, c->w, vh);
        if (p->actual) blit(c, p->img, 0, 0, iw, ih, x, y);
        else blit_scaled(c, p->img, x, y, dw, dh);
        clip_set(c, 0, 0, c->w, c->h);
    }
    /* bottom bar */
    fill_rect(c, 0, vh, c->w, bar, T.win_bg);
    fill_rect(c, 0, vh, c->w, 1, T.divider);
    char info[128] = "";
    if (p->img) {
        int idx = 0, n = 0;
        for (vnode_t *s = p->file->parent ? p->file->parent->child : 0; s; s = s->next) if (is_image(s)) { n++; if (s == p->file) idx = n; }
        char sz[32];
        fmt_size(sz, sizeof sz, p->file->size);
        snprintf(info, sizeof info, "%d x %d   |   %s   |   %d of %d", p->img->w, p->img->h, sz, idx, n);
    }
    text_draw_fit(c, F_SMALL, 16, vh + 18, c->w / 2 - 120, p->message[0] ? p->message : info, T.text2);
    int cx = c->w / 2;
    ui_icon_button(c, cx - 64, vh + 10, 36, 32, "arrow_left", w->hover_hit == P_PREV, w->press_hit == P_PREV, true);
    hits_add(&w->hits, P_PREV, cx - 64, vh + 10, 36, 32);
    const char *zl = p->actual ? "Fit" : "100%";
    int zw = 56;
    ui_hover_bg(c, cx - 24, vh + 10, zw, 32, 4, w->hover_hit == P_ZOOM, w->press_hit == P_ZOOM);
    text_draw_center(c, F_BODY, cx + 4, vh + 18, zl, T.text);
    hits_add(&w->hits, P_ZOOM, cx - 24, vh + 10, zw, 32);
    ui_icon_button(c, cx + 36, vh + 10, 36, 32, "arrow_right", w->hover_hit == P_NEXT, w->press_hit == P_NEXT, true);
    hits_add(&w->hits, P_NEXT, cx + 36, vh + 10, 36, 32);
    if (p->img) {
        const char *wl = "Set as wallpaper";
        int bw = text_width(F_BODY, wl) + 28;
        ui_button(c, c->w - bw - 12, vh + 10, bw, 32, wl, false, w->hover_hit == P_WALL);
        hits_add(&w->hits, P_WALL, c->w - bw - 12, vh + 10, bw, 32);
    }
}

static void photos_click(window_t *w, int hit, int lx, int ly) {
    photos_t *p = w->state;
    (void)lx; (void)ly;
    if (hit == P_PREV) { vnode_t *s = sibling(p->file, -1); if (s) photos_load(w, s); }
    else if (hit == P_NEXT) { vnode_t *s = sibling(p->file, 1); if (s) photos_load(w, s); }
    else if (hit == P_ZOOM) { p->actual = !p->actual; p->panx = p->pany = 0; }
    else if (hit == P_WALL && p->file) {
        char path[200];
        vfs_path(p->file, path, sizeof path);
        set_wallpaper_path(path);
        snprintf(p->message, sizeof p->message, "Wallpaper changed.");
        kprintf("PHOTOS: wallpaper %s\n", path);
    }
    wm_invalidate(w);
}

static void photos_mouse(window_t *w, const event_t *ev, int lx, int ly) {
    photos_t *p = w->state;
    if (ev->type == EV_MOUSE_DOWN && ev->button == BTN_LEFT && p->actual && ly < w->h - TITLE_H - 52) {
        p->dragging = true; p->dragx = lx - p->panx; p->dragy = ly - p->pany;
    } else if (ev->type == EV_MOUSE_MOVE && p->dragging) {
        p->panx = lx - p->dragx; p->pany = ly - p->dragy; wm_invalidate(w);
    } else if (ev->type == EV_MOUSE_UP) p->dragging = false;
    else if (ev->type == EV_MOUSE_WHEEL) { vnode_t *s = sibling(p->file, ev->dy > 0 ? 1 : -1); if (s) photos_load(w, s); }
}

static void photos_key(window_t *w, const event_t *ev) {
    photos_t *p = w->state;
    vnode_t *s = 0;
    if (ev->key == KEY_LEFT) s = sibling(p->file, -1);
    else if (ev->key == KEY_RIGHT || ev->key == ' ') s = sibling(p->file, 1);
    else if (ev->ch == '0' || ev->ch == '1') { p->actual = ev->ch == '1'; p->panx = p->pany = 0; wm_invalidate(w); }
    if (s) photos_load(w, s);
}

static void photos_closed(window_t *w) { surface_free(((photos_t *)w->state)->img); }

void photos_open(vnode_t *f) {
    window_t *w = wm_find_app("photos");
    if (!w) {
        w = wm_open("photos", "Photos", "photos", 900, 620);
        if (!w) return;
        w->state = kzalloc(sizeof(photos_t));
        w->minw = 420; w->minh = 300;
        w->paint = photos_paint; w->click = photos_click; w->mouse = photos_mouse; w->key = photos_key; w->closed = photos_closed;
    } else wm_focus(w);
    if (!f) {
        vnode_t *pics = vfs_lookup("/Home/Pictures", 0);
        for (vnode_t *c = pics ? pics->child : 0; c; c = c->next) if (is_image(c)) { f = c; break; }
    }
    photos_load(w, f);
}

/* ================================================================== Paint */

#define CANVAS_W 960
#define CANVAS_H 600

typedef struct {
    surface_t *canvas;
    int tool;              /* 0 brush, 1 eraser, 2 fill */
    int size;              /* brush radius */
    uint32_t color;
    bool drawing;
    int lastx, lasty;
    int ox, oy;            /* canvas position in the client area */
    bool modified;
    vnode_t *file;
    char message[64];
} paint_t;

static const uint32_t palette[12] = {
    0x1B1B1F, 0xFFFFFF, 0x9CA3AF, 0xEF4444, 0xF97316, 0xFACC15,
    0x22C55E, 0x14B8A6, 0x3B82F6, 0x8B5CF6, 0xEC4899, 0x92400E,
};

enum { PT_BRUSH = 1, PT_ERASER, PT_FILL, PT_SIZE = 10, PT_COLOR = 20, PT_NEW = 40, PT_SAVE, PT_CANVAS };

static void dot(paint_t *p, int cx, int cy) {
    uint32_t c = p->tool == 1 ? 0xFFFFFF : p->color;
    int r = p->size;
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++)
            if (x * x + y * y <= r * r + r) {
                int px = cx + x, py = cy + y;
                if (px >= 0 && py >= 0 && px < CANVAS_W && py < CANVAS_H) p->canvas->px[py * CANVAS_W + px] = c;
            }
}

static void stroke(paint_t *p, int x0, int y0, int x1, int y1) {
    int dx = x1 - x0, dy = y1 - y0;
    int steps = MAX(MAX(dx, -dx), MAX(dy, -dy));
    if (!steps) { dot(p, x0, y0); return; }
    for (int i = 0; i <= steps; i++) dot(p, x0 + dx * i / steps, y0 + dy * i / steps);
}

static void flood(paint_t *p, int sx, int sy) {
    uint32_t *px = p->canvas->px;
    uint32_t target = px[sy * CANVAS_W + sx], repl = p->color;
    if (target == repl) return;
    int cap = CANVAS_W * CANVAS_H;
    int *stack = kmalloc((size_t)cap * sizeof(int));
    if (!stack) return;
    int top = 0;
    stack[top++] = sy * CANVAS_W + sx;
    while (top) {
        int i = stack[--top];
        if (px[i] != target) continue;
        int x = i % CANVAS_W, y = i / CANVAS_W;
        int l = x, r = x;
        while (l > 0 && px[y * CANVAS_W + l - 1] == target) l--;
        while (r < CANVAS_W - 1 && px[y * CANVAS_W + r + 1] == target) r++;
        for (int k = l; k <= r; k++) {
            px[y * CANVAS_W + k] = repl;
            if (y > 0 && px[(y - 1) * CANVAS_W + k] == target && top < cap) stack[top++] = (y - 1) * CANVAS_W + k;
            if (y < CANVAS_H - 1 && px[(y + 1) * CANVAS_W + k] == target && top < cap) stack[top++] = (y + 1) * CANVAS_W + k;
        }
    }
    kfree(stack);
}

static void paint_paint(window_t *w, surface_t *c) {
    paint_t *p = w->state;
    fill_rect(c, 0, 0, c->w, c->h, T.dark ? rgb(0x2a, 0x2d, 0x34) : rgb(0xdd, 0xe1, 0xe8));
    /* toolbar */
    int bar = 56;
    fill_rect(c, 0, 0, c->w, bar, T.win_bg);
    fill_rect(c, 0, bar, c->w, 1, T.divider);
    static const char *tg[3] = { "brush", "eraser", "refresh" };
    static const char *tl[3] = { "Brush", "Eraser", "Fill" };
    int x = 10;
    for (int i = 0; i < 3; i++) {
        int bw = text_width(F_SMALL, tl[i]) + 36;
        bool sel = p->tool == i;
        if (sel) fill_round(c, x, 10, bw, 36, 5, T.accent, 50);
        ui_hover_bg(c, x, 10, bw, 36, 5, w->hover_hit == PT_BRUSH + i && !sel, w->press_hit == PT_BRUSH + i);
        draw_glyph(c, i == 2 ? "brush" : tg[i], 16, x + 8, 20, T.text);
        text_draw(c, F_SMALL, x + 28, 20, tl[i], T.text);
        hits_add(&w->hits, PT_BRUSH + i, x, 10, bw, 36);
        x += bw + 4;
    }
    x += 10;
    static const int sizes[3] = { 2, 5, 10 };
    for (int i = 0; i < 3; i++) {
        bool sel = p->size == sizes[i];
        if (sel) fill_round(c, x, 10, 36, 36, 5, T.accent, 50);
        ui_hover_bg(c, x, 10, 36, 36, 5, w->hover_hit == PT_SIZE + i && !sel, false);
        fill_circle(c, x + 18, 28, 2 + i * 3, T.text, 255);
        hits_add(&w->hits, PT_SIZE + i, x, 10, 36, 36);
        x += 40;
    }
    x += 10;
    for (int i = 0; i < 12; i++) {
        int px = x + (i % 6) * 22, py = 8 + (i / 6) * 21;
        fill_round(c, px, py, 18, 18, 9, palette[i], 255);
        stroke_round(c, px, py, 18, 18, 9, T.card_border, 255);
        if (p->color == palette[i]) stroke_round(c, px - 2, py - 2, 22, 22, 11, T.accent, 255);
        hits_add(&w->hits, PT_COLOR + i, px, py, 18, 18);
    }
    x += 6 * 22 + 16;
    static const char *al[2] = { "New", "Save" };
    for (int i = 0; i < 2; i++) {
        int bw = text_width(F_BODY, al[i]) + 28;
        ui_button(c, x, 12, bw, 32, al[i], i == 1, w->hover_hit == PT_NEW + i);
        hits_add(&w->hits, PT_NEW + i, x, 12, bw, 32);
        x += bw + 6;
    }
    if (p->message[0]) text_draw_fit(c, F_SMALL, x + 8, 20, c->w - x - 16, p->message, T.text2);
    /* canvas, centred, scrolled by clipping only */
    p->ox = MAX(12, (c->w - CANVAS_W) / 2);
    p->oy = bar + MAX(12, (c->h - bar - CANVAS_H) / 2);
    clip_set(c, 0, bar + 1, c->w, c->h - bar - 1);
    shadow_round(c, p->ox, p->oy + 2, CANVAS_W, CANVAS_H, 0, 10, 40);
    blit(c, p->canvas, 0, 0, CANVAS_W, CANVAS_H, p->ox, p->oy);
    hits_add(&w->hits, PT_CANVAS, p->ox, p->oy, CANVAS_W, CANVAS_H);
    clip_set(c, 0, 0, c->w, c->h);
}

static void paint_save(window_t *w) {
    paint_t *p = w->state;
    uint32_t size;
    uint8_t *data = qoi_encode(p->canvas, &size);
    if (!data) { snprintf(p->message, sizeof p->message, "Out of memory."); return; }
    if (!p->file) {
        vnode_t *dir = vfs_lookup("/Home/Pictures", 0);
        char name[64];
        for (int k = 1; k < 1000; k++) { snprintf(name, sizeof name, "Drawing %d.qoi", k); if (!vfs_child(dir, name)) break; }
        p->file = vfs_create(dir, name, false);
    }
    if (p->file && vfs_write(p->file, data, size)) {
        snprintf(p->message, sizeof p->message, "Saved to Pictures as \"%s\".", p->file->name);
        snprintf(w->title, sizeof w->title, "%s - Paint", p->file->name);
        p->modified = false;
        kprintf("PAINT: saved %s (%u bytes)\n", p->file->name, size);
    } else snprintf(p->message, sizeof p->message, "Could not save.");
    kfree(data);
}

static void paint_click(window_t *w, int hit, int lx, int ly) {
    paint_t *p = w->state;
    (void)lx; (void)ly;
    static const int sizes[3] = { 2, 5, 10 };
    if (hit >= PT_BRUSH && hit <= PT_FILL) p->tool = hit - PT_BRUSH;
    else if (hit >= PT_SIZE && hit < PT_SIZE + 3) p->size = sizes[hit - PT_SIZE];
    else if (hit >= PT_COLOR && hit < PT_COLOR + 12) { p->color = palette[hit - PT_COLOR]; if (p->tool == 1) p->tool = 0; }
    else if (hit == PT_NEW) { fill_rect(p->canvas, 0, 0, CANVAS_W, CANVAS_H, 0xFFFFFF); p->file = 0; strlcpy(w->title, "Paint", sizeof w->title); p->message[0] = 0; }
    else if (hit == PT_SAVE) paint_save(w);
    wm_invalidate(w);
}

static void paint_mouse(window_t *w, const event_t *ev, int lx, int ly) {
    paint_t *p = w->state;
    int cx = lx - p->ox, cy = ly - p->oy;
    bool inside = cx >= 0 && cy >= 0 && cx < CANVAS_W && cy < CANVAS_H;
    if (ev->type == EV_MOUSE_DOWN && ev->button == BTN_LEFT && inside) {
        if (p->tool == 2) { flood(p, cx, cy); p->modified = true; wm_invalidate(w); return; }
        p->drawing = true;
        p->lastx = cx; p->lasty = cy;
        dot(p, cx, cy);
        p->modified = true;
        p->message[0] = 0;
        wm_invalidate(w);
    } else if (ev->type == EV_MOUSE_MOVE && p->drawing) {
        stroke(p, p->lastx, p->lasty, cx, cy);
        p->lastx = cx; p->lasty = cy;
        wm_invalidate(w);
    } else if (ev->type == EV_MOUSE_UP) p->drawing = false;
}

static void paint_key(window_t *w, const event_t *ev) {
    if ((ev->mods & MOD_CTRL) && ev->key == 's') { paint_save(w); wm_invalidate(w); }
}

static void paint_closed(window_t *w) { surface_free(((paint_t *)w->state)->canvas); }

void paint_open(void) {
    window_t *w = wm_open("paint", "Paint", "paint", 1000, 700);
    if (!w) return;
    paint_t *p = kzalloc(sizeof *p);
    p->canvas = surface_new(CANVAS_W, CANVAS_H);
    if (!p->canvas) { kfree(p); wm_close(w); return; }
    fill_rect(p->canvas, 0, 0, CANVAS_W, CANVAS_H, 0xFFFFFF);
    p->size = 5;
    p->color = palette[8];
    w->state = p;
    w->minw = 600; w->minh = 400;
    w->paint = paint_paint; w->click = paint_click; w->mouse = paint_mouse; w->key = paint_key; w->closed = paint_closed;
}

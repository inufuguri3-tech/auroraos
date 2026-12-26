/* AuroraOS desktop - window manager, compositor and the desktop main loop */
#include "desktop.h"

int scr_w, scr_h, mouse_x, mouse_y;
surface_t *backbuf, *wall, *wallblur;

#define MAX_WIN 16
static window_t *zorder[MAX_WIN];     /* bottom .. top */
static int nwin;
static window_t *mru[MAX_WIN];        /* most recently focused first */
static int nmru;
static int next_id = 1;

static bool full_dirty = true;
static int cur_drawn_x = -100, cur_drawn_y = -100;

/* drag state */
enum { DRAG_NONE, DRAG_MOVE, DRAG_RESIZE, DRAG_CLIENT, DRAG_BUTTON };
static int drag_mode;
static window_t *drag_win;
static int drag_dx, drag_dy, drag_edges, drag_btn;
static int start_x, start_y, start_w, start_h, start_mx, start_my;
static int snap_preview;              /* 0 none, else zone id */
static uint64_t last_title_click;
static window_t *last_title_win;

/* hidden-by-show-desktop bookkeeping */
static window_t *desk_hidden[MAX_WIN];
static int ndesk_hidden;

bool shell_fullscreen(surface_t *dst);   /* shell.c */
bool shell_fullscreen_active(void);

void desktop_dirty(void) { full_dirty = true; }
int work_h(void) { return scr_h - TASKBAR_H; }

int wm_count(void) { return nwin; }
window_t *wm_at(int i) { return (i >= 0 && i < nwin) ? zorder[i] : 0; }
window_t *wm_mru(int i) { return (i >= 0 && i < nmru) ? mru[i] : 0; }

window_t *wm_active(void) {
    for (int i = 0; i < nmru; i++) if (!mru[i]->minimized) return mru[i];
    return 0;
}

window_t *wm_find_app(const char *app_id) {
    for (int i = 0; i < nwin; i++) if (!strcmp(zorder[i]->app_id, app_id)) return zorder[i];
    return 0;
}

void wm_invalidate(window_t *w) { if (w) { w->dirty = true; full_dirty = true; } }

static void mru_touch(window_t *w) {
    int i = 0;
    while (i < nmru && mru[i] != w) i++;
    if (i == nmru) { if (nmru < MAX_WIN) nmru++; i = nmru - 1; }
    for (; i > 0; i--) mru[i] = mru[i - 1];
    mru[0] = w;
}

static void mru_remove(window_t *w) {
    int j = 0;
    for (int i = 0; i < nmru; i++) if (mru[i] != w) mru[j++] = mru[i];
    nmru = j;
}

void wm_focus(window_t *w) {
    if (!w) return;
    window_t *prev = wm_active();
    w->minimized = false;
    int i = 0;
    while (i < nwin && zorder[i] != w) i++;
    if (i < nwin) {
        for (; i < nwin - 1; i++) zorder[i] = zorder[i + 1];
        zorder[nwin - 1] = w;
    }
    mru_touch(w);
    if (prev && prev != w) wm_invalidate(prev);
    wm_invalidate(w);
}

window_t *wm_open(const char *app_id, const char *title, const char *icon, int w, int h) {
    if (nwin >= MAX_WIN) return 0;
    window_t *win = kzalloc(sizeof *win);
    if (!win) return 0;
    win->surf = surface_new(scr_w, scr_h);
    if (!win->surf) { kfree(win); return 0; }
    win->id = next_id++;
    strlcpy(win->app_id, app_id, sizeof win->app_id);
    strlcpy(win->title, title, sizeof win->title);
    strlcpy(win->icon, icon, sizeof win->icon);
    win->w = MIN(w, scr_w - 40);
    win->h = MIN(h, work_h() - 40);
    win->minw = 320; win->minh = 200;
    /* cascade new windows */
    int k = nwin % 6;
    win->x = (scr_w - win->w) / 2 - 60 + k * 30;
    win->y = (work_h() - win->h) / 2 - 40 + k * 30;
    if (win->x < 0) win->x = 0;
    if (win->y < 0) win->y = 0;
    win->rx = win->x; win->ry = win->y; win->rw = win->w; win->rh = win->h;
    zorder[nwin++] = win;
    wm_focus(win);
    kprintf("DESKTOP: window opened app=%s\n", app_id);
    return win;
}

void wm_close(window_t *w) {
    if (!w) return;
    if (drag_win == w) { drag_mode = DRAG_NONE; drag_win = 0; }
    if (w->closed) w->closed(w);
    int j = 0;
    for (int i = 0; i < nwin; i++) if (zorder[i] != w) zorder[j++] = zorder[i];
    nwin = j;
    mru_remove(w);
    for (int i = 0; i < ndesk_hidden; i++) if (desk_hidden[i] == w) desk_hidden[i] = desk_hidden[--ndesk_hidden];
    kprintf("DESKTOP: window closed app=%s\n", w->app_id);
    surface_free(w->surf);
    if (w->state) kfree(w->state);
    kfree(w);
    window_t *a = wm_active();
    if (a) wm_invalidate(a);
    full_dirty = true;
}

void wm_minimize(window_t *w) {
    if (!w) return;
    w->minimized = true;
    /* move it to the end of the MRU list so focus goes to the next window */
    mru_remove(w);
    if (nmru < MAX_WIN) mru[nmru++] = w;
    window_t *a = wm_active();
    if (a) wm_invalidate(a);
    full_dirty = true;
}

static void save_restore(window_t *w) {
    if (!w->maximized && !w->snapped) { w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h; }
}

void wm_restore(window_t *w) {
    if (!w) return;
    if (w->maximized || w->snapped) {
        w->x = w->rx; w->y = w->ry; w->w = w->rw; w->h = w->rh;
        w->maximized = false; w->snapped = 0;
    }
    w->minimized = false;
    wm_invalidate(w);
}

void wm_toggle_max(window_t *w) {
    if (!w) return;
    if (w->maximized) { wm_restore(w); return; }
    save_restore(w);
    w->x = 0; w->y = 0; w->w = scr_w; w->h = work_h();
    w->maximized = true; w->snapped = 0;
    wm_invalidate(w);
}

void wm_snap_rect(window_t *w, int x, int y, int ww, int hh) {
    if (!w) return;
    save_restore(w);
    w->x = x; w->y = y; w->w = ww; w->h = hh;
    w->maximized = false; w->snapped = 1; w->minimized = false;
    wm_focus(w);
    kprintf("DESKTOP: window snapped app=%s %dx%d at %d,%d\n", w->app_id, ww, hh, x, y);
}

enum { Z_NONE, Z_LEFT, Z_RIGHT, Z_MAX, Z_TL, Z_TR, Z_BL, Z_BR };

static void zone_rect(int z, int *x, int *y, int *w, int *h) {
    int W = scr_w, H = work_h(), hw = W / 2, hh = H / 2;
    switch (z) {
    case Z_LEFT: *x = 0; *y = 0; *w = hw; *h = H; break;
    case Z_RIGHT: *x = hw; *y = 0; *w = W - hw; *h = H; break;
    case Z_TL: *x = 0; *y = 0; *w = hw; *h = hh; break;
    case Z_TR: *x = hw; *y = 0; *w = W - hw; *h = hh; break;
    case Z_BL: *x = 0; *y = hh; *w = hw; *h = H - hh; break;
    case Z_BR: *x = hw; *y = hh; *w = W - hw; *h = H - hh; break;
    default: *x = 0; *y = 0; *w = W; *h = H; break;
    }
}

static void apply_zone(window_t *w, int z) {
    if (z == Z_MAX) { if (!w->maximized) wm_toggle_max(w); return; }
    int x, y, ww, hh;
    zone_rect(z, &x, &y, &ww, &hh);
    wm_snap_rect(w, x, y, ww, hh);
}

void wm_snap_dir(window_t *w, int dir) {
    if (!w) return;
    int half = scr_w / 2;
    bool at_left = w->snapped && w->x == 0 && w->w == half;
    bool at_right = w->snapped && w->x == half;
    switch (dir) {
    case KEY_LEFT: if (at_right) wm_restore(w); else apply_zone(w, Z_LEFT); break;
    case KEY_RIGHT: if (at_left) wm_restore(w); else apply_zone(w, Z_RIGHT); break;
    case KEY_UP: if (!w->maximized) wm_toggle_max(w); break;
    case KEY_DOWN: if (w->maximized || w->snapped) wm_restore(w); else wm_minimize(w); break;
    }
}

void wm_show_desktop(void) {
    if (ndesk_hidden) {
        for (int i = 0; i < ndesk_hidden; i++) wm_focus(desk_hidden[i]);   /* least recent first */
        ndesk_hidden = 0;
    } else {
        for (int i = nmru - 1; i >= 0; i--) {     /* keep MRU order for restoring */
            if (!mru[i]->minimized) desk_hidden[ndesk_hidden++] = mru[i];
        }
        for (int i = 0; i < ndesk_hidden; i++) desk_hidden[i]->minimized = true;
    }
    kprintf("DESKTOP: show desktop (%d hidden)\n", ndesk_hidden);
    full_dirty = true;
}

/* ---------------- painting a window into its backing store ---------------- */

static void title_button_rect(window_t *w, int b, int *x, int *y, int *bw, int *bh) {
    *bw = 46; *bh = TITLE_H - 1;
    *x = w->w - (4 - b) * 46; *y = 0;
}

void wm_paint_window(window_t *w) {
    surface_t *s = w->surf;
    clip_set(s, 0, 0, w->w, w->h);
    bool active = wm_active() == w;
    fill_rect(s, 0, 0, w->w, w->h, T.win_bg);
    /* title bar */
    draw_icon(s, w->icon, 16, 12, (TITLE_H - 16) / 2);
    text_draw_fit(s, F_SMALL, 38, (TITLE_H - font_height(F_SMALL)) / 2, w->w - 38 - 150, w->title,
                  active ? T.text : T.win_inactive_text);
    static const char *gl[4] = { 0, "minimize", "maximize", "close" };
    for (int b = 1; b <= 3; b++) {
        int bx, by, bw, bh;
        title_button_rect(w, b, &bx, &by, &bw, &bh);
        bool hov = w->hover_btn == b;
        uint32_t gc = active ? T.text : T.win_inactive_text;
        if (hov && b == 3) { fill_rect(s, bx, by, bw, bh, T.danger); gc = rgb(255, 255, 255); }
        else if (hov) fill_rect(s, bx, by, bw, bh, T.card_hover);
        const char *g = gl[b];
        if (b == 2 && (w->maximized || w->snapped)) g = "restore";
        draw_glyph(s, g, 16, bx + (bw - 16) / 2, by + (bh - 16) / 2, gc);
    }
    /* client area */
    surface_t client;
    surface_view(&client, s, 0, TITLE_H, w->w, w->h - TITLE_H);
    hits_clear(&w->hits);
    if (w->paint) w->paint(w, &client);
    w->dirty = false;
}

/* ---------------- compositor ---------------- */

static bool transform_on(void) { return S.brightness < 100 || S.nightlight; }

static inline uint32_t transform(uint32_t c) {
    unsigned r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
    if (S.nightlight) { g = g * 228 / 255; b = b * 176 / 255; }
    if (S.brightness < 100) { r = r * S.brightness / 100; g = g * S.brightness / 100; b = b * S.brightness / 100; }
    return (r << 16) | (g << 8) | b;
}

static void present_rect(int x, int y, int w, int h) {
    int x0 = MAX(0, x), y0 = MAX(0, y), x1 = MIN(scr_w, x + w), y1 = MIN(scr_h, y + h);
    if (x1 <= x0 || y1 <= y0) return;
    bool tf = transform_on();
    for (int j = y0; j < y1; j++) {
        uint32_t *d = screen.px + (size_t)j * screen.pitch + x0;
        const uint32_t *s = backbuf->px + (size_t)j * backbuf->pitch + x0;
        if (!tf) memcpy(d, s, (size_t)(x1 - x0) * 4);
        else for (int i = 0; i < x1 - x0; i++) d[i] = transform(s[i]);
    }
}

static void draw_cursor(int x, int y) {
    const asset_t *a = asset_find("cursor/arrow");
    if (!a) { fill_rect(&screen, x, y, 3, 3, rgb(255, 255, 255)); return; }
    clip_reset(&screen);
    draw_image(&screen, "cursor/arrow", x - 1, y - 1);
}

#define CUR_W 20
#define CUR_H 28

static void compose(void) {
    surface_t *d = backbuf;
    clip_reset(d);
    if (!shell_fullscreen(d)) {
        blit(d, wall, 0, 0, scr_w, scr_h, 0, 0);
        draw_desktop_icons(d);
        window_t *act = wm_active();
        for (int i = 0; i < nwin; i++) {
            window_t *w = zorder[i];
            if (w->minimized) continue;
            if (w->dirty) wm_paint_window(w);
            int r = w->maximized ? 0 : WIN_R;
            clip_reset(d);
            clip_set(d, 0, 0, scr_w, work_h());
            if (!w->maximized) shadow_round(d, w->x, w->y + 4, w->w, w->h, r, w == act ? 22 : 14, w == act ? 70 : 40);
            blit_round(d, w->surf, 0, 0, w->w, w->h, w->x, w->y, r);
            if (!w->maximized) stroke_round(d, w->x, w->y, w->w, w->h, r, T.win_border, 255);
            clip_reset(d);
        }
        if (snap_preview) {
            int x, y, ww, hh;
            zone_rect(snap_preview, &x, &y, &ww, &hh);
            acrylic_round(d, wallblur, x + 8, y + 8, ww - 16, hh - 16, 10, T.accent, 90);
            stroke_round(d, x + 8, y + 8, ww - 16, hh - 16, 10, T.accent, 200);
        }
        shell_draw(d);
    }
    present_rect(0, 0, scr_w, scr_h);
    draw_cursor(mouse_x, mouse_y);
    cur_drawn_x = mouse_x; cur_drawn_y = mouse_y;
    full_dirty = false;
}

static void update_cursor(void) {
    if (cur_drawn_x == mouse_x && cur_drawn_y == mouse_y) return;
    present_rect(cur_drawn_x - 2, cur_drawn_y - 2, CUR_W + 4, CUR_H + 4);
    draw_cursor(mouse_x, mouse_y);
    cur_drawn_x = mouse_x; cur_drawn_y = mouse_y;
}

void wm_draw(surface_t *dst) { (void)dst; }

/* ---------------- mouse handling ---------------- */

static int edges_at(window_t *w, int x, int y) {
    if (w->maximized) return 0;
    const int m = 6;
    if (x < w->x - m || x >= w->x + w->w + m || y < w->y - m || y >= w->y + w->h + m) return 0;
    int e = 0;
    if (x < w->x + 4) e |= 1;
    if (x >= w->x + w->w - 4) e |= 2;
    if (y < w->y + 4) e |= 4;
    if (y >= w->y + w->h - 4) e |= 8;
    return e;
}

static window_t *window_at(int x, int y) {
    for (int i = nwin - 1; i >= 0; i--) {
        window_t *w = zorder[i];
        if (w->minimized) continue;
        if (x >= w->x - 6 && x < w->x + w->w + 6 && y >= w->y - 6 && y < w->y + w->h + 6) {
            if (x >= w->x && x < w->x + w->w && y >= w->y && y < w->y + w->h) return w;
            if (edges_at(w, x, y)) return w;
        }
    }
    return 0;
}

static int title_button_at(window_t *w, int lx, int ly) {
    if (ly < 0 || ly >= TITLE_H) return 0;
    for (int b = 1; b <= 3; b++) {
        int bx, by, bw, bh;
        title_button_rect(w, b, &bx, &by, &bw, &bh);
        if (lx >= bx && lx < bx + bw) return b;
    }
    return 0;
}

static int zone_for_pointer(int x, int y) {
    int H = work_h();
    if (y <= 1 && x > 8 && x < scr_w - 9) return Z_MAX;
    if (x <= 1) return y < H / 4 ? Z_TL : (y > H * 3 / 4 ? Z_BL : Z_LEFT);
    if (x >= scr_w - 2) return y < H / 4 ? Z_TR : (y > H * 3 / 4 ? Z_BR : Z_RIGHT);
    return Z_NONE;
}

static window_t *hover_win;

bool wm_busy(void) { return drag_mode != DRAG_NONE; }

static void set_hover_btn(window_t *w, int b) {
    if (hover_win && hover_win != w && hover_win->hover_btn) { hover_win->hover_btn = 0; wm_invalidate(hover_win); }
    if (w && w->hover_btn != b) { w->hover_btn = b; w->hover_btn_since = uptime_ms(); wm_invalidate(w); }
    hover_win = w;
}

static void client_hover(window_t *w, int lx, int ly) {
    int h = (w && ly >= 0) ? hits_at(&w->hits, lx, ly) : 0;
    if (w && w->hover_hit != h) { w->hover_hit = h; wm_invalidate(w); }
}

bool wm_mouse(event_t *ev) {
    int x = ev->x, y = ev->y;
    if (ev->type == EV_MOUSE_WHEEL) {
        window_t *w = window_at(x, y);
        if (w && w->mouse && y - w->y >= TITLE_H) w->mouse(w, ev, x - w->x, y - w->y - TITLE_H);
        return w != 0;
    }
    if (ev->type == EV_MOUSE_MOVE) {
        if (drag_mode == DRAG_MOVE && drag_win) {
            window_t *w = drag_win;
            if (w->maximized || w->snapped) {
                if (MAX(x - start_mx, start_mx - x) + MAX(y - start_my, start_my - y) < 6) return true;
                int rw = w->rw, rh = w->rh;
                int nx = x - (int)((int64_t)(x - w->x) * rw / MAX(1, w->w));
                w->maximized = false; w->snapped = 0;
                w->w = rw; w->h = rh; w->x = nx; w->y = MAX(0, y - TITLE_H / 2);
                drag_dx = x - w->x; drag_dy = y - w->y;
                wm_invalidate(w);
            }
            w->x = x - drag_dx;
            w->y = CLAMP(y - drag_dy, 0, work_h() - TITLE_H);
            int z = zone_for_pointer(x, y);
            if (z != snap_preview) snap_preview = z;
            full_dirty = true;
            return true;
        }
        if (drag_mode == DRAG_RESIZE && drag_win) {
            window_t *w = drag_win;
            int dx = x - start_mx, dy = y - start_my;
            int nx = start_x, ny = start_y, nw = start_w, nh = start_h;
            if (drag_edges & 2) nw = start_w + dx;
            if (drag_edges & 8) nh = start_h + dy;
            if (drag_edges & 1) { nw = start_w - dx; nx = start_x + dx; }
            if (drag_edges & 4) { nh = start_h - dy; ny = start_y + dy; }
            if (nw < w->minw) { if (drag_edges & 1) nx -= w->minw - nw; nw = w->minw; }
            if (nh < w->minh) { if (drag_edges & 4) ny -= w->minh - nh; nh = w->minh; }
            nw = MIN(nw, scr_w); nh = MIN(nh, work_h());
            w->x = nx; w->y = MAX(0, ny); w->w = nw; w->h = nh; w->snapped = 0;
            wm_invalidate(w);
            return true;
        }
        if (drag_mode == DRAG_CLIENT && drag_win) {
            if (drag_win->mouse) drag_win->mouse(drag_win, ev, x - drag_win->x, y - drag_win->y - TITLE_H);
            client_hover(drag_win, x - drag_win->x, y - drag_win->y - TITLE_H);
            return true;
        }
        if (drag_mode == DRAG_BUTTON && drag_win) {
            int b = title_button_at(drag_win, x - drag_win->x, y - drag_win->y);
            set_hover_btn(drag_win, b == drag_btn ? b : 0);
            return true;
        }
        window_t *w = window_at(x, y);
        int lx = w ? x - w->x : 0, ly = w ? y - w->y : 0;
        set_hover_btn(w, w ? title_button_at(w, lx, ly) : 0);
        if (hover_win && hover_win != w) client_hover(hover_win, -1, -1);
        client_hover(w, lx, ly - TITLE_H);
        if (w && w->mouse && ly >= TITLE_H) w->mouse(w, ev, lx, ly - TITLE_H);
        return w != 0;
    }

    if (ev->type == EV_MOUSE_DOWN) {
        window_t *w = window_at(x, y);
        if (!w) return false;
        wm_focus(w);
        int lx = x - w->x, ly = y - w->y;
        int e = edges_at(w, x, y);
        if (ev->button != BTN_LEFT) {
            if (w->mouse && ly >= TITLE_H) w->mouse(w, ev, lx, ly - TITLE_H);
            return true;
        }
        if (e) {
            drag_mode = DRAG_RESIZE; drag_win = w; drag_edges = e;
            start_x = w->x; start_y = w->y; start_w = w->w; start_h = w->h; start_mx = x; start_my = y;
            return true;
        }
        if (ly < TITLE_H) {
            int b = title_button_at(w, lx, ly);
            if (b) { drag_mode = DRAG_BUTTON; drag_win = w; drag_btn = b; return true; }
            uint64_t now = uptime_ms();
            if (last_title_win == w && now - last_title_click < 450) {
                wm_toggle_max(w);
                last_title_click = 0;
                return true;
            }
            last_title_click = now; last_title_win = w;
            drag_mode = DRAG_MOVE; drag_win = w; drag_dx = lx; drag_dy = ly; start_mx = x; start_my = y;
            return true;
        }
        drag_mode = DRAG_CLIENT; drag_win = w;
        w->press_hit = hits_at(&w->hits, lx, ly - TITLE_H);
        if (w->mouse) w->mouse(w, ev, lx, ly - TITLE_H);
        if (w->press_hit) wm_invalidate(w);
        return true;
    }

    if (ev->type == EV_MOUSE_UP) {
        window_t *w = drag_win;
        int mode = drag_mode;
        drag_mode = DRAG_NONE; drag_win = 0;
        if (!w) return window_at(x, y) != 0;
        if (mode == DRAG_MOVE) {
            if (snap_preview) { int z = snap_preview; snap_preview = 0; apply_zone(w, z); }
            full_dirty = true;
        } else if (mode == DRAG_BUTTON) {
            int b = title_button_at(w, x - w->x, y - w->y);
            if (b == drag_btn) {
                if (b == 1) wm_minimize(w);
                else if (b == 2) wm_toggle_max(w);
                else if (b == 3) { wm_close(w); return true; }
            }
            set_hover_btn(0, 0);
        } else if (mode == DRAG_CLIENT) {
            int lx = x - w->x, ly = y - w->y - TITLE_H;
            int h = hits_at(&w->hits, lx, ly);
            int pressed = w->press_hit;
            w->press_hit = 0;
            if (w->mouse) w->mouse(w, ev, lx, ly);
            if (h && h == pressed && w->click) w->click(w, h, lx, ly);
            wm_invalidate(w);
        }
        return true;
    }
    return false;
}

bool wm_key(event_t *ev) {
    window_t *w = wm_active();
    if (!w || ev->type != EV_KEY_DOWN) return false;
    if (ev->key == KEY_F4 && (ev->mods & MOD_ALT)) { wm_close(w); return true; }
    if (w->key) { w->key(w, ev); return true; }
    return false;
}

/* ---------------- main loop ---------------- */

void desktop_run(void) {
    scr_w = screen.w; scr_h = screen.h;
    backbuf = surface_new(scr_w, scr_h);
    if (!backbuf) { kprintf("DESKTOP: no memory for the back buffer\n"); return; }
    mouse_x = scr_w / 2; mouse_y = scr_h / 2;
    vfs_init();
    audio_init();
    theme_apply();
    shell_init();
    kprintf("DESKTOP: started %dx%d, heap free %lu MiB\n", scr_w, scr_h, heap_free_bytes() >> 20);
    full_dirty = true;
    for (;;) {
        event_t ev;
        int handled = 0;
        while (handled < 256 && input_next(&ev)) {
            handled++;
            if (ev.type == EV_MOUSE_MOVE) {
                mouse_x = CLAMP(mouse_x + ev.dx, 0, scr_w - 1);
                mouse_y = CLAMP(mouse_y + ev.dy, 0, scr_h - 1);
            }
            ev.x = mouse_x; ev.y = mouse_y;
            if (ev.type == EV_KEY_DOWN || ev.type == EV_KEY_UP) {
                if (!shell_key(&ev)) wm_key(&ev);
                continue;
            }
            if (shell_fullscreen_active()) { shell_mouse(&ev); continue; }
            if (wm_busy()) { wm_mouse(&ev); continue; }
            if (shell_mouse(&ev)) {
                if (ev.type == EV_MOUSE_MOVE) { window_t *h = hover_win; if (h) { set_hover_btn(0, 0); client_hover(h, -1, -1); } }
                continue;
            }
            if (wm_mouse(&ev)) continue;
            desktop_icons_mouse(&ev);
        }
        shell_tick();
        for (int i = 0; i < nwin; i++) if (zorder[i]->tick) zorder[i]->tick(zorder[i]);
        vfs_tick();
        audio_pump();
        if (full_dirty) compose();
        else update_cursor();
        if (!input_pending()) cpu_idle();
    }
}

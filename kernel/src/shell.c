/* AuroraOS desktop - shell: taskbar, Start menu, quick settings, notifications,
 * Alt+Tab, snap layouts, desktop icons, lock and sign-in screens, shortcuts. */
#include "desktop.h"

theme_t T;
settings_t S = { .dark = false, .accent = 0, .transparency = true, .nightlight = false,
                 .brightness = 100, .volume = 60, .dnd = false, .airplane = false,
                 .tz_min = 540, .installed = 0, .clock24 = true };
const uint32_t accent_colors[6] = { 0x2F7DF6, 0x0EA5A0, 0x7C5CF0, 0xE0457B, 0xE8890C, 0x2EA44F };
const char *accent_names[6] = { "Aurora blue", "Teal", "Violet", "Rose", "Amber", "Green" };

/* ------------------------------------------------------------------ state */

enum { SCR_LOCK, SCR_SIGNIN, SCR_DESKTOP, SCR_OFF };
enum { OV_NONE, OV_START, OV_QUICK, OV_NOTIF, OV_CONTEXT, OV_FLYOUT };

static int state = SCR_LOCK;
static int overlay;
static bool power_menu;           /* inside the Start menu or on the sign-in screen */
static int start_view;            /* 0 pinned, 1 all apps */
static char search[48];
static int search_sel;
static bool alttab;
static int alttab_sel;
static bool super_pending;
static hitlist_t hl, dhl;          /* shell hits, desktop-icon hits */
static int hover_id, press_id, slider_drag;
static int ov_x, ov_y, ov_w, ov_h; /* rectangle of the open overlay */
static int cm_x, cm_y;
static window_t *flyout_win;
static int fly_x, fly_y;
static datetime_t now;
static uint64_t last_rtc_ms;
static int desk_sel = -1;
static uint64_t desk_click_ms;
static int desk_click_idx = -1;
static bool welcomed;

typedef struct { char icon[24], app[24], title[64], body[96]; datetime_t when; } notif_t;
static notif_t notifs[8];
static int nnotif, unread;
static uint64_t toast_until;

/* ------------------------------------------------------------------ hits */

void hits_clear(hitlist_t *l) { l->n = 0; }

void hits_add(hitlist_t *l, int id, int x, int y, int w, int h) {
    if (l->n < MAX_HITS) l->h[l->n++] = (hit_t){ id, x, y, w, h };
}

int hits_at(const hitlist_t *l, int x, int y) {
    for (int i = l->n - 1; i >= 0; i--) {
        const hit_t *h = &l->h[i];
        if (x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h) return h->id;
    }
    return 0;
}

const hit_t *hits_get(const hitlist_t *l, int id) {
    for (int i = 0; i < l->n; i++) if (l->h[i].id == id) return &l->h[i];
    return 0;
}

/* ------------------------------------------------------------------ theme */

/* a small, heavily blurred copy of an image, for acrylic panels */
static surface_t *make_blur(const surface_t *src) {
    int w = 320, h = (int)((int64_t)src->h * 320 / MAX(1, src->w));
    if (h < 8) h = 8;
    surface_t *a = surface_new(w, h), *b = surface_new(w, h);
    if (!a || !b) { surface_free(a); surface_free(b); return 0; }
    blit_scaled(a, src, 0, 0, w, h);
    for (int pass = 0; pass < 6; pass++) {
        surface_t *in = (pass & 1) ? b : a, *out = (pass & 1) ? a : b;
        bool horiz = pass % 2 == 0;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                unsigned r = 0, g = 0, bl = 0, n = 0;
                for (int k = -4; k <= 4; k++) {
                    int xx = horiz ? CLAMP(x + k, 0, w - 1) : x, yy = horiz ? y : CLAMP(y + k, 0, h - 1);
                    uint32_t c = in->px[yy * w + xx];
                    r += (c >> 16) & 255; g += (c >> 8) & 255; bl += c & 255; n++;
                }
                out->px[y * w + x] = rgb((uint8_t)(r / n), (uint8_t)(g / n), (uint8_t)(bl / n));
            }
    }
    surface_free(b);
    return a;
}

void set_wallpaper_path(const char *path) {
    strlcpy(S.wallpaper, path, sizeof S.wallpaper);
    theme_apply();
    vfs_touch();
}

void theme_apply(void) {
    static char loaded_key[128];
    T.dark = S.dark;
    rtc_offset_min = S.tz_min;
    T.accent = accent_colors[CLAMP(S.accent, 0, 5)];
    T.accent_hover = mix(T.accent, S.dark ? rgb(255, 255, 255) : 0, 30);
    T.on_accent = rgb(255, 255, 255);
    T.danger = rgb(0xC4, 0x2B, 0x1C);
    if (S.dark) {
        T.text = rgb(0xFF, 0xFF, 0xFF); T.text2 = rgb(0xC8, 0xCB, 0xD2); T.text3 = rgb(0x8A, 0x8F, 0x99);
        T.win_bg = rgb(0x20, 0x22, 0x27); T.win_border = rgb(0x3A, 0x3D, 0x45); T.win_inactive_text = rgb(0x9A, 0x9E, 0xA8);
        T.card = rgb(0x2B, 0x2E, 0x35); T.card_hover = rgb(0x36, 0x3A, 0x42); T.card_border = rgb(0x3C, 0x40, 0x49);
        T.divider = rgb(0x3A, 0x3D, 0x45);
        T.panel_tint = rgb(0x24, 0x27, 0x2E); T.taskbar_tint = rgb(0x1B, 0x1E, 0x24);
        T.overlay = rgb(255, 255, 255);
        T.panel_alpha = 200; T.taskbar_alpha = 190; T.hover_alpha = 22;
    } else {
        T.text = rgb(0x1A, 0x1C, 0x21); T.text2 = rgb(0x5B, 0x61, 0x6E); T.text3 = rgb(0x9A, 0xA0, 0xAB);
        T.win_bg = rgb(0xF4, 0xF5, 0xF8); T.win_border = rgb(0xD5, 0xD9, 0xE0); T.win_inactive_text = rgb(0x8A, 0x90, 0x9C);
        T.card = rgb(0xFF, 0xFF, 0xFF); T.card_hover = rgb(0xE9, 0xEC, 0xF1); T.card_border = rgb(0xE0, 0xE3, 0xE9);
        T.divider = rgb(0xDF, 0xE2, 0xE8);
        T.panel_tint = rgb(0xF2, 0xF4, 0xF8); T.taskbar_tint = rgb(0xEE, 0xF1, 0xF6);
        T.overlay = rgb(0, 0, 0);
        T.panel_alpha = 205; T.taskbar_alpha = 195; T.hover_alpha = 14;
    }
    char key[128];
    snprintf(key, sizeof key, "%d|%s", (int)S.dark, S.wallpaper);
    if (strcmp(key, loaded_key) && scr_w) {
        strlcpy(loaded_key, key, sizeof loaded_key);
        surface_t *old_w = wall, *old_b = wallblur;
        wall = surface_new(scr_w, scr_h);
        wallblur = surface_new(scr_w, scr_h);
        surface_t *src = 0, *bsrc = 0;
        if (S.wallpaper[0]) {
            vnode_t *f = vfs_lookup(S.wallpaper, 0);
            if (f && !f->dir) src = qoi_decode_mem(f->data, f->size);
            if (src) bsrc = make_blur(src);
            else S.wallpaper[0] = 0;
        }
        if (!src) {
            src = asset_decode_image(S.dark ? "wall/dark" : "wall/light");
            bsrc = asset_decode_image(S.dark ? "wallblur/dark" : "wallblur/light");
        }
        for (int k = 0; k < 2; k++) {
            surface_t *dst = k ? wallblur : wall, *s = k ? bsrc : src;
            if (!dst) continue;
            if (!s) { draw_gradient(dst, S.dark ? rgb(8, 16, 40) : rgb(160, 196, 245), S.dark ? rgb(20, 50, 90) : rgb(250, 230, 236)); continue; }
            int dw, dh;
            if ((int64_t)scr_w * s->h > (int64_t)scr_h * s->w) { dw = scr_w; dh = (int)((int64_t)s->h * scr_w / s->w); }
            else { dh = scr_h; dw = (int)((int64_t)s->w * scr_h / s->h); }
            blit_scaled(dst, s, (scr_w - dw) / 2, (scr_h - dh) / 2, dw, dh);
        }
        surface_free(src); surface_free(bsrc);
        surface_free(old_w); surface_free(old_b);
        kprintf("DESKTOP: theme %s%s%s\n", S.dark ? "dark" : "light", S.wallpaper[0] ? ", wallpaper " : "", S.wallpaper);
    }
    for (int i = 0; i < wm_count(); i++) wm_invalidate(wm_at(i));
    desktop_dirty();
}

/* ------------------------------------------------------------------ widgets */

void ui_hover_bg(surface_t *s, int x, int y, int w, int h, int r, bool hover, bool press) {
    if (!hover && !press) return;
    fill_round(s, x, y, w, h, r, T.overlay, press ? T.hover_alpha / 2 + 4 : T.hover_alpha);
}

void ui_toggle(surface_t *s, int x, int y, bool on) {
    if (on) {
        fill_round(s, x, y, 40, 20, 10, T.accent, 255);
        fill_circle(s, x + 30, y + 10, 6, T.on_accent, 255);
    } else {
        stroke_round(s, x, y, 40, 20, 10, T.text2, 255);
        fill_circle(s, x + 10, y + 10, 5, T.text2, 255);
    }
}

void ui_slider(surface_t *s, int x, int y, int w, int value, int maxv) {
    int kx = x + 10 + (int)((int64_t)(w - 20) * value / MAX(1, maxv));
    fill_round(s, x + 10, y - 2, w - 20, 4, 2, T.text3, 255);
    fill_round(s, x + 10, y - 2, kx - x - 10, 4, 2, T.accent, 255);
    fill_circle(s, kx, y, 10, T.card, 255);
    stroke_round(s, kx - 10, y - 10, 20, 20, 10, T.card_border, 255);
    fill_circle(s, kx, y, 6, T.accent, 255);
}

void ui_button(surface_t *s, int x, int y, int w, int h, const char *label, bool primary, bool hover) {
    if (primary) fill_round(s, x, y, w, h, 6, hover ? T.accent_hover : T.accent, 255);
    else { fill_round(s, x, y, w, h, 6, hover ? T.card_hover : T.card, 255); stroke_round(s, x, y, w, h, 6, T.card_border, 255); }
    text_draw_center(s, F_SEMI, x + w / 2, y + (h - font_height(F_SEMI)) / 2, label, primary ? T.on_accent : T.text);
}

static void panel(surface_t *d, int x, int y, int w, int h, int r) {
    shadow_round(d, x, y + 4, w, h, r, 24, 55);
    acrylic_round(d, wallblur, x, y, w, h, r, T.panel_tint, S.transparency ? T.panel_alpha : 255);
    stroke_round(d, x, y, w, h, r, T.card_border, 255);
    hits_add(&hl, 98, x, y, w, h);
    ov_x = x; ov_y = y; ov_w = w; ov_h = h;
}

static bool hov(int id) { return hover_id == id; }

/* ------------------------------------------------------------------ notifications */

void notify(const char *icon, const char *app, const char *title, const char *body) {
    for (int i = MIN(nnotif, 7); i > 0; i--) notifs[i] = notifs[i - 1];
    if (nnotif < 8) nnotif++;
    notif_t *n = &notifs[0];
    strlcpy(n->icon, icon, sizeof n->icon);
    strlcpy(n->app, app, sizeof n->app);
    strlcpy(n->title, title, sizeof n->title);
    strlcpy(n->body, body, sizeof n->body);
    n->when = now;
    unread++;
    if (!S.dnd) toast_until = uptime_ms() + 6000;
    kprintf("DESKTOP: notification \"%s\"\n", title);
    desktop_dirty();
}

/* ------------------------------------------------------------------ search */

typedef struct { const char *name, *icon, *keys; int action; } setting_t;
enum { ACT_DARK = 1, ACT_LIGHT, ACT_PERSONAL, ACT_NIGHT, ACT_BRIGHT, ACT_ABOUT, ACT_LOCK, ACT_RESTART, ACT_OFF };
static const setting_t settings_items[] = {
    { "Dark mode", "settings", "dark theme night colors", ACT_DARK },
    { "Light mode", "settings", "light theme day colors", ACT_LIGHT },
    { "Personalization", "settings", "accent color theme wallpaper transparency", ACT_PERSONAL },
    { "Night light", "settings", "warm blue light display", ACT_NIGHT },
    { "Display brightness", "settings", "screen brightness display", ACT_BRIGHT },
    { "About AuroraOS", "info", "version system information pc specs", ACT_ABOUT },
    { "Lock", "settings", "lock screen sign out", ACT_LOCK },
    { "Restart", "settings", "reboot restart power", ACT_RESTART },
    { "Shut down", "settings", "power off shutdown turn off", ACT_OFF },
};
#define NSET ((int)(sizeof settings_items / sizeof settings_items[0]))

typedef struct { bool is_app; int idx; } result_t;
static result_t results[16];
static int nresults;

static void run_search(void) {
    nresults = 0;
    if (!search[0]) return;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < app_count && nresults < 16; i++) {
            if (!app_installed(apps[i].id)) continue;
            bool name = stristr(apps[i].name, search) != 0;
            bool kw = stristr(apps[i].keywords, search) != 0;
            if ((pass == 0 && name) || (pass == 1 && !name && kw)) results[nresults++] = (result_t){ true, i };
        }
    for (int i = 0; i < NSET && nresults < 16; i++)
        if (stristr(settings_items[i].name, search) || stristr(settings_items[i].keys, search))
            results[nresults++] = (result_t){ false, i };
    if (search_sel >= nresults) search_sel = 0;
}

static void close_overlay(void) {
    if (overlay || power_menu) desktop_dirty();
    overlay = OV_NONE; power_menu = false; flyout_win = 0; slider_drag = 0;
}

static void open_overlay(int ov) {
    close_overlay();
    overlay = ov;
    if (ov == OV_START) { search[0] = 0; nresults = 0; search_sel = 0; start_view = 0; kprintf("DESKTOP: start menu open\n"); }
    if (ov == OV_QUICK) kprintf("DESKTOP: quick settings open\n");
    if (ov == OV_NOTIF) { unread = 0; toast_until = 0; kprintf("DESKTOP: notification center open\n"); }
    desktop_dirty();
}

static void lock_now(void) {
    close_overlay();
    alttab = false;
    state = SCR_LOCK;
    kprintf("DESKTOP: lock screen\n");
    desktop_dirty();
}

static void do_action(int act) {
    close_overlay();
    switch (act) {
    case ACT_DARK: S.dark = true; theme_apply(); break;
    case ACT_LIGHT: S.dark = false; theme_apply(); break;
    case ACT_PERSONAL: case ACT_NIGHT: case ACT_BRIGHT: app_launch("settings"); break;
    case ACT_ABOUT: app_launch("about"); break;
    case ACT_LOCK: lock_now(); break;
    case ACT_RESTART: vfs_flush(); kprintf("DESKTOP: restarting\n"); reboot(); break;
    case ACT_OFF:
        vfs_flush();
        state = SCR_OFF; desktop_dirty();
        kprintf("DESKTOP: shutting down\n");
        power_off();
        break;
    }
}

static void launch_result(int i) {
    if (i < 0 || i >= nresults) return;
    result_t r = results[i];
    close_overlay();
    if (r.is_app) app_launch(apps[r.idx].id);
    else do_action(settings_items[r.idx].action);
}

void shell_open_snap_flyout(window_t *w, int x, int y) {
    close_overlay();
    overlay = OV_FLYOUT;
    flyout_win = w;
    fly_x = CLAMP(x, 8, scr_w - 300 - 8);
    fly_y = CLAMP(y, 8, work_h() - 120);
    kprintf("DESKTOP: snap layouts open\n");
    desktop_dirty();
}

bool shell_overlay_open(void) { return overlay != OV_NONE || alttab; }
bool shell_fullscreen_active(void) { return state != SCR_DESKTOP; }

/* ------------------------------------------------------------------ taskbar */

typedef struct { const char *app; window_t *win; } slot_t;
static slot_t slots[24];
static int nslots;

static void build_slots(void) {
    nslots = 0;
    for (int i = 0; i < app_count; i++)
        if (apps[i].pinned) slots[nslots++] = (slot_t){ apps[i].id, wm_find_app(apps[i].id) };
    for (int i = 0; i < wm_count() && nslots < 24; i++) {
        window_t *w = wm_at(i);
        bool found = false;
        for (int k = 0; k < nslots; k++) if (!strcmp(slots[k].app, w->app_id)) found = true;
        if (!found) slots[nslots++] = (slot_t){ w->app_id, w };
    }
}

static void fmt_time(char *b, size_t n) { snprintf(b, n, "%d:%02d", now.hour, now.minute); }
static void fmt_date(char *b, size_t n) { snprintf(b, n, "%d/%02d/%02d", now.year, now.month, now.day); }

static void draw_taskbar(surface_t *d) {
    int y0 = scr_h - TASKBAR_H;
    clip_reset(d);
    acrylic_round(d, wallblur, 0, y0, scr_w, TASKBAR_H, 0, T.taskbar_tint, S.transparency ? T.taskbar_alpha : 255);
    fill_rect(d, 0, y0, scr_w, 1, T.card_border);
    hits_add(&hl, 99, 0, y0, scr_w, TASKBAR_H);

    build_slots();
    int n = 2 + nslots, bw = 40, gap = 4;
    int total = n * bw + (n - 1) * gap;
    int x = (scr_w - total) / 2, by = y0 + 4;
    /* Start */
    ui_hover_bg(d, x, by, bw, bw, 5, hov(100) || overlay == OV_START, press_id == 100);
    draw_icon(d, "start", 24, x + 8, by + 8);
    hits_add(&hl, 100, x, by, bw, bw);
    x += bw + gap;
    /* Search */
    ui_hover_bg(d, x, by, bw, bw, 5, hov(101), press_id == 101);
    draw_glyph(d, "search", 20, x + 10, by + 10, T.text);
    hits_add(&hl, 101, x, by, bw, bw);
    x += bw + gap;
    window_t *act = wm_active();
    for (int i = 0; i < nslots; i++) {
        const app_t *a = app_get(slots[i].app);
        window_t *w = slots[i].win;
        bool focused = w && w == act;
        ui_hover_bg(d, x, by, bw, bw, 5, hov(110 + i) || focused, press_id == 110 + i);
        draw_icon(d, a ? a->icon : "info", 24, x + 8, by + 8);
        if (w) {
            int pw = focused ? 16 : 6;
            fill_round(d, x + (bw - pw) / 2, by + bw - 3, pw, 3, 1, focused ? T.accent : T.text3, 255);
        }
        hits_add(&hl, 110 + i, x, by, bw, bw);
        x += bw + gap;
    }

    /* right side: show desktop sliver, clock, tray */
    int rx = scr_w - 8;
    ui_hover_bg(d, rx, y0 + 4, 6, 40, 2, hov(152), false);
    if (hov(152)) fill_rect(d, rx + 2, y0 + 10, 1, 28, T.text3);
    hits_add(&hl, 152, rx, y0, 8, TASKBAR_H);
    char tb[16], db[16];
    fmt_time(tb, sizeof tb); fmt_date(db, sizeof db);
    int cw = MAX(text_width(F_SMALL, tb), text_width(F_SMALL, db)) + 24 + (unread ? 18 : 0);
    int cx = rx - 4 - cw;
    ui_hover_bg(d, cx, y0 + 4, cw, 40, 5, hov(151) || overlay == OV_NOTIF, press_id == 151);
    int tx = cx + 12;
    text_draw(d, F_SMALL, tx + (cw - 24 - (unread ? 18 : 0) - text_width(F_SMALL, tb)), y0 + 7, tb, T.text);
    text_draw(d, F_SMALL, tx, y0 + 25, db, T.text);
    if (unread) {
        char u[8]; snprintf(u, sizeof u, "%d", MIN(unread, 9));
        fill_circle(d, cx + cw - 16, y0 + 24, 8, T.accent, 255);
        text_draw_center(d, F_SMALL, cx + cw - 16, y0 + 24 - font_height(F_SMALL) / 2, u, T.on_accent);
    }
    hits_add(&hl, 151, cx, y0 + 4, cw, 40);
    int qw = 64, qx = cx - 4 - qw;
    ui_hover_bg(d, qx, y0 + 4, qw, 40, 5, hov(150) || overlay == OV_QUICK, press_id == 150);
    draw_glyph(d, "globe", 16, qx + 12, y0 + 16, T.text);
    draw_glyph(d, S.volume ? "volume" : "mute", 16, qx + 36, y0 + 16, T.text);
    hits_add(&hl, 150, qx, y0 + 4, qw, 40);
}

/* ------------------------------------------------------------------ Start menu */

static void draw_app_cell(surface_t *d, int id, const app_t *a, int x, int y, int w, int h) {
    ui_hover_bg(d, x + 4, y, w - 8, h, 6, hov(id), press_id == id);
    draw_icon(d, a->icon, 32, x + (w - 32) / 2, y + 12);
    int tw = text_width(F_SMALL, a->name);
    if (tw > w - 8) text_draw_fit(d, F_SMALL, x + 6, y + 52, w - 12, a->name, T.text);
    else text_draw(d, F_SMALL, x + (w - tw) / 2, y + 52, a->name, T.text);
    hits_add(&hl, id, x + 4, y, w - 8, h);
}

static void ago(char *b, size_t n, uint64_t when) {
    uint64_t s = (uptime_ms() - when) / 1000;
    if (s < 60) snprintf(b, n, "Opened just now");
    else if (s < 3600) snprintf(b, n, "Opened %lu min ago", s / 60);
    else snprintf(b, n, "Opened %lu h ago", s / 3600);
}

static void draw_start(surface_t *d) {
    int mw = MIN(640, scr_w - 24), mh = MIN(680, work_h() - 24);
    int mx = (scr_w - mw) / 2, my = work_h() - 12 - mh;
    panel(d, mx, my, mw, mh, 8);
    clip_set(d, mx, my, mw, mh);

    /* search box */
    int sx = mx + 32, sy = my + 28, sw = mw - 64;
    fill_round(d, sx, sy, sw, 36, 18, T.card, 255);
    stroke_round(d, sx, sy, sw, 36, 18, T.card_border, 255);
    fill_rect(d, sx + 18, sy + 34, sw - 36, 2, T.accent);
    draw_glyph(d, "search", 16, sx + 16, sy + 10, T.text2);
    if (search[0]) {
        int tw = text_draw(d, F_BODY, sx + 44, sy + 9, search, T.text);
        fill_rect(d, sx + 45 + tw, sy + 9, 1, 18, T.text);
    } else {
        fill_rect(d, sx + 44, sy + 9, 1, 18, T.text);
        text_draw(d, F_BODY, sx + 50, sy + 9, "Search for apps and settings", T.text3);
    }
    hits_add(&hl, 200, sx, sy, sw, 36);

    if (search[0]) {
        int y = my + 92;
        if (!nresults) {
            text_draw(d, F_BODY, mx + 48, y + 10, "No results. Try \"settings\", \"dark\" or \"notes\".", T.text2);
        } else {
            text_draw(d, F_SEMI, mx + 48, y, "Best match", T.text);
            y += 28;
            for (int i = 0; i < nresults && y < my + mh - 90; i++) {
                result_t r = results[i];
                const char *nm = r.is_app ? apps[r.idx].name : settings_items[r.idx].name;
                const char *ic = r.is_app ? apps[r.idx].icon : settings_items[r.idx].icon;
                const char *kind = r.is_app ? "App" : "Setting";
                int h = i == 0 ? 64 : 44;
                bool sel = i == search_sel;
                if (sel) fill_round(d, mx + 32, y, mw - 64, h, 6, T.overlay, T.hover_alpha + 6);
                ui_hover_bg(d, mx + 32, y, mw - 64, h, 6, hov(300 + i) && !sel, press_id == 300 + i);
                if (sel) fill_round(d, mx + 32, y + h / 2 - 8, 3, 16, 1, T.accent, 255);
                int isz = i == 0 ? 32 : 24;
                draw_icon(d, ic, isz, mx + 48, y + (h - isz) / 2);
                text_draw(d, i == 0 ? F_SEMI : F_BODY, mx + 60 + isz, y + (i == 0 ? 14 : 13), nm, T.text);
                if (i == 0) text_draw(d, F_SMALL, mx + 60 + isz, y + 34, kind, T.text2);
                else text_draw(d, F_SMALL, mx + mw - 48 - text_width(F_SMALL, kind), y + 15, kind, T.text2);
                hits_add(&hl, 300 + i, mx + 32, y, mw - 64, h);
                y += h + 4;
                if (i == 0 && nresults > 1) { text_draw(d, F_SEMI, mx + 48, y + 8, "More results", T.text); y += 34; }
            }
        }
    } else if (start_view == 0) {
        text_draw(d, F_SEMI, mx + 48, my + 92, "Pinned", T.text);
        const char *al = "All apps";
        int bw = text_width(F_SMALL, al) + 36, bx = mx + mw - 48 - bw;
        fill_round(d, bx, my + 88, bw, 26, 4, hov(201) ? T.card_hover : T.card, 255);
        stroke_round(d, bx, my + 88, bw, 26, 4, T.card_border, 255);
        text_draw(d, F_SMALL, bx + 10, my + 93, al, T.text);
        draw_glyph(d, "chevron_right", 16, bx + bw - 22, my + 93, T.text);
        hits_add(&hl, 201, bx, my + 88, bw, 26);

        int cols = 6, cw = (mw - 64) / cols, ch = 80, gy = my + 124;
        int k = 0;
        for (int i = 0; i < app_count; i++) {
            if (!strcmp(apps[i].id, "trash") || !app_installed(apps[i].id)) continue;
            if (k >= 18) break;
            draw_app_cell(d, 210 + i, &apps[i], mx + 32 + (k % cols) * cw, gy + (k / cols) * (ch + 4), cw, ch);
            k++;
        }
        int ry = gy + ((k + cols - 1) / cols) * (ch + 4) + 20;
        text_draw(d, F_SEMI, mx + 48, ry, "Recommended", T.text);
        ry += 30;
        if (!recent_count) {
            text_draw(d, F_BODY, mx + 48, ry + 6, "The apps and files you open will show up here.", T.text2);
        }
        int iw = (mw - 64) / 2;
        for (int i = 0; i < recent_count && i < 4; i++) {
            const app_t *a = app_get(recents[i].app);
            if (!a) continue;
            int ix = mx + 32 + (i % 2) * iw, iy = ry + (i / 2) * 56;
            ui_hover_bg(d, ix, iy, iw - 8, 52, 6, hov(260 + i), press_id == 260 + i);
            draw_icon(d, a->icon, 32, ix + 12, iy + 10);
            text_draw_fit(d, F_BODY, ix + 56, iy + 8, iw - 72, a->name, T.text);
            char b[40]; ago(b, sizeof b, recents[i].when);
            text_draw(d, F_SMALL, ix + 56, iy + 28, b, T.text2);
            hits_add(&hl, 260 + i, ix, iy, iw - 8, 52);
        }
    } else {
        text_draw(d, F_SEMI, mx + 48, my + 92, "All apps", T.text);
        const char *bk = "Back";
        int bw = text_width(F_SMALL, bk) + 36, bx = mx + mw - 48 - bw;
        fill_round(d, bx, my + 88, bw, 26, 4, hov(201) ? T.card_hover : T.card, 255);
        stroke_round(d, bx, my + 88, bw, 26, 4, T.card_border, 255);
        draw_glyph(d, "chevron_left", 16, bx + 8, my + 93, T.text);
        text_draw(d, F_SMALL, bx + 26, my + 93, bk, T.text);
        hits_add(&hl, 201, bx, my + 88, bw, 26);
        /* alphabetical list */
        int order[32], n = 0;
        for (int i = 0; i < app_count; i++) if (app_installed(apps[i].id)) order[n++] = i;
        for (int i = 0; i < n; i++)
            for (int j = i + 1; j < n; j++)
                if (strcmp(apps[order[j]].name, apps[order[i]].name) < 0) { int t = order[i]; order[i] = order[j]; order[j] = t; }
        int y = my + 128;
        char letter = 0;
        for (int k = 0; k < n && y < my + mh - 100; k++) {
            const app_t *a = &apps[order[k]];
            if (a->name[0] != letter) {
                letter = a->name[0];
                char l[2] = { letter, 0 };
                text_draw(d, F_SMALL, mx + 52, y + 2, l, T.accent);
                y += 22;
            }
            ui_hover_bg(d, mx + 40, y, mw - 80, 36, 5, hov(210 + order[k]), press_id == 210 + order[k]);
            draw_icon(d, a->icon, 24, mx + 52, y + 6);
            text_draw(d, F_BODY, mx + 88, y + 9, a->name, T.text);
            hits_add(&hl, 210 + order[k], mx + 40, y, mw - 80, 36);
            y += 38;
        }
    }

    /* bottom bar */
    int by = my + mh - 64;
    fill_rect(d, mx + 1, by, mw - 2, 1, T.divider);
    ui_hover_bg(d, mx + 36, by + 12, 140, 40, 5, hov(281), false);
    draw_image(d, "avatar/32", mx + 48, by + 16);
    text_draw(d, F_BODY, mx + 90, by + 23, "User", T.text);
    hits_add(&hl, 281, mx + 36, by + 12, 140, 40);
    int pbx = mx + mw - 48 - 40;
    ui_hover_bg(d, pbx, by + 12, 40, 40, 5, hov(280) || power_menu, press_id == 280);
    draw_glyph(d, "power", 16, pbx + 12, by + 24, T.text);
    hits_add(&hl, 280, pbx, by + 12, 40, 40);
    clip_reset(d);

    if (power_menu) {
        static const char *lbl[3] = { "Lock", "Restart", "Shut down" };
        static const char *gl[3] = { "lock", "restart", "power" };
        int pw = 180, ph = 3 * 36 + 12, px = pbx + 40 - pw, py = by + 4 - ph;
        shadow_round(d, px, py + 4, pw, ph, 8, 16, 70);
        fill_round(d, px, py, pw, ph, 8, T.card, 255);
        stroke_round(d, px, py, pw, ph, 8, T.card_border, 255);
        hits_add(&hl, 97, px, py, pw, ph);
        for (int i = 0; i < 3; i++) {
            int iy = py + 6 + i * 36;
            ui_hover_bg(d, px + 4, iy, pw - 8, 34, 4, hov(400 + i), press_id == 400 + i);
            draw_glyph(d, gl[i], 16, px + 16, iy + 9, T.text);
            text_draw(d, F_BODY, px + 44, iy + 9, lbl[i], T.text);
            hits_add(&hl, 400 + i, px + 4, iy, pw - 8, 34);
        }
    }
}

/* ------------------------------------------------------------------ quick settings */

static void draw_quick(surface_t *d) {
    int pw = 360, tile_w = 100, tile_h = 48;
    int ph = 20 + 2 * (tile_h + 30) + 2 * 44 + 16 + 52;
    int px = scr_w - pw - 12, py = work_h() - 12 - ph;
    panel(d, px, py, pw, ph, 8);
    static const char *labels[6] = { "Network", "Airplane mode", "Focus", "Dark mode", "Night light", "Transparency" };
    static const char *glyphs[6] = { "wifi", "airplane", "focus", "moon", "nightlight", "brush" };
    bool on[6] = { false, S.airplane, S.dnd, S.dark, S.nightlight, S.transparency };
    for (int i = 0; i < 6; i++) {
        int tx = px + 20 + (i % 3) * (tile_w + 10), ty = py + 20 + (i / 3) * (tile_h + 30);
        bool disabled = i == 0;
        if (on[i]) fill_round(d, tx, ty, tile_w, tile_h, 6, hov(500 + i) ? T.accent_hover : T.accent, 255);
        else {
            fill_round(d, tx, ty, tile_w, tile_h, 6, hov(500 + i) && !disabled ? T.card_hover : T.card, 255);
            stroke_round(d, tx, ty, tile_w, tile_h, 6, T.card_border, 255);
        }
        draw_glyph(d, glyphs[i], 20, tx + (tile_w - 20) / 2, ty + 14, on[i] ? T.on_accent : (disabled ? T.text3 : T.text));
        const char *l = disabled ? "No network" : labels[i];
        text_draw_center(d, F_SMALL, tx + tile_w / 2, ty + tile_h + 6, l, disabled ? T.text3 : T.text);
        if (!disabled) hits_add(&hl, 500 + i, tx, ty, tile_w, tile_h);
    }
    int sy = py + 20 + 2 * (tile_h + 30) + 6;
    draw_glyph(d, "sun", 20, px + 22, sy + 2, T.text);
    ui_slider(d, px + 52, sy + 12, pw - 76, S.brightness - 30, 70);
    hits_add(&hl, 520, px + 52, sy, pw - 76, 24);
    sy += 44;
    draw_glyph(d, S.volume ? "volume" : "mute", 20, px + 22, sy + 2, T.text);
    ui_slider(d, px + 52, sy + 12, pw - 76, S.volume, 100);
    hits_add(&hl, 521, px + 52, sy, pw - 76, 24);
    int fy = py + ph - 52;
    fill_rect(d, px + 1, fy, pw - 2, 1, T.divider);
    text_draw(d, F_SMALL, px + 20, fy + 18, "No network or sound driver yet", T.text2);
    ui_hover_bg(d, px + pw - 52, fy + 8, 36, 36, 5, hov(530), press_id == 530);
    draw_glyph(d, "gear", 16, px + pw - 42, fy + 18, T.text);
    hits_add(&hl, 530, px + pw - 52, fy + 8, 36, 36);
}

static void slider_set(int id, int x) {
    const hit_t *h = hits_get(&hl, id);
    if (!h) return;
    int v = (x - h->x - 10) * 1000 / MAX(1, h->w - 20);
    v = CLAMP(v, 0, 1000);
    if (id == 520) S.brightness = 30 + v * 70 / 1000;
    else S.volume = v * 100 / 1000;
    window_t *sw = wm_find_app("settings");
    if (sw) wm_invalidate(sw);
    desktop_dirty();
}

/* ------------------------------------------------------------------ notification center */

static const char *month_names[12] = { "January", "February", "March", "April", "May", "June", "July",
                                       "August", "September", "October", "November", "December" };
static const char *day_names[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };

static void draw_notif(surface_t *d) {
    int pw = 360;
    int shown = MIN(nnotif, 3);
    int nh = 56 + (shown ? shown * 80 : 60);
    int ch = 330;
    int px = scr_w - pw - 12;
    int cy = work_h() - 12 - ch;
    int ny = cy - 12 - nh;
    /* notifications card */
    panel(d, px, ny, pw, nh, 8);
    int ov_ny = ny;
    text_draw(d, F_SEMI, px + 20, ny + 18, "Notifications", T.text);
    if (nnotif) {
        const char *ca = "Clear all";
        int bw = text_width(F_SMALL, ca) + 20, bx = px + pw - 20 - bw;
        ui_hover_bg(d, bx, ny + 14, bw, 26, 4, hov(600), press_id == 600);
        text_draw(d, F_SMALL, bx + 10, ny + 19, ca, T.text);
        hits_add(&hl, 600, bx, ny + 14, bw, 26);
    }
    if (!shown) text_draw_center(d, F_BODY, px + pw / 2, ny + 72, "No new notifications", T.text2);
    for (int i = 0; i < shown; i++) {
        notif_t *n = &notifs[i];
        int iy = ny + 52 + i * 80;
        fill_round(d, px + 12, iy, pw - 24, 72, 6, T.card, 255);
        stroke_round(d, px + 12, iy, pw - 24, 72, 6, T.card_border, 255);
        draw_icon(d, n->icon, 16, px + 24, iy + 10);
        text_draw(d, F_SMALL, px + 48, iy + 10, n->app, T.text2);
        char tm[16]; snprintf(tm, sizeof tm, "%d:%02d", n->when.hour, n->when.minute);
        text_draw(d, F_SMALL, px + pw - 28 - text_width(F_SMALL, tm), iy + 10, tm, T.text2);
        text_draw_fit(d, F_SEMI, px + 24, iy + 30, pw - 48, n->title, T.text);
        text_draw_fit(d, F_SMALL, px + 24, iy + 50, pw - 48, n->body, T.text2);
    }
    /* calendar card */
    panel(d, px, cy, pw, ch, 8);
    ov_y = ov_ny; ov_h = cy + ch - ov_ny;   /* the whole column counts as the overlay */
    hits_add(&hl, 98, px, ov_ny, pw, ov_h);
    char title[48];
    snprintf(title, sizeof title, "%s, %s %d", day_names[now.weekday], month_names[now.month - 1], now.day);
    text_draw(d, F_SEMI, px + 20, cy + 16, title, T.text);
    fill_rect(d, px + 1, cy + 46, pw - 2, 1, T.divider);
    char mt[32];
    snprintf(mt, sizeof mt, "%s %d", month_names[now.month - 1], now.year);
    text_draw(d, F_BODY, px + 20, cy + 58, mt, T.text);
    static const char *wd[7] = { "Su", "Mo", "Tu", "We", "Th", "Fr", "Sa" };
    int cw = (pw - 40) / 7;
    for (int i = 0; i < 7; i++) text_draw_center(d, F_SMALL, px + 20 + i * cw + cw / 2, cy + 88, wd[i], T.text2);
    int first = weekday_of(now.year, now.month, 1), days = days_in_month(now.year, now.month);
    for (int dday = 1; dday <= days; dday++) {
        int idx = first + dday - 1;
        int gx = px + 20 + (idx % 7) * cw + cw / 2, gy = cy + 112 + (idx / 7) * 34;
        char b[4]; snprintf(b, sizeof b, "%d", dday);
        if (dday == now.day) {
            fill_circle(d, gx, gy + 9, 15, T.accent, 255);
            text_draw_center(d, F_BODY, gx, gy, b, T.on_accent);
        } else text_draw_center(d, F_BODY, gx, gy, b, T.text);
    }
}

/* ------------------------------------------------------------------ toast */

static void draw_toast(surface_t *d) {
    if (!nnotif || uptime_ms() > toast_until || S.dnd) return;
    notif_t *n = &notifs[0];
    int w = 364, h = 92, x = scr_w - w - 12, y = work_h() - 12 - h;
    if (overlay == OV_QUICK || overlay == OV_NOTIF) return;
    shadow_round(d, x, y + 4, w, h, 8, 22, 55);
    acrylic_round(d, wallblur, x, y, w, h, 8, T.panel_tint, S.transparency ? 225 : 255);
    stroke_round(d, x, y, w, h, 8, T.card_border, 255);
    draw_icon(d, n->icon, 16, x + 16, y + 14);
    text_draw(d, F_SMALL, x + 40, y + 14, n->app, T.text2);
    draw_glyph(d, "close", 16, x + w - 30, y + 12, T.text2);
    text_draw_fit(d, F_SEMI, x + 16, y + 40, w - 32, n->title, T.text);
    text_draw_fit(d, F_SMALL, x + 16, y + 62, w - 32, n->body, T.text2);
    hits_add(&hl, 950, x, y, w, h);
}

/* ------------------------------------------------------------------ Alt+Tab */

static void draw_alttab(surface_t *d) {
    int n = wm_count();
    if (!n) return;
    int tw = 220, th = 140, gap = 16, per = MAX(1, MIN(n, (scr_w - 80) / (tw + gap)));
    int rows = (n + per - 1) / per;
    int pw = per * (tw + gap) + gap, ph = rows * (th + 44 + gap) + gap;
    int px = (scr_w - pw) / 2, py = (work_h() - ph) / 2;
    shadow_round(d, px, py + 6, pw, ph, 12, 30, 90);
    acrylic_round(d, wallblur, px, py, pw, ph, 12, T.panel_tint, S.transparency ? 215 : 255);
    stroke_round(d, px, py, pw, ph, 12, T.card_border, 255);
    for (int i = 0; i < n; i++) {
        window_t *w = wm_mru(i);
        if (!w) continue;
        int cx = px + gap + (i % per) * (tw + gap), cy = py + gap + (i / per) * (th + 44 + gap);
        if (i == alttab_sel) {
            fill_round(d, cx - 6, cy - 6, tw + 12, th + 44 + 12, 10, T.overlay, T.hover_alpha);
            stroke_round(d, cx - 6, cy - 6, tw + 12, th + 44 + 12, 10, T.accent, 255);
            stroke_round(d, cx - 5, cy - 5, tw + 10, th + 44 + 10, 9, T.accent, 255);
        }
        draw_icon(d, w->icon, 16, cx + 4, cy + 6);
        text_draw_fit(d, F_SMALL, cx + 28, cy + 6, tw - 32, w->title, T.text);
        int aw = tw, ah = (int)((int64_t)w->h * tw / MAX(1, w->w));
        if (ah > th) { ah = th; aw = (int)((int64_t)w->w * th / MAX(1, w->h)); }
        int ax = cx + (tw - aw) / 2, ay = cy + 32 + (th - ah) / 2;
        surface_t src;
        surface_view(&src, w->surf, 0, 0, w->w, w->h);
        blit_scaled(d, &src, ax, ay, aw, ah);
        stroke_round(d, ax, ay, aw, ah, 4, T.card_border, 255);
    }
}

/* ------------------------------------------------------------------ snap layouts flyout */

static const uint8_t layouts[4][4][4] = {           /* x, y, w, h in twelfths */
    { { 0, 0, 6, 12 }, { 6, 0, 6, 12 } },
    { { 0, 0, 8, 12 }, { 8, 0, 4, 12 } },
    { { 0, 0, 4, 12 }, { 4, 0, 4, 12 }, { 8, 0, 4, 12 } },
    { { 0, 0, 6, 6 }, { 6, 0, 6, 6 }, { 0, 6, 6, 6 }, { 6, 6, 6, 6 } },
};
static const int layout_zones[4] = { 2, 2, 3, 4 };

static void draw_flyout(surface_t *d) {
    int pw = 300, ph = 96;
    panel(d, fly_x, fly_y, pw, ph, 8);
    for (int l = 0; l < 4; l++) {
        int lx = fly_x + 14 + l * 70, ly = fly_y + 16, lw = 62, lh = 64;
        for (int z = 0; z < layout_zones[l]; z++) {
            const uint8_t *r = layouts[l][z];
            int zx = lx + r[0] * lw / 12 + 2, zy = ly + r[1] * lh / 12 + 2;
            int zw = r[2] * lw / 12 - 4, zh = r[3] * lh / 12 - 4;
            int id = 800 + l * 10 + z;
            fill_round(d, zx, zy, zw, zh, 4, hov(id) ? T.accent : T.card, 255);
            stroke_round(d, zx, zy, zw, zh, 4, hov(id) ? T.accent : T.card_border, 255);
            hits_add(&hl, id, zx, zy, zw, zh);
        }
    }
}

static void apply_layout(int id) {
    int l = (id - 800) / 10, z = (id - 800) % 10;
    window_t *w = flyout_win;
    close_overlay();
    if (!w || l > 3 || z >= layout_zones[l]) return;
    const uint8_t *r = layouts[l][z];
    int H = work_h();
    wm_snap_rect(w, r[0] * scr_w / 12, r[1] * H / 12, r[2] * scr_w / 12, r[3] * H / 12);
}

/* ------------------------------------------------------------------ context menu */

static void draw_context(surface_t *d) {
    const char *items[3] = { "Personalize", S.dark ? "Switch to light theme" : "Switch to dark theme", "About AuroraOS" };
    const char *gl[3] = { "brush", S.dark ? "sun" : "moon", "info" };
    int pw = 240, ph = 3 * 36 + 12;
    int x = MIN(cm_x, scr_w - pw - 4), y = MIN(cm_y, work_h() - ph - 4);
    shadow_round(d, x, y + 4, pw, ph, 8, 16, 70);
    fill_round(d, x, y, pw, ph, 8, T.card, 255);
    stroke_round(d, x, y, pw, ph, 8, T.card_border, 255);
    hits_add(&hl, 98, x, y, pw, ph);
    ov_x = x; ov_y = y; ov_w = pw; ov_h = ph;
    for (int i = 0; i < 3; i++) {
        int iy = y + 6 + i * 36;
        ui_hover_bg(d, x + 4, iy, pw - 8, 34, 4, hov(700 + i), press_id == 700 + i);
        draw_glyph(d, gl[i], 16, x + 14, iy + 9, T.text);
        text_draw(d, F_BODY, x + 42, iy + 9, items[i], T.text);
        hits_add(&hl, 700 + i, x + 4, iy, pw - 8, 34);
    }
}

/* ------------------------------------------------------------------ desktop icons */

static const struct { const char *label, *icon, *app; } desk_icons[] = {
    { "This PC", "pc", "files" }, { "Trash", "trash", "trash" }, { "Welcome", "info", "about" },
};
#define NDESK 3

void draw_desktop_icons(surface_t *d) {
    hits_clear(&dhl);
    for (int i = 0; i < NDESK; i++) {
        int x = 8, y = 8 + i * 92, w = 84, h = 86;
        if (desk_sel == i) {
            fill_round(d, x, y, w, h, 4, rgb(255, 255, 255), 50);
            stroke_round(d, x, y, w, h, 4, rgb(255, 255, 255), 90);
        }
        draw_icon(d, desk_icons[i].icon, 48, x + (w - 48) / 2, y + 6);
        int tw = text_width(F_SMALL, desk_icons[i].label);
        text_draw(d, F_SMALL, x + (w - tw) / 2 + 1, y + 61, desk_icons[i].label, rgb(0, 0, 0));
        text_draw(d, F_SMALL, x + (w - tw) / 2, y + 60, desk_icons[i].label, rgb(255, 255, 255));
        hits_add(&dhl, 1 + i, x, y, w, h);
    }
}

bool desktop_icons_mouse(event_t *ev) {
    if (ev->type == EV_MOUSE_DOWN) {
        int id = hits_at(&dhl, ev->x, ev->y);
        if (ev->button == BTN_RIGHT) {
            close_overlay();
            overlay = OV_CONTEXT; cm_x = ev->x; cm_y = ev->y;
            kprintf("DESKTOP: context menu\n");
            desktop_dirty();
            return true;
        }
        if (id) {
            uint64_t t = uptime_ms();
            if (desk_click_idx == id - 1 && t - desk_click_ms < 500) { app_launch(desk_icons[id - 1].app); desk_click_idx = -1; }
            else { desk_click_idx = id - 1; desk_click_ms = t; }
            desk_sel = id - 1;
        } else desk_sel = -1;
        desktop_dirty();
        return true;
    }
    return false;
}

/* ------------------------------------------------------------------ full-screen states */

static void draw_lock(surface_t *d) {
    blit(d, wall, 0, 0, scr_w, scr_h, 0, 0);
    blend_rect(d, 0, 0, scr_w, scr_h, 0, S.dark ? 70 : 50);
    char tb[16], db[48];
    fmt_time(tb, sizeof tb);
    snprintf(db, sizeof db, "%s, %s %d", day_names[now.weekday], month_names[now.month - 1], now.day);
    int y = scr_h / 7;
    text_draw_center(d, F_CLOCK, scr_w / 2, y, tb, rgb(255, 255, 255));
    text_draw_center(d, F_DATE, scr_w / 2, y + font_height(F_CLOCK) + 4, db, rgb(255, 255, 255));
    const char *hint = "Press Enter or click to sign in";
    text_draw_center(d, F_BODY, scr_w / 2, scr_h - 64, hint, rgb(0xE8, 0xEC, 0xF2));
    draw_glyph(d, "globe", 20, scr_w - 44, scr_h - 44, rgb(255, 255, 255));
}

static void draw_signin(surface_t *d) {
    blit(d, wallblur, 0, 0, scr_w, scr_h, 0, 0);
    blend_rect(d, 0, 0, scr_w, scr_h, 0, S.dark ? 80 : 60);
    int cy = scr_h * 30 / 100;
    draw_image(d, "avatar/96", scr_w / 2 - 48, cy);
    text_draw_center(d, F_TITLE, scr_w / 2, cy + 112, "User", rgb(255, 255, 255));
    int bw = 200, bx = (scr_w - bw) / 2, by = cy + 166;
    fill_round(d, bx, by, bw, 40, 6, hov(900) ? T.accent_hover : T.accent, 255);
    text_draw_center(d, F_SEMI, scr_w / 2, by + 11, "Sign in", rgb(255, 255, 255));
    hits_add(&hl, 900, bx, by, bw, 40);
    text_draw_center(d, F_SMALL, scr_w / 2, by + 56, "This account has no password yet.", rgb(0xE0, 0xE6, 0xEE));
    int px = scr_w - 56, py = scr_h - 56;
    fill_round(d, px, py, 40, 40, 6, rgb(255, 255, 255), hov(901) || power_menu ? 50 : 0);
    draw_glyph(d, "power", 20, px + 10, py + 10, rgb(255, 255, 255));
    hits_add(&hl, 901, px, py, 40, 40);
    if (power_menu) {
        static const char *lbl[2] = { "Restart", "Shut down" };
        static const char *gl[2] = { "restart", "power" };
        int pw = 170, ph = 2 * 36 + 12, mx = scr_w - 16 - pw, my = py - 8 - ph;
        fill_round(d, mx, my, pw, ph, 8, T.card, 255);
        stroke_round(d, mx, my, pw, ph, 8, T.card_border, 255);
        for (int i = 0; i < 2; i++) {
            int iy = my + 6 + i * 36;
            ui_hover_bg(d, mx + 4, iy, pw - 8, 34, 4, hov(910 + i), false);
            draw_glyph(d, gl[i], 16, mx + 16, iy + 9, T.text);
            text_draw(d, F_BODY, mx + 44, iy + 9, lbl[i], T.text);
            hits_add(&hl, 910 + i, mx + 4, iy, pw - 8, 34);
        }
    }
}

bool shell_fullscreen(surface_t *d) {
    if (state == SCR_DESKTOP) return false;
    hits_clear(&hl);
    clip_reset(d);
    if (state == SCR_LOCK) draw_lock(d);
    else if (state == SCR_SIGNIN) draw_signin(d);
    else {
        fill_rect(d, 0, 0, scr_w, scr_h, 0);
        text_draw_center(d, F_SUBTITLE, scr_w / 2, scr_h / 2 - 12, "It is now safe to turn off your computer.", rgb(0xD0, 0xD6, 0xE0));
    }
    return true;
}

static void sign_in(void) {
    state = SCR_DESKTOP;
    power_menu = false;
    kprintf("DESKTOP: signed in\n");
    if (!welcomed) {
        welcomed = true;
        notify("start", "AuroraOS", "Welcome to AuroraOS", "Press the Start button or the Windows key to begin.");
    }
    desktop_dirty();
}

/* ------------------------------------------------------------------ frame */

void shell_draw(surface_t *d) {
    hits_clear(&hl);
    ov_w = ov_h = 0;
    draw_taskbar(d);
    switch (overlay) {
    case OV_START: draw_start(d); break;
    case OV_QUICK: draw_quick(d); break;
    case OV_NOTIF: draw_notif(d); break;
    case OV_CONTEXT: draw_context(d); break;
    case OV_FLYOUT: draw_flyout(d); break;
    }
    draw_toast(d);
    if (alttab) draw_alttab(d);
    clip_reset(d);
}

void shell_init(void) {
    rtc_read_local(&now);
    last_rtc_ms = uptime_ms();
    state = SCR_LOCK;
    kprintf("DESKTOP: lock screen\n");
}

void shell_tick(void) {
    uint64_t t = uptime_ms();
    if (t - last_rtc_ms >= 1000) {
        int old_min = now.minute;
        rtc_read_local(&now);
        last_rtc_ms = t;
        if (now.minute != old_min) desktop_dirty();
    }
    static bool toast_was;
    bool toast_now = nnotif && t <= toast_until && !S.dnd;
    if (toast_now != toast_was) { toast_was = toast_now; desktop_dirty(); }
    /* hovering the maximise button opens the snap layouts */
    if (state == SCR_DESKTOP && overlay == OV_NONE && !alttab) {
        for (int i = 0; i < wm_count(); i++) {
            window_t *w = wm_at(i);
            if (w->hover_btn == 2 && !w->minimized && t - w->hover_btn_since > 700) {
                shell_open_snap_flyout(w, w->x + w->w - 2 * 46 - 150 + 23, w->y + TITLE_H + 2);
                break;
            }
        }
    }
    if (overlay == OV_FLYOUT && flyout_win) {
        window_t *w = flyout_win;
        bool near_fly = mouse_x >= fly_x - 20 && mouse_x < fly_x + 320 && mouse_y >= fly_y - 40 && mouse_y < fly_y + 116;
        bool near_btn = mouse_x >= w->x + w->w - 140 && mouse_x < w->x + w->w && mouse_y >= w->y && mouse_y < w->y + TITLE_H;
        if (!near_fly && !near_btn) { close_overlay(); w->hover_btn = 0; w->hover_btn_since = t; }
    }
}

/* ------------------------------------------------------------------ input */

static void activate(int id) {
    if (id == 100) { if (overlay == OV_START) close_overlay(); else open_overlay(OV_START); return; }
    if (id == 101) { open_overlay(OV_START); return; }
    if (id >= 110 && id < 110 + nslots) {
        slot_t *s = &slots[id - 110];
        close_overlay();
        window_t *w = wm_find_app(s->app);
        if (!w) app_launch(s->app);
        else if (w == wm_active()) wm_minimize(w);
        else wm_focus(w);
        return;
    }
    if (id == 150) { if (overlay == OV_QUICK) close_overlay(); else open_overlay(OV_QUICK); return; }
    if (id == 151) { if (overlay == OV_NOTIF) close_overlay(); else open_overlay(OV_NOTIF); return; }
    if (id == 152) { close_overlay(); wm_show_desktop(); return; }
    if (id == 201) { start_view = !start_view; desktop_dirty(); return; }
    if (id >= 210 && id < 210 + app_count) { close_overlay(); app_launch(apps[id - 210].id); return; }
    if (id >= 260 && id < 264) { int i = id - 260; close_overlay(); if (i < recent_count) app_launch(recents[i].app); return; }
    if (id == 280) { power_menu = !power_menu; desktop_dirty(); return; }
    if (id == 281) { close_overlay(); app_launch("settings"); return; }
    if (id >= 300 && id < 316) { launch_result(id - 300); return; }
    if (id == 400) { do_action(ACT_LOCK); return; }
    if (id == 401) { do_action(ACT_RESTART); return; }
    if (id == 402) { do_action(ACT_OFF); return; }
    if (id >= 500 && id < 506) {
        switch (id - 500) {
        case 1: S.airplane = !S.airplane; break;
        case 2: S.dnd = !S.dnd; if (S.dnd) toast_until = 0; break;
        case 3: S.dark = !S.dark; theme_apply(); break;
        case 4: S.nightlight = !S.nightlight; break;
        case 5: S.transparency = !S.transparency; break;
        }
        window_t *sw = wm_find_app("settings");
        if (sw) wm_invalidate(sw);
        desktop_dirty();
        return;
    }
    if (id == 530) { close_overlay(); app_launch("settings"); return; }
    if (id == 600) { nnotif = 0; unread = 0; toast_until = 0; desktop_dirty(); return; }
    if (id == 700) { close_overlay(); app_launch("settings"); return; }
    if (id == 701) { close_overlay(); S.dark = !S.dark; theme_apply(); return; }
    if (id == 702) { close_overlay(); app_launch("about"); return; }
    if (id >= 800 && id < 840) { apply_layout(id); return; }
    if (id == 900) { sign_in(); return; }
    if (id == 901) { power_menu = !power_menu; desktop_dirty(); return; }
    if (id == 910) { vfs_flush(); reboot(); return; }
    if (id == 911) { do_action(ACT_OFF); return; }
    if (id == 950) { open_overlay(OV_NOTIF); return; }
}

bool shell_mouse(event_t *ev) {
    int x = ev->x, y = ev->y;
    if (alttab) return true;
    if (state == SCR_LOCK) {
        if (ev->type == EV_MOUSE_DOWN) { state = SCR_SIGNIN; kprintf("DESKTOP: sign-in screen\n"); desktop_dirty(); }
        return true;
    }
    if (state == SCR_OFF) return true;

    if (ev->type == EV_MOUSE_MOVE) {
        if (slider_drag) { slider_set(slider_drag, x); return true; }
        int h = hits_at(&hl, x, y);
        if (h != hover_id) { hover_id = h; desktop_dirty(); }
        return h != 0;
    }
    if (ev->type == EV_MOUSE_DOWN) {
        int h = hits_at(&hl, x, y);
        bool in_overlay = overlay != OV_NONE && ov_w && x >= ov_x && x < ov_x + ov_w && y >= ov_y && y < ov_y + ov_h;
        bool on_toggle = (overlay == OV_START && (h == 100 || h == 101)) || (overlay == OV_QUICK && h == 150) || (overlay == OV_NOTIF && h == 151);
        if (state == SCR_SIGNIN) { press_id = h; if (!h && power_menu) { power_menu = false; desktop_dirty(); } return true; }
        if (power_menu && h != 280 && !(h >= 400 && h < 403) && h != 97) { power_menu = false; desktop_dirty(); }
        if (overlay != OV_NONE && !in_overlay && !on_toggle && !(h >= 99 && h < 160 && overlay != OV_FLYOUT)) {
            close_overlay();
            if (h < 99 || h >= 160) return h != 0;     /* click on a window or the desktop just closes the menu */
        }
        if (ev->button != BTN_LEFT) return h != 0;
        press_id = h;
        if (h == 520 || h == 521) { slider_drag = h; slider_set(h, x); }
        if (h) desktop_dirty();
        return h != 0;
    }
    if (ev->type == EV_MOUSE_UP) {
        int h = hits_at(&hl, x, y);
        int p = press_id;
        press_id = 0;
        if (slider_drag) { slider_drag = 0; return true; }
        if (p && p == h) { activate(h); desktop_dirty(); return true; }
        if (p) desktop_dirty();
        return h != 0;
    }
    return false;
}

static void start_key(event_t *ev) {
    if (ev->key == KEY_BACKSPACE) {
        size_t l = strlen(search);
        if (l) search[l - 1] = 0;
    } else if (ev->key == KEY_ENTER) {
        if (search[0]) { launch_result(search_sel); return; }
    } else if (ev->key == KEY_DOWN && nresults) {
        search_sel = (search_sel + 1) % nresults;
    } else if (ev->key == KEY_UP && nresults) {
        search_sel = (search_sel + nresults - 1) % nresults;
    } else if (ev->ch && !(ev->mods & (MOD_CTRL | MOD_ALT | MOD_SUPER))) {
        size_t l = strlen(search);
        if (l + 1 < sizeof search) { search[l] = (char)ev->ch; search[l + 1] = 0; }
        search_sel = 0;
    } else return;
    run_search();
    desktop_dirty();
}

bool shell_key(event_t *ev) {
    bool down = ev->type == EV_KEY_DOWN;
    if (state == SCR_LOCK) {
        if (down && ev->key != KEY_SHIFT && ev->key != KEY_CTRL && ev->key != KEY_ALT) {
            state = SCR_SIGNIN; kprintf("DESKTOP: sign-in screen\n"); desktop_dirty();
        }
        return true;
    }
    if (state == SCR_SIGNIN) {
        if (down && ev->key == KEY_ENTER) sign_in();
        else if (down && ev->key == KEY_ESC) { state = SCR_LOCK; power_menu = false; kprintf("DESKTOP: lock screen\n"); desktop_dirty(); }
        return true;
    }
    if (state == SCR_OFF) return true;

    if (ev->key == KEY_SUPER) {
        if (down) super_pending = true;
        else if (super_pending) {
            super_pending = false;
            if (overlay == OV_START) close_overlay(); else open_overlay(OV_START);
        }
        return true;
    }
    if (down && (ev->mods & MOD_SUPER)) {
        super_pending = false;
        window_t *a = wm_active();
        switch (ev->key) {
        case 'e': close_overlay(); app_launch("files"); return true;
        case 'd': close_overlay(); wm_show_desktop(); return true;
        case 'l': lock_now(); return true;
        case 'a': if (overlay == OV_QUICK) close_overlay(); else open_overlay(OV_QUICK); return true;
        case 'n': if (overlay == OV_NOTIF) close_overlay(); else open_overlay(OV_NOTIF); return true;
        case 'i': close_overlay(); app_launch("settings"); return true;
        case 's': open_overlay(OV_START); return true;
        case 'z':
            if (a) shell_open_snap_flyout(a, a->x + a->w - 2 * 46 - 150 + 23, a->y + TITLE_H + 2);
            return true;
        case KEY_LEFT: case KEY_RIGHT: case KEY_UP: case KEY_DOWN:
            close_overlay();
            if (a) wm_snap_dir(a, ev->key);
            return true;
        }
        return true;
    }
    if (ev->key == KEY_TAB && down && (ev->mods & MOD_ALT)) {
        int n = wm_count();
        if (!n) return true;
        if (!alttab) { close_overlay(); alttab = true; alttab_sel = n > 1 ? 1 : 0; kprintf("DESKTOP: alt-tab open\n"); }
        else alttab_sel = (ev->mods & MOD_SHIFT) ? (alttab_sel + n - 1) % n : (alttab_sel + 1) % n;
        desktop_dirty();
        return true;
    }
    if (ev->key == KEY_ALT && !down && alttab) {
        alttab = false;
        window_t *w = wm_mru(alttab_sel);
        if (w) { wm_focus(w); kprintf("DESKTOP: alt-tab switched to app=%s\n", w->app_id); }
        desktop_dirty();
        return true;
    }
    if (down && ev->key == KEY_ESC) {
        if (alttab) { alttab = false; desktop_dirty(); return true; }
        if (overlay != OV_NONE || power_menu) { close_overlay(); return true; }
        return false;
    }
    if (down && ev->key == KEY_ESC + 0 && (ev->mods & MOD_CTRL)) { open_overlay(OV_START); return true; }
    if (overlay == OV_START && down) { start_key(ev); return true; }
    if (overlay != OV_NONE && down && ev->key != KEY_SHIFT && ev->key != KEY_CTRL && ev->key != KEY_ALT) return true;
    return false;
}

void app_power(int action) {
    do_action(action == 0 ? ACT_LOCK : action == 1 ? ACT_RESTART : ACT_OFF);
}

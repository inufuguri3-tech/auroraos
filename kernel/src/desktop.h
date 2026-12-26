/* AuroraOS desktop - shared declarations for the window system, shell and apps */
#pragma once
#include "kernel.h"

#define TITLE_H   32
#define TASKBAR_H 48
#define WIN_R     8

/* ---- theme and user settings ---- */
typedef struct {
    bool dark;
    uint32_t accent, accent_hover, on_accent;
    uint32_t text, text2, text3;
    uint32_t win_bg, win_border, win_inactive_text;
    uint32_t card, card_hover, card_border;
    uint32_t divider, panel_tint, taskbar_tint, overlay, danger;
    uint8_t panel_alpha, taskbar_alpha, hover_alpha;
} theme_t;

typedef struct {
    bool dark;
    int accent;           /* index into accent_colors */
    bool transparency;
    bool nightlight;
    int brightness;       /* 30..100 */
    int volume;           /* 0..100 */
    bool dnd;             /* focus / do not disturb */
    bool airplane;
} settings_t;

extern theme_t T;
extern settings_t S;
extern const uint32_t accent_colors[6];
extern const char *accent_names[6];
void theme_apply(void);           /* recomputes colours and reloads the wallpaper */

/* ---- hit rectangles for clickable things ---- */
typedef struct { int id; int x, y, w, h; } hit_t;
#define MAX_HITS 96
typedef struct { hit_t h[MAX_HITS]; int n; } hitlist_t;
void hits_clear(hitlist_t *l);
void hits_add(hitlist_t *l, int id, int x, int y, int w, int h);
int hits_at(const hitlist_t *l, int x, int y);       /* topmost id or 0 */
const hit_t *hits_get(const hitlist_t *l, int id);

/* ---- windows ---- */
typedef struct window window_t;
struct window {
    int id;
    char app_id[24], title[64], icon[24];
    int x, y, w, h, minw, minh;
    bool minimized, maximized;
    int snapped;                        /* 1 while snapped to a zone */
    int rx, ry, rw, rh;                 /* geometry to restore to */
    surface_t *surf;                    /* screen-sized backing store */
    bool dirty;
    hitlist_t hits;                     /* client-area hits, client coordinates */
    int hover_hit, press_hit;
    int hover_btn;                      /* 1 minimise, 2 maximise, 3 close */
    uint64_t hover_btn_since;
    void (*paint)(window_t *w, surface_t *client);
    void (*click)(window_t *w, int hit, int lx, int ly);
    void (*mouse)(window_t *w, const event_t *ev, int lx, int ly);
    void (*key)(window_t *w, const event_t *ev);
    void (*closed)(window_t *w);
    void *state;
};

extern int scr_w, scr_h, mouse_x, mouse_y;
extern surface_t *backbuf, *wall, *wallblur;
void desktop_dirty(void);

window_t *wm_open(const char *app_id, const char *title, const char *icon, int w, int h);
void wm_close(window_t *w);
void wm_focus(window_t *w);
void wm_minimize(window_t *w);
void wm_restore(window_t *w);
void wm_toggle_max(window_t *w);
void wm_snap_rect(window_t *w, int x, int y, int ww, int hh);
void wm_snap_dir(window_t *w, int dir);     /* KEY_LEFT / KEY_RIGHT / KEY_UP / KEY_DOWN */
window_t *wm_active(void);
window_t *wm_find_app(const char *app_id);
int wm_count(void);
window_t *wm_at(int i);                     /* z-order, 0 = bottom */
window_t *wm_mru(int i);                    /* most recently used order, 0 = active */
void wm_invalidate(window_t *w);
void wm_draw(surface_t *dst);
bool wm_mouse(event_t *ev);
bool wm_key(event_t *ev);
void wm_show_desktop(void);
void wm_paint_window(window_t *w);
int work_h(void);                           /* screen height minus the taskbar */

/* ---- shell (shell.c) ---- */
void shell_init(void);
void shell_draw(surface_t *dst);
bool shell_mouse(event_t *ev);
bool shell_key(event_t *ev);
void shell_tick(void);
void notify(const char *icon, const char *app, const char *title, const char *body);
void shell_open_snap_flyout(window_t *w, int x, int y);
bool shell_overlay_open(void);
void draw_desktop_icons(surface_t *dst);
bool desktop_icons_mouse(event_t *ev);

/* ---- drawing helpers shared by shell and apps ---- */
void ui_hover_bg(surface_t *s, int x, int y, int w, int h, int r, bool hover, bool press);
void ui_toggle(surface_t *s, int x, int y, bool on);
void ui_slider(surface_t *s, int x, int y, int w, int value, int maxv);
void ui_button(surface_t *s, int x, int y, int w, int h, const char *label, bool primary, bool hover);

/* ---- apps (apps.c) ---- */
typedef struct {
    const char *id, *name, *icon, *keywords;
    bool pinned;
    void (*launch)(void);
} app_t;
extern const app_t apps[];
extern const int app_count;
const app_t *app_get(const char *id);
void app_launch(const char *id);
typedef struct { const char *app; uint64_t when; } recent_t;
extern recent_t recents[6];
extern int recent_count;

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
    int tz_min;           /* time-zone offset from UTC in minutes */
    uint32_t installed;   /* bit mask of optional apps added from the Store */
    bool clock24;
    char wallpaper[96];   /* path of a picture used as the wallpaper, or empty */
    int reserved[8];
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
    void (*tick)(window_t *w);          /* called about every 10 ms, for clocks and animations */
    void *state;
    uint64_t last_click_ms;             /* for double-click detection in apps */
    int last_click_hit;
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
    bool optional;                 /* installed from the Store */
    const char *desc;
} app_t;
extern const app_t apps[];
extern const int app_count;
const app_t *app_get(const char *id);
void app_launch(const char *id);
typedef struct { const char *app; uint64_t when; } recent_t;
extern recent_t recents[6];
extern int recent_count;

/* ---- file system in memory (vfs.c) ---- */
typedef struct vnode vnode_t;
struct vnode {
    char name[64];
    bool dir, rom;               /* rom: contents point into assets.bin */
    char rom_name[40];
    uint8_t *data;
    uint32_t size;
    datetime_t mtime;
    vnode_t *parent, *child, *next;
};
void vfs_init(void);
void vfs_tick(void);
void vfs_flush(void);                       /* saves now if anything changed */
bool vfs_save(void);
void vfs_touch(void);
bool vfs_persistent(void);
uint64_t vfs_capacity(void);
uint64_t vfs_used_bytes(vnode_t *n);
vnode_t *vfs_root(void);
vnode_t *vfs_lookup(const char *path, vnode_t *cwd);
vnode_t *vfs_child(vnode_t *dir, const char *name);
vnode_t *vfs_create(vnode_t *dir, const char *name, bool isdir);
bool vfs_write(vnode_t *f, const void *data, uint32_t size);
void vfs_delete(vnode_t *n);
bool vfs_move(vnode_t *n, vnode_t *dir, const char *newname);
bool vfs_trash(vnode_t *n);
bool vfs_is_inside(vnode_t *n, vnode_t *dir);
void vfs_path(vnode_t *n, char *buf, size_t len);
const char *vfs_ext(const char *name);
int vfs_count(vnode_t *dir);
void open_path(vnode_t *n);

/* ---- app entry points used across apps ---- */
void files_open_at(vnode_t *dir);
void notes_open(vnode_t *f);
void photos_open(vnode_t *f);
void media_open(vnode_t *f);
void browser_open(const char *url);
bool app_installed(const char *id);
void app_set_installed(const char *id, bool on);

/* ---- small UI toolkit (ui.c) ---- */
typedef struct { char buf[256]; int len, cur; bool all; } textfield_t;   /* all: whole text selected */
void tf_set(textfield_t *t, const char *s);
bool tf_key(textfield_t *t, const event_t *ev);      /* true if the text or caret changed */
void tf_draw(surface_t *s, textfield_t *t, int font, int x, int y, int w, int h, bool focused, const char *placeholder);
void ui_scrollbar(surface_t *s, int x, int y, int h, int content, int view, int offset);
int text_draw_mono(surface_t *s, int font, int x, int y, const char *t, int n, uint32_t color);
int mono_cell(int font);
void ui_icon_button(surface_t *s, int x, int y, int w, int h, const char *glyph, bool hover, bool press, bool enabled);
const char *file_icon(vnode_t *n);
void fmt_size(char *b, size_t n, uint64_t bytes);

/* ---- sound (ac97.c, synth.c) ---- */
bool audio_init(void);
bool audio_present(void);
void audio_pump(void);                       /* refills the playback buffers */
typedef int (*audio_source_t)(int16_t *stereo, int frames);   /* returns frames written, 0 = end */
void audio_play(audio_source_t src);
void audio_stop(void);
bool audio_playing(void);
uint32_t audio_rate(void);
typedef struct tune tune_t;
tune_t *tune_parse(const char *text, uint32_t len);
void tune_free(tune_t *t);
void tune_start(tune_t *t);
void tune_seek(tune_t *t, uint32_t ms);
int tune_render(int16_t *stereo, int frames);
uint32_t tune_length_ms(tune_t *t);
uint32_t tune_position_ms(void);
int tune_level(void);                        /* 0..100, for the visualizer */
const char *tune_title(tune_t *t);

/* ---- extra events ---- */
void desktop_beep(void);

/* ---- misc shared helpers ---- */
extern char *clipboard;                      /* kmalloc'd text or 0 */
void clipboard_set(const char *t, int len);
void set_wallpaper_path(const char *path);   /* "" = the built-in aurora wallpaper */
bool is_double_click(window_t *w, int hit);
void app_power(int action);                  /* 0 lock, 1 restart, 2 shut down */

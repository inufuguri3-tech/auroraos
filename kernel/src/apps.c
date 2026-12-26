/* AuroraOS desktop - app registry, Settings, About, and placeholder apps */
#include "desktop.h"

static void launch_files(void);
static void launch_settings(void);
static void launch_about(void);
static void launch_placeholder(void);

const app_t apps[] = {
    { "files", "Files", "files", "explorer folder documents disk this pc", true, launch_files },
    { "browser", "Browser", "browser", "web internet", true, launch_placeholder },
    { "notes", "Notes", "notes", "text editor write notepad", true, launch_placeholder },
    { "terminal", "Terminal", "terminal", "command shell console prompt", true, launch_placeholder },
    { "calculator", "Calculator", "calculator", "math numbers", false, launch_placeholder },
    { "photos", "Photos", "photos", "image viewer pictures", false, launch_placeholder },
    { "media", "Media Player", "media", "music video audio player", false, launch_placeholder },
    { "settings", "Settings", "settings", "control panel preferences theme", true, launch_settings },
    { "store", "Store", "store", "apps download install", false, launch_placeholder },
    { "about", "About AuroraOS", "info", "version welcome system", false, launch_about },
    { "trash", "Trash", "trash", "recycle deleted", false, launch_placeholder },
};
const int app_count = (int)(sizeof apps / sizeof apps[0]);

recent_t recents[6];
int recent_count;

const app_t *app_get(const char *id) {
    for (int i = 0; i < app_count; i++) if (!strcmp(apps[i].id, id)) return &apps[i];
    return 0;
}

static const char *pending_id;

void app_launch(const char *id) {
    const app_t *a = app_get(id);
    if (!a) return;
    window_t *w = wm_find_app(id);
    if (w) { wm_focus(w); if (w->maximized || w->snapped) {} return; }
    /* move to the front of the recent list */
    int i = 0;
    while (i < recent_count && strcmp(recents[i].app, id)) i++;
    if (i == recent_count && recent_count < 6) recent_count++;
    if (i >= recent_count) i = recent_count - 1;
    for (; i > 0; i--) recents[i] = recents[i - 1];
    recents[0].app = a->id;
    recents[0].when = uptime_ms();
    pending_id = id;
    a->launch();
}

/* ------------------------------------------------------------------ placeholders */

static void paint_placeholder(window_t *w, surface_t *c) {
    const app_t *a = app_get(w->app_id);
    fill_rect(c, 0, 0, c->w, c->h, T.win_bg);
    int cx = c->w / 2, cy = c->h / 2 - 70;
    draw_icon(c, a ? a->icon : "info", 48, cx - 24, cy);
    text_draw_center(c, F_SUBTITLE, cx, cy + 64, a ? a->name : w->title, T.text);
    const char *msg = !strcmp(w->app_id, "trash") ? "Trash is empty." : "This app is coming in the next stage of AuroraOS.";
    text_draw_center(c, F_BODY, cx, cy + 100, msg, T.text2);
    if (strcmp(w->app_id, "trash")) {
        int bw = 140, bx = cx - bw / 2, by = cy + 136;
        ui_button(c, bx, by, bw, 32, "OK", true, w->hover_hit == 1);
        hits_add(&w->hits, 1, bx, by, bw, 32);
    }
}

static void click_placeholder(window_t *w, int hit, int lx, int ly) {
    (void)lx; (void)ly;
    if (hit == 1) wm_close(w);
}

static void launch_placeholder(void) {
    const app_t *a = app_get(pending_id);
    window_t *w = wm_open(a->id, a->name, a->icon, 760, 500);
    if (!w) return;
    w->paint = paint_placeholder;
    w->click = click_placeholder;
}

/* ------------------------------------------------------------------ Files (stage c: drives overview) */

static void paint_files(window_t *w, surface_t *c) {
    fill_rect(c, 0, 0, c->w, c->h, T.win_bg);
    /* navigation pane */
    int nw = 200;
    fill_rect(c, nw, 0, 1, c->h, T.divider);
    static const char *nav[4] = { "Home", "Desktop", "Documents", "This PC" };
    static const char *nic[4] = { "files", "pc", "notes", "pc" };
    for (int i = 0; i < 4; i++) {
        int y = 12 + i * 36;
        if (i == 3) fill_round(c, 8, y, nw - 16, 32, 4, T.overlay, T.hover_alpha + 4);
        draw_icon(c, nic[i], 16, 20, y + 8);
        text_draw(c, F_BODY, 46, y + 8, nav[i], T.text);
    }
    int x = nw + 24;
    text_draw(c, F_SUBTITLE, x, 16, "This PC", T.text);
    text_draw(c, F_SEMI, x, 60, "Devices and drives", T.text);
    char buf[96];
    int y = 92;
    if (!disk_count) {
        text_draw(c, F_BODY, x, y, "No drives found.", T.text2);
    }
    for (int i = 0; i < disk_count && i < 6; i++) {
        disk_t *d = &disks[i];
        int cw = MIN(360, c->w - x - 24);
        fill_round(c, x, y, cw, 64, 6, T.card, 255);
        stroke_round(c, x, y, cw, 64, 6, T.card_border, 255);
        draw_icon(c, "pc", 32, x + 14, y + 16);
        text_draw_fit(c, F_BODY, x + 60, y + 12, cw - 72, d->model[0] ? d->model : d->name, T.text);
        uint64_t mib = d->sectors / 2048;
        if (mib >= 1024) snprintf(buf, sizeof buf, "%s  -  %lu.%lu GB", d->name, mib / 1024, (mib % 1024) * 10 / 1024);
        else snprintf(buf, sizeof buf, "%s  -  %lu MB", d->name, mib);
        text_draw(c, F_SMALL, x + 60, y + 36, buf, T.text2);
        y += 76;
    }
    text_draw_fit(c, F_SMALL, x, c->h - 28, c->w - x - 16, "Browsing files on the drive arrives with the file system driver in the next stage.", T.text3);
    (void)w;
}

static void launch_files(void) {
    window_t *w = wm_open("files", "Files", "files", 860, 540);
    if (!w) return;
    w->paint = paint_files;
}

/* ------------------------------------------------------------------ Settings */

typedef struct { int page; int drag; } settings_state_t;

enum { H_NAV = 1, H_LIGHT = 10, H_DARK = 11, H_ACCENT = 20, H_TRANSP = 30, H_NIGHT = 31, H_DND = 32,
       H_BRIGHT = 40, H_VOLUME = 41 };

static void row(surface_t *c, int x, int y, int w, const char *glyph, const char *title, const char *sub) {
    fill_round(c, x, y, w, 64, 6, T.card, 255);
    stroke_round(c, x, y, w, 64, 6, T.card_border, 255);
    draw_glyph(c, glyph, 20, x + 18, y + 22, T.text);
    text_draw(c, F_BODY, x + 56, y + (sub ? 13 : 22), title, T.text);
    if (sub) text_draw_fit(c, F_SMALL, x + 56, y + 35, w - 200, sub, T.text2);
}

static void paint_settings(window_t *w, surface_t *c) {
    settings_state_t *st = w->state;
    fill_rect(c, 0, 0, c->w, c->h, T.win_bg);
    int nw = 260;
    /* user card */
    draw_image(c, "avatar/32", 20, 16);
    text_draw(c, F_SEMI, 64, 16, "User", T.text);
    text_draw(c, F_SMALL, 64, 36, "Local account", T.text2);
    static const char *pages[3] = { "System", "Personalization", "About" };
    static const char *pg[3] = { "display", "brush", "info" };
    for (int i = 0; i < 3; i++) {
        int y = 72 + i * 40;
        bool sel = st->page == i;
        if (sel) fill_round(c, 8, y, nw - 16, 36, 5, T.overlay, T.hover_alpha + 4);
        else ui_hover_bg(c, 8, y, nw - 16, 36, 5, w->hover_hit == H_NAV + i, w->press_hit == H_NAV + i);
        if (sel) fill_round(c, 8, y + 10, 3, 16, 1, T.accent, 255);
        draw_glyph(c, pg[i], 16, 24, y + 10, T.text);
        text_draw(c, F_BODY, 52, y + 9, pages[i], T.text);
        hits_add(&w->hits, H_NAV + i, 8, y, nw - 16, 36);
    }
    int x = nw + 12, cw = c->w - x - 28;
    text_draw(c, F_TITLE, x, 16, pages[st->page], T.text);
    int y = 72;
    if (st->page == 0) {
        row(c, x, y, cw, "sun", "Brightness", "Adjust the brightness of the screen");
        ui_slider(c, x + cw - 220, y + 32, 200, S.brightness - 30, 70);
        hits_add(&w->hits, H_BRIGHT, x + cw - 220, y + 18, 200, 28);
        y += 72;
        row(c, x, y, cw, "nightlight", "Night light", "Use warmer colours to help you sleep");
        ui_toggle(c, x + cw - 60, y + 22, S.nightlight);
        hits_add(&w->hits, H_NIGHT, x + cw - 70, y + 12, 60, 40);
        y += 72;
        row(c, x, y, cw, "volume", "Volume", "No audio device driver yet");
        ui_slider(c, x + cw - 220, y + 32, 200, S.volume, 100);
        hits_add(&w->hits, H_VOLUME, x + cw - 220, y + 18, 200, 28);
        y += 72;
        row(c, x, y, cw, "focus", "Focus", "Hide notification banners");
        ui_toggle(c, x + cw - 60, y + 22, S.dnd);
        hits_add(&w->hits, H_DND, x + cw - 70, y + 12, 60, 40);
    } else if (st->page == 1) {
        text_draw(c, F_SEMI, x, y, "Choose your mode", T.text);
        y += 30;
        for (int m = 0; m < 2; m++) {
            int bw = MIN(180, (cw - 16) / 2), bx = x + m * (bw + 16), bh = 120;
            bool sel = S.dark == (m == 1);
            fill_round(c, bx, y, bw, bh, 8, m ? rgb(0x20, 0x22, 0x27) : rgb(0xF4, 0xF5, 0xF8), 255);
            fill_round(c, bx + 16, y + 16, bw - 32, 56, 4, m ? rgb(0x2B, 0x2E, 0x35) : rgb(0xFF, 0xFF, 0xFF), 255);
            fill_round(c, bx + 24, y + 24, 60, 8, 3, m ? rgb(0x70, 0x76, 0x80) : rgb(0xC0, 0xC6, 0xD0), 255);
            fill_round(c, bx + 24, y + 40, 36, 20, 4, T.accent, 255);
            text_draw(c, F_BODY, bx + 16, y + 86, m ? "Dark" : "Light", m ? rgb(255, 255, 255) : rgb(0x1A, 0x1C, 0x21));
            stroke_round(c, bx, y, bw, bh, 8, sel ? T.accent : T.card_border, 255);
            if (sel) stroke_round(c, bx + 1, y + 1, bw - 2, bh - 2, 7, T.accent, 255);
            hits_add(&w->hits, H_LIGHT + m, bx, y, bw, bh);
        }
        y += 140;
        text_draw(c, F_SEMI, x, y, "Accent colour", T.text);
        y += 30;
        for (int i = 0; i < 6; i++) {
            int bx = x + i * 52;
            fill_round(c, bx, y, 44, 44, 6, accent_colors[i], 255);
            if (S.accent == i) {
                stroke_round(c, bx - 3, y - 3, 50, 50, 8, T.text, 255);
                draw_glyph(c, "check", 20, bx + 12, y + 12, rgb(255, 255, 255));
            }
            hits_add(&w->hits, H_ACCENT + i, bx, y, 44, 44);
        }
        text_draw(c, F_SMALL, x, y + 54, accent_names[S.accent], T.text2);
        y += 84;
        row(c, x, y, cw, "brush", "Transparency effects", "Panels show a blurred view of the wallpaper");
        ui_toggle(c, x + cw - 60, y + 22, S.transparency);
        hits_add(&w->hits, H_TRANSP, x + cw - 70, y + 12, 60, 40);
    } else {
        char b[96];
        fill_round(c, x, y, cw, 120, 6, T.card, 255);
        stroke_round(c, x, y, cw, 120, 6, T.card_border, 255);
        draw_logo(c, x + 56, y + 60, 56);
        text_draw(c, F_SUBTITLE, x + 104, y + 28, "AuroraOS", T.text);
        snprintf(b, sizeof b, "Version %s (stage c preview)", AURORA_VERSION);
        text_draw(c, F_BODY, x + 104, y + 62, b, T.text2);
        y += 136;
        const char *labels[5] = { "Firmware", "Memory", "Display", "Storage", "Kernel" };
        char vals[5][64];
        snprintf(vals[0], 64, "%s", firmware_name());
        snprintf(vals[1], 64, "%lu MB usable", mem_usable_mib());
        snprintf(vals[2], 64, "%d x %d, 32-bit colour", scr_w, scr_h);
        snprintf(vals[3], 64, "%d drive%s found", disk_count, disk_count == 1 ? "" : "s");
        snprintf(vals[4], 64, "AuroraOS kernel, x86-64, boot mode %s", boot_mode_name);
        for (int i = 0; i < 5; i++) {
            text_draw(c, F_BODY, x + 8, y, labels[i], T.text2);
            text_draw_fit(c, F_BODY, x + 160, y, cw - 170, vals[i], T.text);
            y += 30;
        }
        y += 10;
        text_draw_fit(c, F_SMALL, x + 8, y, cw - 16, "Uses Limine (BSD-2-Clause) and the Inter typeface (SIL Open Font License 1.1).", T.text3);
    }
}

static void settings_slider(window_t *w, int id, int lx) {
    const hit_t *h = hits_get(&w->hits, id);
    if (!h) return;
    int v = CLAMP((lx - h->x - 10) * 1000 / MAX(1, h->w - 20), 0, 1000);
    if (id == H_BRIGHT) S.brightness = 30 + v * 70 / 1000;
    else S.volume = v / 10;
    wm_invalidate(w);
    desktop_dirty();
}

static void mouse_settings(window_t *w, const event_t *ev, int lx, int ly) {
    settings_state_t *st = w->state;
    if (ev->type == EV_MOUSE_DOWN && ev->button == BTN_LEFT) {
        int h = hits_at(&w->hits, lx, ly);
        if (h == H_BRIGHT || h == H_VOLUME) { st->drag = h; settings_slider(w, h, lx); }
    } else if (ev->type == EV_MOUSE_MOVE && st->drag) {
        settings_slider(w, st->drag, lx);
    } else if (ev->type == EV_MOUSE_UP) {
        st->drag = 0;
    }
}

static void click_settings(window_t *w, int hit, int lx, int ly) {
    settings_state_t *st = w->state;
    (void)lx; (void)ly;
    if (hit >= H_NAV && hit < H_NAV + 3) { st->page = hit - H_NAV; kprintf("SETTINGS: page %d\n", st->page); }
    else if (hit == H_LIGHT || hit == H_DARK) { bool d = hit == H_DARK; if (S.dark != d) { S.dark = d; theme_apply(); } }
    else if (hit >= H_ACCENT && hit < H_ACCENT + 6) { S.accent = hit - H_ACCENT; theme_apply(); }
    else if (hit == H_TRANSP) S.transparency = !S.transparency;
    else if (hit == H_NIGHT) S.nightlight = !S.nightlight;
    else if (hit == H_DND) S.dnd = !S.dnd;
    wm_invalidate(w);
    desktop_dirty();
}

static void key_settings(window_t *w, const event_t *ev) {
    settings_state_t *st = w->state;
    if (ev->key == KEY_DOWN) st->page = (st->page + 1) % 3;
    else if (ev->key == KEY_UP) st->page = (st->page + 2) % 3;
    else return;
    wm_invalidate(w);
}

static void open_settings(int page) {
    window_t *w = wm_open("settings", "Settings", "settings", 980, 640);
    if (!w) return;
    settings_state_t *st = kzalloc(sizeof *st);
    st->page = page;
    w->state = st;
    w->minw = 640; w->minh = 420;
    w->paint = paint_settings;
    w->click = click_settings;
    w->mouse = mouse_settings;
    w->key = key_settings;
}

static void launch_settings(void) { open_settings(1); }

static void launch_about(void) {
    window_t *w = wm_find_app("settings");
    if (w) { ((settings_state_t *)w->state)->page = 2; wm_focus(w); return; }
    open_settings(2);
    w = wm_find_app("settings");
    if (w) { strlcpy(w->app_id, "settings", sizeof w->app_id); }
}

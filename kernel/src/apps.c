/* AuroraOS desktop - app registry, Store and Settings */
#include "desktop.h"

void terminal_open(void);
void calculator_open(void);
void paint_open(void);
void clock_open(void);
static void launch_files(void) { files_open_at(0); }
static void launch_notes(void) { notes_open(0); }
static void launch_photos(void) { photos_open(0); }
static void launch_media(void) { media_open(0); }
static void launch_browser(void) { browser_open("aurora://home"); }
static void launch_trash(void) { files_open_at(vfs_lookup("/Trash", 0)); }
static void launch_settings(void);
static void launch_about(void);
static void launch_store(void);
static void launch_terminal_stub(void) { terminal_open(); }

const app_t apps[] = {
    { "files", "Files", "files", "explorer folder documents disk this pc", true, launch_files, false, "Browse, open and organize your files." },
    { "browser", "Browser", "browser", "web internet html", true, launch_browser, false, "View web pages stored on this computer." },
    { "notes", "Notes", "notes", "text editor write notepad", true, launch_notes, false, "Write and edit text files." },
    { "terminal", "Terminal", "terminal", "command shell console prompt", true, launch_terminal_stub, false, "Type commands to work with files." },
    { "calculator", "Calculator", "calculator", "math numbers", false, calculator_open, false, "Add, subtract, multiply, divide and more." },
    { "photos", "Photos", "photos", "image viewer pictures", false, launch_photos, false, "Look at your pictures and set a wallpaper." },
    { "media", "Media Player", "media", "music audio player sound", false, launch_media, false, "Play the music in your Music folder." },
    { "settings", "Settings", "settings", "control panel preferences theme", true, launch_settings, false, "Change the look and behavior of AuroraOS." },
    { "store", "Store", "store", "apps download install get", false, launch_store, false, "Add more apps to AuroraOS." },
    { "paint", "Paint", "paint", "draw drawing picture brush", false, paint_open, true, "Draw pictures with brushes and colors, and save them to Pictures." },
    { "clock", "Clock", "clock", "time alarm stopwatch timer", false, clock_open, true, "A clock with a stopwatch and a timer." },
    { "about", "About AuroraOS", "info", "version welcome system", false, launch_about, false, "" },
    { "trash", "Trash", "trash", "recycle deleted bin", false, launch_trash, false, "" },
};
const int app_count = (int)(sizeof apps / sizeof apps[0]);

recent_t recents[6];
int recent_count;

const app_t *app_get(const char *id) {
    for (int i = 0; i < app_count; i++) if (!strcmp(apps[i].id, id)) return &apps[i];
    return 0;
}

static int optional_bit(const char *id) {
    int bit = 0;
    for (int i = 0; i < app_count; i++) {
        if (!apps[i].optional) continue;
        if (!strcmp(apps[i].id, id)) return bit;
        bit++;
    }
    return -1;
}

bool app_installed(const char *id) {
    const app_t *a = app_get(id);
    if (!a) return false;
    if (!a->optional) return true;
    int b = optional_bit(id);
    return b >= 0 && (S.installed & (1u << b));
}

void app_set_installed(const char *id, bool on) {
    int b = optional_bit(id);
    if (b < 0) return;
    if (on) S.installed |= 1u << b; else S.installed &= ~(1u << b);
    kprintf("STORE: %s %s\n", id, on ? "installed" : "removed");
}

void app_launch(const char *id) {
    const app_t *a = app_get(id);
    if (!a || !app_installed(id)) return;
    window_t *w = wm_find_app(id);
    if (w && strcmp(id, "notes")) { wm_focus(w); return; }
    int i = 0;
    while (i < recent_count && strcmp(recents[i].app, id)) i++;
    if (i == recent_count && recent_count < 6) recent_count++;
    if (i >= recent_count) i = recent_count - 1;
    for (; i > 0; i--) recents[i] = recents[i - 1];
    recents[0].app = a->id;
    recents[0].when = uptime_ms();
    a->launch();
}

/* ------------------------------------------------------------------ Store */

typedef struct { int scroll; const char *installing; uint64_t install_start; char message[96]; } store_t;
enum { ST_ACTION = 100, ST_REMOVE = 200 };

static void store_paint(window_t *w, surface_t *c) {
    store_t *st = w->state;
    fill_rect(c, 0, 0, c->w, c->h, T.win_bg);
    /* banner */
    int bh = 120;
    fill_round(c, 20, 16, c->w - 40, bh, 10, T.accent, 255);
    for (int i = 0; i < 6; i++)          /* soft circles for a little depth */
        fill_circle(c, c->w - 120 - i * 70, 16 + bh / 2 + (i % 2 ? 20 : -14), 34 + i * 6, rgb(255, 255, 255), 14);
    draw_icon(c, "store", 48, c->w - 104, 16 + bh / 2 - 24);
    text_draw(c, F_TITLE, 44, 40, "Store", T.on_accent);
    text_draw(c, F_BODY, 44, 82, "Apps made for AuroraOS. Everything here is free and works offline.", T.on_accent);
    int y = 16 + bh + 20 - st->scroll;
    text_draw(c, F_SUBTITLE, 24, y, "Get more apps", T.text);
    y += 40;
    int cw = (c->w - 60) / 2;
    int k = 0;
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1) {
            y += ((k + 1) / 2) * 96 + 16;
            text_draw(c, F_SUBTITLE, 24, y, "Included with AuroraOS", T.text);
            y += 40;
            k = 0;
        }
        for (int i = 0; i < app_count; i++) {
            const app_t *a = &apps[i];
            if (!a->desc[0] || a->optional != (pass == 0)) continue;
            int x = 20 + (k % 2) * (cw + 20), yy = y + (k / 2) * 96;
            fill_round(c, x, yy, cw, 84, 8, T.card, 255);
            stroke_round(c, x, yy, cw, 84, 8, T.card_border, 255);
            draw_icon(c, a->icon, 48, x + 16, yy + 18);
            text_draw(c, F_SEMI, x + 80, yy + 16, a->name, T.text);
            text_draw_fit(c, F_SMALL, x + 80, yy + 38, cw - 80 - 120, a->desc, T.text2);
            bool inst = app_installed(a->id);
            bool busy = st->installing && !strcmp(st->installing, a->id);
            const char *lbl = busy ? "Installing\xe2\x80\xa6" : inst ? "Open" : "Get";
            int bw = 100, bx = x + cw - bw - 14, by = yy + 14;
            ui_button(c, bx, by, bw, 30, lbl, !inst && !busy, w->hover_hit == ST_ACTION + i);
            if (busy) {
                int pct = (int)MIN(100, (uptime_ms() - st->install_start) / 15);
                fill_round(c, bx, by + 36, bw, 4, 2, T.text3, 255);
                fill_round(c, bx, by + 36, bw * pct / 100, 4, 2, T.accent, 255);
            } else hits_add(&w->hits, ST_ACTION + i, bx, by, bw, 30);
            if (a->optional && inst && !busy) {
                const char *rl = "Remove";
                int rw = text_width(F_SMALL, rl);
                text_draw(c, F_SMALL, bx + (bw - rw) / 2, by + 40, rl, w->hover_hit == ST_REMOVE + i ? T.accent : T.text2);
                hits_add(&w->hits, ST_REMOVE + i, bx, by + 36, bw, 20);
            }
            k++;
        }
    }
}

static void store_click(window_t *w, int hit, int lx, int ly) {
    store_t *st = w->state;
    (void)lx; (void)ly;
    if (hit >= ST_ACTION && hit < ST_ACTION + app_count) {
        const app_t *a = &apps[hit - ST_ACTION];
        if (app_installed(a->id)) app_launch(a->id);
        else if (!st->installing) { st->installing = a->id; st->install_start = uptime_ms(); }
    } else if (hit >= ST_REMOVE && hit < ST_REMOVE + app_count) {
        const app_t *a = &apps[hit - ST_REMOVE];
        window_t *o = wm_find_app(a->id);
        if (o) wm_close(o);
        app_set_installed(a->id, false);
        snprintf(st->message, sizeof st->message, "%s was removed.", a->name);
        desktop_dirty();
    }
    wm_invalidate(w);
}

static void store_tick(window_t *w) {
    store_t *st = w->state;
    if (!st->installing) return;
    if (uptime_ms() - st->install_start > 1500) {
        app_set_installed(st->installing, true);
        const app_t *a = app_get(st->installing);
        snprintf(st->message, sizeof st->message, "%s is installed. You'll find it in Start.", a->name);
        notify(a->icon, "Store", a->name, "Installed. Find it in Start > All apps.");
        st->installing = 0;
        desktop_dirty();
    }
    wm_invalidate(w);
}

static void store_mouse(window_t *w, const event_t *ev, int lx, int ly) {
    store_t *st = w->state;
    (void)lx; (void)ly;
    if (ev->type == EV_MOUSE_WHEEL) { st->scroll = CLAMP(st->scroll + ev->dy * 40, 0, 400); wm_invalidate(w); }
}

static void launch_store(void) {
    window_t *w = wm_open("store", "Store", "store", 900, 640);
    if (!w) return;
    w->state = kzalloc(sizeof(store_t));
    w->minw = 640; w->minh = 420;
    w->paint = store_paint; w->click = store_click; w->tick = store_tick; w->mouse = store_mouse;
}

/* ------------------------------------------------------------------ Settings */

typedef struct { int page; int drag; } settings_state_t;

enum { H_NAV = 1, H_LIGHT = 10, H_DARK = 11, H_ACCENT = 20, H_TRANSP = 30, H_NIGHT = 31, H_DND = 32,
       H_BRIGHT = 40, H_VOLUME = 41, H_TZM = 50, H_TZP = 51, H_24H = 52, H_SAVE = 60, H_WALLRESET = 61,
       H_APP = 70 };
#define NPAGES 6
static const char *pages[NPAGES] = { "System", "Personalization", "Sound", "Time & language", "Storage", "About" };
static const char *pg_glyph[NPAGES] = { "display", "brush", "volume", "globe", "save", "info" };

static void row(surface_t *c, int x, int y, int w, const char *glyph, const char *title, const char *sub) {
    fill_round(c, x, y, w, 64, 6, T.card, 255);
    stroke_round(c, x, y, w, 64, 6, T.card_border, 255);
    draw_glyph(c, glyph, 20, x + 18, y + 22, T.text);
    text_draw(c, F_BODY, x + 56, y + (sub ? 13 : 22), title, T.text);
    if (sub) text_draw_fit(c, F_SMALL, x + 56, y + 35, w - 300, sub, T.text2);
}

static void paint_settings(window_t *w, surface_t *c) {
    settings_state_t *st = w->state;
    fill_rect(c, 0, 0, c->w, c->h, T.win_bg);
    int nw = 260;
    draw_image(c, "avatar/32", 20, 16);
    text_draw(c, F_SEMI, 64, 16, "User", T.text);
    text_draw(c, F_SMALL, 64, 36, "Local account", T.text2);
    for (int i = 0; i < NPAGES; i++) {
        int y = 72 + i * 40;
        bool sel = st->page == i;
        if (sel) fill_round(c, 8, y, nw - 16, 36, 5, T.overlay, T.hover_alpha + 4);
        else ui_hover_bg(c, 8, y, nw - 16, 36, 5, w->hover_hit == H_NAV + i, w->press_hit == H_NAV + i);
        if (sel) fill_round(c, 8, y + 10, 3, 16, 1, T.accent, 255);
        draw_glyph(c, pg_glyph[i], 16, 24, y + 10, T.text);
        text_draw(c, F_BODY, 52, y + 9, pages[i], T.text);
        hits_add(&w->hits, H_NAV + i, 8, y, nw - 16, 36);
    }
    int x = nw + 12, cw = c->w - x - 28;
    text_draw(c, F_TITLE, x, 16, pages[st->page], T.text);
    int y = 72;
    char b[128];
    switch (st->page) {
    case 0:
        row(c, x, y, cw, "sun", "Brightness", "Adjust the brightness of the screen");
        ui_slider(c, x + cw - 220, y + 32, 200, S.brightness - 30, 70);
        hits_add(&w->hits, H_BRIGHT, x + cw - 220, y + 18, 200, 28);
        y += 72;
        row(c, x, y, cw, "nightlight", "Night light", "Use warmer colors to help you sleep");
        ui_toggle(c, x + cw - 60, y + 22, S.nightlight);
        hits_add(&w->hits, H_NIGHT, x + cw - 70, y + 12, 60, 40);
        y += 72;
        row(c, x, y, cw, "focus", "Focus", "Hide notification banners");
        ui_toggle(c, x + cw - 60, y + 22, S.dnd);
        hits_add(&w->hits, H_DND, x + cw - 70, y + 12, 60, 40);
        y += 72;
        snprintf(b, sizeof b, "%d x %d, chosen by the boot loader", scr_w, scr_h);
        row(c, x, y, cw, "display", "Display resolution", b);
        break;
    case 1: {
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
        text_draw(c, F_SEMI, x, y, "Accent color", T.text);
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
        y += 72;
        row(c, x, y, cw, "display", "Wallpaper", S.wallpaper[0] ? S.wallpaper : "Aurora (changes with light and dark mode). Pick a picture in Photos.");
        if (S.wallpaper[0]) {
            ui_button(c, x + cw - 130, y + 16, 110, 32, "Use default", false, w->hover_hit == H_WALLRESET);
            hits_add(&w->hits, H_WALLRESET, x + cw - 130, y + 16, 110, 32);
        }
        break;
    }
    case 2:
        row(c, x, y, cw, S.volume ? "volume" : "mute", "Volume", 0);
        ui_slider(c, x + cw - 220, y + 32, 200, S.volume, 100);
        hits_add(&w->hits, H_VOLUME, x + cw - 220, y + 18, 200, 28);
        y += 72;
        row(c, x, y, cw, "media", "Output device", audio_present() ? "Intel ICH AC'97 (speakers)" : "No sound device found. In VirtualBox, choose the ICH AC97 audio controller.");
        break;
    case 3: {
        int tz = S.tz_min, a = tz < 0 ? -tz : tz;
        snprintf(b, sizeof b, "UTC%c%02d:%02d", tz < 0 ? '-' : '+', a / 60, a % 60);
        row(c, x, y, cw, "globe", "Time zone", "The computer's clock is read as UTC and shown in this time zone");
        text_draw(c, F_SEMI, x + cw - 200, y + 22, b, T.text);
        ui_button(c, x + cw - 92, y + 16, 36, 32, "-", false, w->hover_hit == H_TZM);
        hits_add(&w->hits, H_TZM, x + cw - 92, y + 16, 36, 32);
        ui_button(c, x + cw - 52, y + 16, 36, 32, "+", false, w->hover_hit == H_TZP);
        hits_add(&w->hits, H_TZP, x + cw - 52, y + 16, 36, 32);
        y += 72;
        datetime_t d;
        rtc_read_local(&d);
        snprintf(b, sizeof b, "%d/%02d/%02d %d:%02d", d.year, d.month, d.day, d.hour, d.minute);
        row(c, x, y, cw, "stopwatch", "Current date and time", b);
        y += 72;
        row(c, x, y, cw, "globe", "Language", "English (more languages are planned)");
        break;
    }
    case 4: {
        char used[32], cap[32];
        fmt_size(used, sizeof used, vfs_used_bytes(0));
        fill_round(c, x, y, cw, 110, 6, T.card, 255);
        stroke_round(c, x, y, cw, 110, 6, T.card_border, 255);
        if (vfs_persistent()) {
            fmt_size(cap, sizeof cap, vfs_capacity());
            snprintf(b, sizeof b, "%s used of %s", used, cap);
            text_draw(c, F_SEMI, x + 20, y + 16, "Your files and settings (saved on the hard disk)", T.text);
            uint64_t u = vfs_used_bytes(0), t = MAX(1, vfs_capacity());
            fill_round(c, x + 20, y + 50, cw - 40, 8, 4, T.text3, 255);
            fill_round(c, x + 20, y + 50, MAX(8, (int)((int64_t)(cw - 40) * (int64_t)u / (int64_t)t)), 8, 4, T.accent, 255);
            text_draw(c, F_SMALL, x + 20, y + 70, b, T.text2);
        } else {
            text_draw(c, F_SEMI, x + 20, y + 16, "Live session", T.text);
            text_draw_fit(c, F_SMALL, x + 20, y + 44, cw - 40, "AuroraOS is running from the installation disc, so changes are kept in memory", T.text2);
            text_draw_fit(c, F_SMALL, x + 20, y + 62, cw - 40, "and lost when the computer restarts. Install AuroraOS to keep your files.", T.text2);
            snprintf(b, sizeof b, "%s in use", used);
            text_draw(c, F_SMALL, x + 20, y + 84, b, T.text3);
        }
        y += 126;
        if (vfs_persistent()) {
            ui_button(c, x, y, 120, 32, "Save now", true, w->hover_hit == H_SAVE);
            hits_add(&w->hits, H_SAVE, x, y, 120, 32);
            text_draw(c, F_SMALL, x + 136, y + 9, "Changes are also saved automatically after a moment.", T.text2);
            y += 52;
        }
        text_draw(c, F_SEMI, x, y, "Drives", T.text);
        y += 28;
        if (!disk_count) text_draw(c, F_BODY, x, y, "No hard disks found.", T.text2);
        for (int i = 0; i < disk_count && i < 4; i++) {
            char sz[32];
            fmt_size(sz, sizeof sz, disks[i].sectors * 512);
            snprintf(b, sizeof b, "%s  %s  (%s)", disks[i].name, disks[i].model, sz);
            text_draw_fit(c, F_BODY, x, y, cw, b, T.text2);
            y += 26;
        }
        break;
    }
    default: {
        fill_round(c, x, y, cw, 120, 6, T.card, 255);
        stroke_round(c, x, y, cw, 120, 6, T.card_border, 255);
        draw_logo(c, x + 56, y + 60, 56);
        text_draw(c, F_SUBTITLE, x + 104, y + 28, "AuroraOS", T.text);
        snprintf(b, sizeof b, "Version %s", AURORA_VERSION);
        text_draw(c, F_BODY, x + 104, y + 62, b, T.text2);
        y += 136;
        const char *labels[6] = { "Firmware", "Memory", "Display", "Storage", "Sound", "Kernel" };
        char vals[6][64];
        snprintf(vals[0], 64, "%s", firmware_name());
        snprintf(vals[1], 64, "%lu MB usable", mem_usable_mib());
        snprintf(vals[2], 64, "%d x %d, 32-bit color", scr_w, scr_h);
        snprintf(vals[3], 64, "%d drive%s found", disk_count, disk_count == 1 ? "" : "s");
        snprintf(vals[4], 64, "%s", audio_present() ? "AC'97" : "none");
        snprintf(vals[5], 64, "AuroraOS kernel, x86-64, boot mode %s", boot_mode_name);
        for (int i = 0; i < 6; i++) {
            text_draw(c, F_BODY, x + 8, y, labels[i], T.text2);
            text_draw_fit(c, F_BODY, x + 160, y, cw - 170, vals[i], T.text);
            y += 30;
        }
        y += 10;
        text_draw_fit(c, F_SMALL, x + 8, y, cw - 16, "Uses Limine (BSD-2-Clause) and the Inter typeface (SIL Open Font License 1.1).", T.text3);
    }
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
    } else if (ev->type == EV_MOUSE_MOVE && st->drag) settings_slider(w, st->drag, lx);
    else if (ev->type == EV_MOUSE_UP) st->drag = 0;
}

static void click_settings(window_t *w, int hit, int lx, int ly) {
    settings_state_t *st = w->state;
    (void)lx; (void)ly;
    if (hit >= H_NAV && hit < H_NAV + NPAGES) { st->page = hit - H_NAV; kprintf("SETTINGS: page %s\n", pages[st->page]); }
    else if (hit == H_LIGHT || hit == H_DARK) { bool d = hit == H_DARK; if (S.dark != d) { S.dark = d; theme_apply(); } }
    else if (hit >= H_ACCENT && hit < H_ACCENT + 6) { S.accent = hit - H_ACCENT; theme_apply(); }
    else if (hit == H_TRANSP) S.transparency = !S.transparency;
    else if (hit == H_NIGHT) S.nightlight = !S.nightlight;
    else if (hit == H_DND) S.dnd = !S.dnd;
    else if (hit == H_TZM || hit == H_TZP) {
        S.tz_min = CLAMP(S.tz_min + (hit == H_TZP ? 30 : -30), -12 * 60, 14 * 60);
        rtc_offset_min = S.tz_min;
        kprintf("SETTINGS: time zone %d min\n", S.tz_min);
    } else if (hit == H_SAVE) vfs_save();
    else if (hit == H_WALLRESET) set_wallpaper_path("");
    wm_invalidate(w);
    desktop_dirty();
}

static void key_settings(window_t *w, const event_t *ev) {
    settings_state_t *st = w->state;
    if (ev->key == KEY_DOWN) st->page = (st->page + 1) % NPAGES;
    else if (ev->key == KEY_UP) st->page = (st->page + NPAGES - 1) % NPAGES;
    else return;
    wm_invalidate(w);
}

static void settings_tick(window_t *w) {
    settings_state_t *st = w->state;
    static int last_min = -1;
    if (st->page != 3 || w->minimized) return;
    datetime_t d;
    rtc_read(&d);
    if (d.minute != last_min) { last_min = d.minute; wm_invalidate(w); }
}

static void open_settings(int page) {
    window_t *w = wm_find_app("settings");
    if (w) { ((settings_state_t *)w->state)->page = page; wm_focus(w); return; }
    w = wm_open("settings", "Settings", "settings", 980, 640);
    if (!w) return;
    settings_state_t *st = kzalloc(sizeof *st);
    st->page = page;
    w->state = st;
    w->minw = 680; w->minh = 480;
    w->paint = paint_settings; w->click = click_settings; w->mouse = mouse_settings; w->key = key_settings; w->tick = settings_tick;
}

static void launch_settings(void) { open_settings(1); }
static void launch_about(void) { open_settings(NPAGES - 1); }

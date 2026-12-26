/* AuroraOS - Media Player: plays .tune music files */
#include "desktop.h"

typedef struct {
    vnode_t *list[64];
    int n, cur;
    tune_t *tune;
    bool paused;
    uint32_t paused_at;
    int bars[24];
    int scroll;
} media_t;

enum { M_PLAY = 1, M_PREV, M_NEXT, M_STOP, M_ROW = 20 };

static void scan(media_t *m) {
    m->n = 0;
    vnode_t *dir = vfs_lookup("/Home/Music", 0);
    for (vnode_t *c = dir ? dir->child : 0; c && m->n < 64; c = c->next)
        if (!c->dir && !strcmp(vfs_ext(c->name), "tune")) m->list[m->n++] = c;
}

static void stop(media_t *m) {
    if (m->tune) { tune_free(m->tune); m->tune = 0; }
    m->paused = false;
}

static void play_index(window_t *w, int i) {
    media_t *m = w->state;
    if (i < 0 || i >= m->n) return;
    stop(m);
    m->cur = i;
    vnode_t *f = m->list[i];
    m->tune = tune_parse((const char *)f->data, f->size);
    if (!m->tune) kprintf("MEDIA: could not read %s\n", f->name);
    if (m->tune) {
        tune_start(m->tune);
        snprintf(w->title, sizeof w->title, "%s - Media Player", tune_title(m->tune));
        kprintf("MEDIA: playing \"%s\" (%u ms)%s\n", tune_title(m->tune), tune_length_ms(m->tune), audio_present() ? "" : " without a sound device");
    }
    wm_invalidate(w);
}

static void paint(window_t *w, surface_t *s) {
    media_t *m = w->state;
    fill_rect(s, 0, 0, s->w, s->h, T.win_bg);
    int listw = MIN(300, s->w / 2 - 20);
    /* playlist */
    fill_rect(s, listw, 0, 1, s->h, T.divider);
    text_draw(s, F_SEMI, 20, 16, "Music", T.text);
    text_draw(s, F_SMALL, 20, 38, "/Home/Music", T.text3);
    for (int i = 0; i < m->n; i++) {
        int y = 64 + i * 44;
        if (y > s->h - 40) break;
        bool sel = i == m->cur && m->tune;
        if (sel) fill_round(s, 8, y, listw - 16, 40, 5, T.accent, 40);
        else ui_hover_bg(s, 8, y, listw - 16, 40, 5, w->hover_hit == M_ROW + i, w->press_hit == M_ROW + i);
        draw_icon(s, "media", 24, 18, y + 8);
        char name[64];
        strlcpy(name, m->list[i]->name, sizeof name);
        char *dot = 0; for (char *p = name; *p; p++) if (*p == '.') dot = p;
        if (dot) *dot = 0;
        text_draw_fit(s, F_BODY, 52, y + 11, listw - 72, name, T.text);
        hits_add(&w->hits, M_ROW + i, 8, y, listw - 16, 40);
    }
    if (!m->n) text_draw(s, F_BODY, 20, 72, "No music files.", T.text2);

    /* now playing */
    int x0 = listw + 1, cw = s->w - x0, cx = x0 + cw / 2;
    int art = MIN(cw - 80, s->h - 250);
    if (art < 80) art = 80;
    int ay = 30;
    fill_round(s, cx - art / 2, ay, art, art, 12, T.dark ? rgb(0x26, 0x2b, 0x3a) : rgb(0xe4, 0xe9, 0xf5), 255);
    /* visualizer bars */
    int nb = 24, bw = (art - 40) / nb;
    for (int i = 0; i < nb; i++) {
        int hgt = m->bars[i] * (art - 60) / 100;
        if (hgt < 4) hgt = 4;
        uint32_t col = mix(accent_colors[1], T.accent, (unsigned)(i * 255 / nb));
        fill_round(s, cx - art / 2 + 20 + i * bw + 1, ay + art - 20 - hgt, MAX(2, bw - 3), hgt, 2, col, 255);
    }
    int ty = ay + art + 18;
    const char *title = m->tune ? tune_title(m->tune) : "Nothing playing";
    text_draw_center(s, F_SUBTITLE, cx, ty, title, T.text);
    const char *sub = !audio_present() ? "No sound device found: playing silently" : (m->tune ? (m->paused ? "Paused" : "Playing") : "Choose a song on the left");
    text_draw_center(s, F_SMALL, cx, ty + 32, sub, audio_present() ? T.text2 : T.danger);
    /* progress */
    uint32_t len = m->tune ? tune_length_ms(m->tune) : 0;
    uint32_t at = m->tune ? (m->paused ? m->paused_at : tune_position_ms()) : 0;
    if (m->tune && !m->paused && !audio_playing() && at == 0) at = len;
    int px = x0 + 40, pw = cw - 80, py = ty + 62;
    fill_round(s, px, py, pw, 4, 2, T.text3, 255);
    if (len) fill_round(s, px, py, (int)((int64_t)pw * at / len), 4, 2, T.accent, 255);
    char a[16], b[16];
    snprintf(a, sizeof a, "%u:%02u", at / 60000, (at / 1000) % 60);
    snprintf(b, sizeof b, "%u:%02u", len / 60000, (len / 1000) % 60);
    text_draw(s, F_SMALL, px, py + 10, a, T.text2);
    text_draw(s, F_SMALL, px + pw - text_width(F_SMALL, b), py + 10, b, T.text2);
    /* controls */
    int by = py + 34;
    ui_icon_button(s, cx - 92, by + 6, 40, 40, "prev", w->hover_hit == M_PREV, w->press_hit == M_PREV, m->n > 0);
    hits_add(&w->hits, M_PREV, cx - 92, by + 6, 40, 40);
    bool showing_pause = m->tune && !m->paused && audio_playing();
    fill_circle(s, cx, by + 26, 26, w->hover_hit == M_PLAY ? T.accent_hover : T.accent, 255);
    draw_glyph(s, showing_pause ? "pause" : "play", 20, cx - 10 + (showing_pause ? 0 : 2), by + 16, T.on_accent);
    hits_add(&w->hits, M_PLAY, cx - 26, by, 52, 52);
    ui_icon_button(s, cx + 52, by + 6, 40, 40, "next", w->hover_hit == M_NEXT, w->press_hit == M_NEXT, m->n > 0);
    hits_add(&w->hits, M_NEXT, cx + 52, by + 6, 40, 40);
    char vol[24];
    snprintf(vol, sizeof vol, "Volume %d%%", S.volume);
    draw_glyph(s, S.volume ? "volume" : "mute", 16, x0 + 20, s->h - 30, T.text2);
    text_draw(s, F_SMALL, x0 + 44, s->h - 30, vol, T.text2);
}

static void click(window_t *w, int hit, int lx, int ly) {
    media_t *m = w->state;
    (void)lx; (void)ly;
    if (hit >= M_ROW && hit < M_ROW + m->n) { play_index(w, hit - M_ROW); return; }
    if (hit == M_PLAY) {
        if (!m->tune || (!audio_playing() && !m->paused)) play_index(w, m->n ? m->cur : -1);
        else if (m->paused) {
            /* resume: rebuild the stream and skip ahead to where we were */
            tune_seek(m->tune, m->paused_at);
            audio_play(tune_render);
            m->paused = false;
        } else {
            m->paused_at = tune_position_ms();
            m->paused = true;
            audio_stop();
        }
    } else if (hit == M_PREV) play_index(w, (m->cur + m->n - 1) % MAX(1, m->n));
    else if (hit == M_NEXT) play_index(w, (m->cur + 1) % MAX(1, m->n));
    wm_invalidate(w);
}

static void tick(window_t *w) {
    media_t *m = w->state;
    static uint64_t last;
    uint64_t now = uptime_ms();
    if (now - last < 60) return;
    last = now;
    bool active = m->tune && !m->paused && audio_playing();
    int lv = active ? tune_level() : 0;
    bool changed = false;
    for (int i = 0; i < 24; i++) {
        int target = active ? lv * (40 + (int)((now / 60 + (uint64_t)i * 7) * 37 % 61)) / 100 : 0;
        int nv = (m->bars[i] * 2 + target) / 3;
        if (nv != m->bars[i]) { m->bars[i] = nv; changed = true; }
    }
    /* go to the next song at the end */
    if (m->tune && !m->paused && !audio_playing()) {
        static uint64_t ended;
        if (!ended) ended = now;
        else if (now - ended > 800) { ended = 0; if (m->cur + 1 < m->n) play_index(w, m->cur + 1); else { stop(m); changed = true; } }
    }
    if ((changed || active) && !w->minimized) wm_invalidate(w);
}

static void key(window_t *w, const event_t *ev) {
    if (ev->key == ' ' || ev->key == KEY_ENTER) click(w, M_PLAY, 0, 0);
    else if (ev->key == KEY_RIGHT) click(w, M_NEXT, 0, 0);
    else if (ev->key == KEY_LEFT) click(w, M_PREV, 0, 0);
}

static void closed(window_t *w) { stop(w->state); }

void media_open(vnode_t *f) {
    window_t *w = wm_find_app("media");
    if (!w) {
        w = wm_open("media", "Media Player", "media", 820, 600);
        if (!w) return;
        w->state = kzalloc(sizeof(media_t));
        w->minw = 600; w->minh = 480;
        w->paint = paint; w->click = click; w->tick = tick; w->key = key; w->closed = closed;
    } else wm_focus(w);
    media_t *m = w->state;
    scan(m);
    if (f) for (int i = 0; i < m->n; i++) if (m->list[i] == f) { play_index(w, i); return; }
    if (f) {   /* a file outside the Music folder */
        if (m->n < 64) { m->list[m->n++] = f; play_index(w, m->n - 1); }
    }
    wm_invalidate(w);
}

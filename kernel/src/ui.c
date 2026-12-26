/* AuroraOS desktop - small UI toolkit shared by the apps */
#include "desktop.h"

void tf_set(textfield_t *t, const char *s) {
    strlcpy(t->buf, s, sizeof t->buf);
    t->len = (int)strlen(t->buf);
    t->cur = t->len;
    t->all = false;
}

bool tf_key(textfield_t *t, const event_t *ev) {
    if (ev->type != EV_KEY_DOWN) return false;
    if ((ev->mods & MOD_CTRL) && ev->key == 'a') { t->all = t->len > 0; t->cur = t->len; return true; }
    if (t->all) {
        bool typing = ev->key == KEY_BACKSPACE || ev->key == KEY_DELETE || (ev->ch && !(ev->mods & (MOD_CTRL | MOD_ALT | MOD_SUPER)));
        bool moving = ev->key == KEY_LEFT || ev->key == KEY_RIGHT || ev->key == KEY_HOME || ev->key == KEY_END;
        if (typing) { t->buf[0] = 0; t->len = t->cur = 0; t->all = false; if (ev->key == KEY_BACKSPACE || ev->key == KEY_DELETE) return true; }
        else if (moving) t->all = false;
    }
    switch (ev->key) {
    case KEY_LEFT: if (t->cur > 0) t->cur--; return true;
    case KEY_RIGHT: if (t->cur < t->len) t->cur++; return true;
    case KEY_HOME: t->cur = 0; return true;
    case KEY_END: t->cur = t->len; return true;
    case KEY_BACKSPACE:
        if (t->cur > 0) { memmove(t->buf + t->cur - 1, t->buf + t->cur, (size_t)(t->len - t->cur + 1)); t->cur--; t->len--; }
        return true;
    case KEY_DELETE:
        if (t->cur < t->len) { memmove(t->buf + t->cur, t->buf + t->cur + 1, (size_t)(t->len - t->cur)); t->len--; }
        return true;
    }
    if (ev->ch && !(ev->mods & (MOD_CTRL | MOD_ALT | MOD_SUPER)) && t->len < (int)sizeof t->buf - 1) {
        memmove(t->buf + t->cur + 1, t->buf + t->cur, (size_t)(t->len - t->cur + 1));
        t->buf[t->cur++] = (char)ev->ch;
        t->len++;
        return true;
    }
    return false;
}

void tf_draw(surface_t *s, textfield_t *t, int font, int x, int y, int w, int h, bool focused, const char *placeholder) {
    fill_round(s, x, y, w, h, 4, T.card, 255);
    stroke_round(s, x, y, w, h, 4, T.card_border, 255);
    if (focused) fill_rect(s, x + 2, y + h - 2, w - 4, 2, T.accent);
    int ty = y + (h - font_height(font)) / 2;
    int sx0 = s->cx0, sx1 = s->cx1;
    clip_set(s, MAX(x + 8, sx0), s->cy0, MIN(x + w - 8, sx1) - MAX(x + 8, sx0), s->cy1 - s->cy0);
    char before[256];
    memcpy(before, t->buf, (size_t)t->cur);
    before[t->cur] = 0;
    int cw = text_width(font, before);
    int shift = cw > w - 20 ? cw - (w - 20) : 0;
    if (focused && t->all && t->len) fill_rect(s, x + 9 - shift, ty - 1, text_width(font, t->buf) + 2, font_height(font) + 2, mix(T.card, T.accent, 110));
    if (!t->len && placeholder && !focused) text_draw(s, font, x + 10, ty, placeholder, T.text3);
    else if (!t->len && placeholder) { text_draw(s, font, x + 12, ty, placeholder, T.text3); }
    text_draw(s, font, x + 10 - shift, ty, t->buf, T.text);
    if (focused) fill_rect(s, x + 10 - shift + cw, ty, 1, font_height(font), T.text);
    s->cx0 = sx0; s->cx1 = sx1;
}

void ui_scrollbar(surface_t *s, int x, int y, int h, int content, int view, int offset) {
    if (content <= view || h < 20) return;
    int th = MAX(24, (int)((int64_t)h * view / content));
    int ty = y + (int)((int64_t)(h - th) * offset / MAX(1, content - view));
    fill_round(s, x, ty, 4, th, 2, T.text3, 200);
}

int mono_cell(int font) { return MAX(1, text_width(font, "0")); }

int text_draw_mono(surface_t *s, int font, int x, int y, const char *t, int n, uint32_t color) {
    int cw = mono_cell(font);
    char one[2] = { 0, 0 };
    int i = 0;
    for (; i < n && t[i]; i++) {
        if (t[i] == ' ') continue;
        one[0] = t[i];
        int gw = text_width(font, one);
        text_draw(s, font, x + i * cw + (cw - gw) / 2, y, one, color);
    }
    return i * cw;
}

void ui_icon_button(surface_t *s, int x, int y, int w, int h, const char *glyph, bool hover, bool press, bool enabled) {
    if (enabled) ui_hover_bg(s, x, y, w, h, 4, hover, press);
    draw_glyph(s, glyph, 16, x + (w - 16) / 2, y + (h - 16) / 2, enabled ? T.text : T.text3);
}

const char *file_icon(vnode_t *n) {
    if (n->dir) return "folder";
    const char *e = vfs_ext(n->name);
    if (!strcmp(e, "qoi")) return "photos";
    if (!strcmp(e, "tune")) return "media";
    if (!strcmp(e, "html") || !strcmp(e, "htm")) return "browser";
    return "doc";
}

void fmt_size(char *b, size_t n, uint64_t bytes) {
    if (bytes < 1024) snprintf(b, n, "%lu bytes", bytes);
    else if (bytes < 1024 * 1024) snprintf(b, n, "%lu KB", (bytes + 1023) / 1024);
    else snprintf(b, n, "%lu.%lu MB", bytes >> 20, ((bytes & 0xFFFFF) * 10) >> 20);
}

char *clipboard;

void clipboard_set(const char *t, int len) {
    char *n = kmalloc((size_t)len + 1);
    if (!n) return;
    memcpy(n, t, (size_t)len);
    n[len] = 0;
    kfree(clipboard);
    clipboard = n;
}

bool is_double_click(window_t *w, int hit) {
    uint64_t t = uptime_ms();
    bool dbl = w->last_click_hit == hit && t - w->last_click_ms < 500;
    w->last_click_hit = dbl ? -1 : hit;
    w->last_click_ms = t;
    return dbl;
}

/* AuroraOS - Notes: a plain-text editor */
#include "desktop.h"

#define BAR_H 44
#define STATUS_H 28
#define PAD 16

typedef struct {
    vnode_t *file;
    char *buf;
    int len, cap;
    int cur, anchor;           /* selection is [min(cur,anchor), max(...)) */
    int scroll_line;
    bool modified;
    bool saving;               /* "Save as" name field is open */
    textfield_t name;
    char message[80];
    int line_h;
} notes_t;

enum { H_NEW = 1, H_SAVE, H_SAVEAS, H_TEXT, H_NAMEOK };

static void update_title(window_t *w) {
    notes_t *n = w->state;
    snprintf(w->title, sizeof w->title, "%s%s - Notes", n->modified ? "\xe2\x80\xa2 " : "", n->file ? n->file->name : "Untitled");
}

static bool reserve(notes_t *n, int extra) {
    if (n->len + extra + 1 <= n->cap) return true;
    int nc = MAX(n->cap * 2, n->len + extra + 1024);
    char *nb = kmalloc((size_t)nc);
    if (!nb) return false;
    memcpy(nb, n->buf, (size_t)n->len);
    kfree(n->buf);
    n->buf = nb;
    n->cap = nc;
    return true;
}

static void load(notes_t *n, vnode_t *f) {
    n->len = 0;
    n->file = f;
    if (f && f->size && reserve(n, (int)f->size)) {
        for (uint32_t i = 0; i < f->size; i++) {
            char c = (char)f->data[i];
            if (c == '\r') continue;
            if (c == '\t') { for (int k = 0; k < 4; k++) n->buf[n->len++] = ' '; reserve(n, 4); continue; }
            if ((unsigned char)c < 32 && c != '\n') c = '?';
            n->buf[n->len++] = c;
        }
    }
    reserve(n, 0);
    n->cur = n->anchor = 0;
    n->scroll_line = 0;
    n->modified = false;
}

static int sel_lo(notes_t *n) { return MIN(n->cur, n->anchor); }
static int sel_hi(notes_t *n) { return MAX(n->cur, n->anchor); }

static void erase(notes_t *n, int a, int b) {
    if (b <= a) return;
    memmove(n->buf + a, n->buf + b, (size_t)(n->len - b));
    n->len -= b - a;
    n->cur = n->anchor = a;
    n->modified = true;
}

static void insert(notes_t *n, const char *t, int k) {
    if (sel_hi(n) > sel_lo(n)) erase(n, sel_lo(n), sel_hi(n));
    if (!reserve(n, k)) return;
    memmove(n->buf + n->cur + k, n->buf + n->cur, (size_t)(n->len - n->cur));
    memcpy(n->buf + n->cur, t, (size_t)k);
    n->len += k;
    n->cur += k;
    n->anchor = n->cur;
    n->modified = true;
}

static int line_start(notes_t *n, int pos) { while (pos > 0 && n->buf[pos - 1] != '\n') pos--; return pos; }
static int line_end(notes_t *n, int pos) { while (pos < n->len && n->buf[pos] != '\n') pos++; return pos; }
static int line_of(notes_t *n, int pos) { int l = 0; for (int i = 0; i < pos; i++) if (n->buf[i] == '\n') l++; return l; }
static int line_count(notes_t *n) { return line_of(n, n->len) + 1; }
static int pos_of_line(notes_t *n, int line) {
    int p = 0;
    while (line > 0 && p < n->len) { if (n->buf[p] == '\n') line--; p++; }
    return line > 0 ? n->len : p;
}

static int width_upto(notes_t *n, int ls, int pos) {
    char tmp[512];
    int k = MIN(pos - ls, 511);
    memcpy(tmp, n->buf + ls, (size_t)k);
    tmp[k] = 0;
    return text_width(F_BODY, tmp);
}

static int pos_at_x(notes_t *n, int ls, int x) {
    int le = line_end(n, ls), best = ls;
    for (int p = ls; p <= le; p++) {
        int wpx = width_upto(n, ls, p);
        if (wpx > x) { int prev = width_upto(n, ls, p - 1); best = (x - prev < wpx - x) ? p - 1 : p; return MAX(best, ls); }
        best = p;
    }
    return best;
}

static void paint(window_t *w, surface_t *c) {
    notes_t *n = w->state;
    n->line_h = font_height(F_BODY) + 4;
    fill_rect(c, 0, 0, c->w, c->h, T.win_bg);
    /* toolbar */
    int x = 8;
    static const char *lbl[3] = { "New", "Save", "Save as" };
    static const char *gl[3] = { "doc_add", "save", "pencil" };
    for (int i = 0; i < 3; i++) {
        int bw = text_width(F_BODY, lbl[i]) + 40;
        ui_hover_bg(c, x, 6, bw, 32, 4, w->hover_hit == H_NEW + i, w->press_hit == H_NEW + i);
        draw_glyph(c, gl[i], 16, x + 8, 14, T.text);
        text_draw(c, F_BODY, x + 30, 13, lbl[i], T.text);
        hits_add(&w->hits, H_NEW + i, x, 6, bw, 32);
        x += bw + 4;
    }
    if (n->saving) {
        text_draw(c, F_BODY, x + 16, 13, "Name:", T.text2);
        tf_draw(c, &n->name, F_BODY, x + 64, 6, MIN(280, c->w - x - 160), 32, true, "File name");
        int bx = x + 64 + MIN(280, c->w - x - 160) + 8;
        ui_button(c, bx, 6, 64, 32, "Save", true, w->hover_hit == H_NAMEOK);
        hits_add(&w->hits, H_NAMEOK, bx, 6, 64, 32);
    }
    fill_rect(c, 0, BAR_H, c->w, 1, T.divider);
    /* text area */
    int tx = PAD, ty = BAR_H + 10, th = c->h - BAR_H - STATUS_H - 12;
    fill_rect(c, 0, BAR_H + 1, c->w, c->h - BAR_H - STATUS_H - 1, T.card);
    hits_add(&w->hits, H_TEXT, 0, BAR_H + 1, c->w, c->h - BAR_H - STATUS_H - 1);
    int vis = th / n->line_h;
    int cl = line_of(n, n->cur);
    if (cl < n->scroll_line) n->scroll_line = cl;
    if (cl >= n->scroll_line + vis) n->scroll_line = cl - vis + 1;
    clip_set(c, 0, BAR_H + 1, c->w, th + 10);
    int p = pos_of_line(n, n->scroll_line);
    int lo = sel_lo(n), hi = sel_hi(n);
    for (int l = 0; l <= vis && p <= n->len; l++) {
        int le = line_end(n, p);
        int y = ty + l * n->line_h;
        if (hi > lo && hi > p && lo <= le) {          /* selection highlight */
            int a = MAX(lo, p), b = MIN(hi, le);
            int xa = tx + width_upto(n, p, a), xb = tx + width_upto(n, p, b) + (hi > le ? 6 : 0);
            fill_rect(c, xa, y - 1, MAX(2, xb - xa), n->line_h, T.accent);
            blend_rect(c, xa, y - 1, MAX(2, xb - xa), n->line_h, T.card, 150);
        }
        char tmp[512];
        int k = MIN(le - p, 511);
        memcpy(tmp, n->buf + p, (size_t)k);
        tmp[k] = 0;
        text_draw(c, F_BODY, tx, y, tmp, T.text);
        if (n->cur >= p && n->cur <= le && w == wm_active())
            fill_rect(c, tx + width_upto(n, p, n->cur), y - 1, 1, n->line_h, T.text);
        p = le + 1;
    }
    clip_set(c, 0, 0, c->w, c->h);
    ui_scrollbar(c, c->w - 8, BAR_H + 4, th, line_count(n), vis, n->scroll_line);
    /* status bar */
    fill_rect(c, 0, c->h - STATUS_H, c->w, 1, T.divider);
    char st[128];
    int col = n->cur - line_start(n, n->cur);
    if (n->message[0]) strlcpy(st, n->message, sizeof st);
    else snprintf(st, sizeof st, "Ln %d, Col %d   |   %d characters", cl + 1, col + 1, n->len);
    text_draw(c, F_SMALL, 16, c->h - STATUS_H + 7, st, T.text2);
    char path[128];
    if (n->file) vfs_path(n->file, path, sizeof path); else strlcpy(path, "Not saved yet", sizeof path);
    text_draw(c, F_SMALL, c->w - 16 - text_width(F_SMALL, path), c->h - STATUS_H + 7, path, T.text3);
}

static void do_save(window_t *w) {
    notes_t *n = w->state;
    if (!n->file) {
        n->saving = true;
        if (!n->name.len) tf_set(&n->name, "Untitled.txt");
        wm_invalidate(w);
        return;
    }
    if (vfs_write(n->file, n->buf, (uint32_t)n->len)) {
        n->modified = false;
        snprintf(n->message, sizeof n->message, "Saved.");
        kprintf("NOTES: saved %s (%d bytes)\n", n->file->name, n->len);
    } else snprintf(n->message, sizeof n->message, "Could not save: out of memory.");
    update_title(w);
    wm_invalidate(w);
}

static void save_as_commit(window_t *w) {
    notes_t *n = w->state;
    char name[64];
    strlcpy(name, n->name.buf, sizeof name);
    if (!name[0]) return;
    if (!*vfs_ext(name) && strlen(name) < 59) { char t[64]; snprintf(t, sizeof t, "%s.txt", name); strlcpy(name, t, sizeof name); }
    vnode_t *dir = n->file ? n->file->parent : vfs_lookup("/Home/Documents", 0);
    vnode_t *f = vfs_child(dir, name);
    if (f && f->dir) { snprintf(n->message, sizeof n->message, "A folder with that name exists."); wm_invalidate(w); return; }
    if (!f) f = vfs_create(dir, name, false);
    if (!f) { snprintf(n->message, sizeof n->message, "That name can't be used."); wm_invalidate(w); return; }
    n->file = f;
    n->saving = false;
    do_save(w);
}

static void click(window_t *w, int hit, int lx, int ly) {
    notes_t *n = w->state;
    (void)lx; (void)ly;
    n->message[0] = 0;
    if (hit == H_NEW) { load(n, 0); n->saving = false; update_title(w); }
    else if (hit == H_SAVE) do_save(w);
    else if (hit == H_SAVEAS) { n->saving = true; tf_set(&n->name, n->file ? n->file->name : "Untitled.txt"); }
    else if (hit == H_NAMEOK) save_as_commit(w);
    wm_invalidate(w);
}

static int pos_at(notes_t *n, int lx, int ly) {
    int line = n->scroll_line + MAX(0, ly - BAR_H - 10) / MAX(1, n->line_h);
    int ls = pos_of_line(n, MIN(line, line_count(n) - 1));
    return pos_at_x(n, ls, lx - PAD);
}

static void mouse(window_t *w, const event_t *ev, int lx, int ly) {
    notes_t *n = w->state;
    static bool dragging;
    if (ev->type == EV_MOUSE_WHEEL) {
        n->scroll_line = CLAMP(n->scroll_line + ev->dy * 3, 0, MAX(0, line_count(n) - 3));
        /* keep the caret visible by moving it with the view */
        int vis = (w->h - TITLE_H - BAR_H - STATUS_H - 12) / MAX(1, n->line_h);
        int cl = line_of(n, n->cur);
        if (cl < n->scroll_line || cl >= n->scroll_line + vis) {
            int target = cl < n->scroll_line ? n->scroll_line : n->scroll_line + vis - 1;
            n->cur = n->anchor = pos_of_line(n, target);
        }
        wm_invalidate(w);
        return;
    }
    if (ly <= BAR_H || ly >= w->h - TITLE_H - STATUS_H) { if (ev->type == EV_MOUSE_UP) dragging = false; return; }
    if (ev->type == EV_MOUSE_DOWN && ev->button == BTN_LEFT) {
        if (n->saving) n->saving = false;
        n->cur = pos_at(n, lx, ly);
        if (!(ev->mods & MOD_SHIFT)) n->anchor = n->cur;
        dragging = true;
        wm_invalidate(w);
    } else if (ev->type == EV_MOUSE_MOVE && dragging) {
        n->cur = pos_at(n, lx, ly);
        wm_invalidate(w);
    } else if (ev->type == EV_MOUSE_UP) dragging = false;
}

static void key(window_t *w, const event_t *ev) {
    notes_t *n = w->state;
    n->message[0] = 0;
    if (n->saving) {
        if (ev->key == KEY_ENTER) save_as_commit(w);
        else if (ev->key == KEY_ESC) n->saving = false;
        else tf_key(&n->name, ev);
        wm_invalidate(w);
        return;
    }
    bool shift = ev->mods & MOD_SHIFT, ctrl = ev->mods & MOD_CTRL;
    int vis = (w->h - TITLE_H - BAR_H - STATUS_H - 12) / MAX(1, n->line_h);
    if (ctrl) {
        switch (ev->key) {
        case 's': do_save(w); return;
        case 'a': n->anchor = 0; n->cur = n->len; break;
        case 'c': case 'x':
            if (sel_hi(n) > sel_lo(n)) {
                clipboard_set(n->buf + sel_lo(n), sel_hi(n) - sel_lo(n));
                if (ev->key == 'x') erase(n, sel_lo(n), sel_hi(n));
            }
            break;
        case 'v': if (clipboard) insert(n, clipboard, (int)strlen(clipboard)); break;
        case 'n': load(n, 0); break;
        case KEY_HOME: n->cur = 0; break;
        case KEY_END: n->cur = n->len; break;
        default: return;
        }
        if (ev->key == KEY_HOME || ev->key == KEY_END) { if (!shift) n->anchor = n->cur; }
        update_title(w);
        wm_invalidate(w);
        return;
    }
    int col = n->cur - line_start(n, n->cur);
    switch (ev->key) {
    case KEY_LEFT:
        if (!shift && sel_hi(n) > sel_lo(n)) { n->cur = n->anchor = sel_lo(n); break; }
        if (n->cur > 0) n->cur--;
        if (!shift) n->anchor = n->cur;
        break;
    case KEY_RIGHT:
        if (!shift && sel_hi(n) > sel_lo(n)) { n->cur = n->anchor = sel_hi(n); break; }
        if (n->cur < n->len) n->cur++;
        if (!shift) n->anchor = n->cur;
        break;
    case KEY_UP: case KEY_DOWN: case KEY_PGUP: case KEY_PGDN: {
        int ls = line_start(n, n->cur);
        int x = width_upto(n, ls, n->cur);
        int steps = (ev->key == KEY_PGUP || ev->key == KEY_PGDN) ? MAX(1, vis - 1) : 1;
        int line = line_of(n, n->cur) + ((ev->key == KEY_UP || ev->key == KEY_PGUP) ? -steps : steps);
        line = CLAMP(line, 0, line_count(n) - 1);
        n->cur = pos_at_x(n, pos_of_line(n, line), x);
        if (!shift) n->anchor = n->cur;
        break;
    }
    case KEY_HOME: n->cur = line_start(n, n->cur); if (!shift) n->anchor = n->cur; break;
    case KEY_END: n->cur = line_end(n, n->cur); if (!shift) n->anchor = n->cur; break;
    case KEY_BACKSPACE:
        if (sel_hi(n) > sel_lo(n)) erase(n, sel_lo(n), sel_hi(n));
        else if (n->cur > 0) erase(n, n->cur - 1, n->cur);
        break;
    case KEY_DELETE:
        if (sel_hi(n) > sel_lo(n)) erase(n, sel_lo(n), sel_hi(n));
        else if (n->cur < n->len) erase(n, n->cur, n->cur + 1);
        break;
    case KEY_ENTER: {
        /* keep the indentation of the current line */
        char t[64] = "\n";
        int ls = line_start(n, n->cur), k = 1;
        while (ls < n->len && n->buf[ls] == ' ' && k < 60 && ls < n->cur) { t[k++] = ' '; ls++; }
        insert(n, t, k);
        break;
    }
    case KEY_TAB: insert(n, "    ", 4); break;
    default:
        if (ev->ch) { char ch = (char)ev->ch; insert(n, &ch, 1); }
        else return;
    }
    (void)col;
    update_title(w);
    wm_invalidate(w);
}

static void closed(window_t *w) {
    notes_t *n = w->state;
    kfree(n->buf);
}

void notes_open(vnode_t *f) {
    /* reuse a window that already shows this file */
    for (int i = 0; i < wm_count(); i++) {
        window_t *o = wm_at(i);
        if (!strcmp(o->app_id, "notes") && ((notes_t *)o->state)->file == f && f) { wm_focus(o); return; }
    }
    window_t *w = wm_open("notes", "Notes", "notes", 820, 560);
    if (!w) return;
    notes_t *n = kzalloc(sizeof *n);
    w->state = n;
    w->minw = 420; w->minh = 260;
    w->paint = paint; w->click = click; w->mouse = mouse; w->key = key; w->closed = closed;
    n->line_h = font_height(F_BODY) + 4;
    load(n, f);
    update_title(w);
    if (f) kprintf("NOTES: opened %s\n", f->name);
}

/* AuroraOS - Files: browse, open, create, rename and delete files */
#include "desktop.h"

#define ROW_H 32
#define NAV_W 200
#define TOOL_H 48
#define HEAD_H 30
#define HIST 32

typedef struct {
    vnode_t *dir;                 /* 0 = "This PC" */
    vnode_t *sel;
    int scroll;
    vnode_t *hist[HIST];
    int hpos, hlen;
    bool editing, edit_new_dir, edit_new_file;
    textfield_t edit;
    vnode_t *edit_node;
    char message[96];
} files_t;

enum { H_BACK = 1, H_FWD, H_UP, H_NEWDIR, H_NEWFILE, H_RENAME, H_DELETE, H_EMPTY,
       H_NAV = 20, H_ROW = 100 };

static const char *nav_paths[] = { "/Home", "/Home/Desktop", "/Home/Documents", "/Home/Pictures", "/Home/Music", "/Home/Sites", "/Trash", 0 };
static const char *nav_names[] = { "Home", "Desktop", "Documents", "Pictures", "Music", "Sites", "Trash", "This PC" };
static const char *nav_icons[] = { "folder", "pc", "doc", "photos", "media", "browser", "trash", "pc" };
#define NNAV 8

static window_t *files_win;

static void set_title(window_t *w) {
    files_t *f = w->state;
    char t[64];
    if (!f->dir) strlcpy(t, "This PC", sizeof t);
    else if (f->dir == vfs_root()) strlcpy(t, "Files", sizeof t);
    else strlcpy(t, f->dir->name, sizeof t);
    strlcpy(w->title, t, sizeof w->title);
}

static void go(window_t *w, vnode_t *dir, bool record) {
    files_t *f = w->state;
    if (record) {
        if (f->hpos < HIST - 1) f->hpos++;
        else memmove(f->hist, f->hist + 1, sizeof(f->hist[0]) * (HIST - 1));
        f->hist[f->hpos] = dir;
        f->hlen = f->hpos + 1;
    }
    f->dir = dir;
    f->sel = 0;
    f->scroll = 0;
    f->editing = false;
    f->message[0] = 0;
    set_title(w);
    char p[128];
    vfs_path(dir, p, sizeof p);
    kprintf("FILES: folder %s\n", dir ? p : "This PC");
    wm_invalidate(w);
}

static bool node_alive(vnode_t *n, vnode_t *root) {     /* history may point at deleted folders */
    if (!n || n == root) return n == root;
    for (vnode_t *c = root->child; c; c = c->next) if (c == n || (c->dir && node_alive(n, c))) return true;
    return false;
}

static vnode_t *row_node(files_t *f, int i) {
    vnode_t *c = f->dir ? f->dir->child : 0;
    while (c && i--) c = c->next;
    return c;
}

static int row_index(files_t *f, vnode_t *n) {
    int i = 0;
    for (vnode_t *c = f->dir ? f->dir->child : 0; c; c = c->next, i++) if (c == n) return i;
    return -1;
}

static void tool(surface_t *c, window_t *w, int id, int x, const char *glyph, bool en) {
    ui_icon_button(c, x, 8, 36, 32, glyph, w->hover_hit == id, w->press_hit == id, en);
    if (en) hits_add(&w->hits, id, x, 8, 36, 32);
}

static void paint(window_t *w, surface_t *c) {
    files_t *f = w->state;
    if (f->dir && !node_alive(f->dir, vfs_root())) { f->dir = vfs_lookup("/Home", 0); f->sel = 0; }
    fill_rect(c, 0, 0, c->w, c->h, T.win_bg);
    bool in_trash = f->dir && f->dir == vfs_lookup("/Trash", 0);
    /* toolbar */
    tool(c, w, H_BACK, 8, "arrow_left", f->hpos > 0);
    tool(c, w, H_FWD, 46, "arrow_right", f->hpos < f->hlen - 1);
    tool(c, w, H_UP, 84, "arrow_up", f->dir && f->dir->parent);
    int ax = 128, aw = c->w - ax - 8 - 4 * 40 - 8;
    fill_round(c, ax, 8, aw, 32, 4, T.card, 255);
    stroke_round(c, ax, 8, aw, 32, 4, T.card_border, 255);
    char path[160];
    if (f->dir) vfs_path(f->dir, path, sizeof path); else strlcpy(path, "This PC", sizeof path);
    draw_icon(c, f->dir ? "folder" : "pc", 16, ax + 10, 16);
    text_draw_fit(c, F_BODY, ax + 34, 16, aw - 44, path, T.text);
    int tx = c->w - 8 - 4 * 40;
    tool(c, w, H_NEWDIR, tx, "folder_add", f->dir && !in_trash);
    tool(c, w, H_NEWFILE, tx + 40, "doc_add", f->dir && !in_trash);
    tool(c, w, H_RENAME, tx + 80, "pencil", f->sel && !in_trash);
    tool(c, w, H_DELETE, tx + 120, "trash", f->sel != 0);
    fill_rect(c, 0, TOOL_H, c->w, 1, T.divider);

    /* navigation pane */
    fill_rect(c, NAV_W, TOOL_H, 1, c->h - TOOL_H, T.divider);
    for (int i = 0; i < NNAV; i++) {
        int y = TOOL_H + 8 + i * 36 + (i == NNAV - 1 ? 12 : 0);
        vnode_t *target = nav_paths[i] ? vfs_lookup(nav_paths[i], 0) : 0;
        bool sel = (nav_paths[i] && target == f->dir) || (!nav_paths[i] && !f->dir);
        if (sel) fill_round(c, 8, y, NAV_W - 16, 32, 4, T.overlay, T.hover_alpha + 4);
        else ui_hover_bg(c, 8, y, NAV_W - 16, 32, 4, w->hover_hit == H_NAV + i, w->press_hit == H_NAV + i);
        draw_icon(c, nav_icons[i], 16, 20, y + 8);
        text_draw(c, F_BODY, 46, y + 8, nav_names[i], T.text);
        hits_add(&w->hits, H_NAV + i, 8, y, NAV_W - 16, 32);
    }

    int x0 = NAV_W + 1, cw = c->w - x0;
    int list_y = TOOL_H + 1;
    if (!f->dir) {
        text_draw(c, F_SUBTITLE, x0 + 24, list_y + 16, "This PC", T.text);
        text_draw(c, F_SEMI, x0 + 24, list_y + 58, "Devices and drives", T.text);
        int y = list_y + 88;
        char buf[96];
        if (!disk_count) text_draw(c, F_BODY, x0 + 24, y, "No hard disks found (running from the installation disc).", T.text2);
        for (int i = 0; i < disk_count && i < 6; i++) {
            disk_t *d = &disks[i];
            int bw = MIN(380, cw - 48);
            fill_round(c, x0 + 24, y, bw, 64, 6, T.card, 255);
            stroke_round(c, x0 + 24, y, bw, 64, 6, T.card_border, 255);
            draw_icon(c, "pc", 32, x0 + 38, y + 16);
            text_draw_fit(c, F_BODY, x0 + 84, y + 12, bw - 96, d->model[0] ? d->model : d->name, T.text);
            fmt_size(buf, sizeof buf, d->sectors * 512);
            char line[128];
            snprintf(line, sizeof line, "%s  -  %s", d->name, buf);
            text_draw(c, F_SMALL, x0 + 84, y + 36, line, T.text2);
            y += 76;
        }
        y += 8;
        text_draw(c, F_SEMI, x0 + 24, y, "Your files", T.text);
        y += 28;
        char used[32], cap[32];
        fmt_size(used, sizeof used, vfs_used_bytes(0));
        if (vfs_persistent()) {
            fmt_size(cap, sizeof cap, vfs_capacity());
            snprintf(buf, sizeof buf, "%s of %s used, saved on the hard disk", used, cap);
        } else snprintf(buf, sizeof buf, "%s in memory (live session: not saved at restart)", used);
        text_draw_fit(c, F_BODY, x0 + 24, y, cw - 48, buf, T.text2);
        return;
    }

    /* column headers */
    int name_w = cw - 24 - 170 - 100;
    text_draw(c, F_SMALL, x0 + 52, list_y + 8, "Name", T.text2);
    text_draw(c, F_SMALL, x0 + 24 + name_w, list_y + 8, "Date modified", T.text2);
    text_draw(c, F_SMALL, x0 + 24 + name_w + 170, list_y + 8, "Size", T.text2);
    fill_rect(c, x0 + 12, list_y + HEAD_H - 1, cw - 24, 1, T.divider);
    int ry0 = list_y + HEAD_H + 4, view_h = c->h - ry0 - 30;
    int n = vfs_count(f->dir);
    int maxscroll = MAX(0, n * ROW_H - view_h);
    f->scroll = CLAMP(f->scroll, 0, maxscroll);
    clip_set(c, x0, ry0, cw, view_h);
    int first = f->scroll / ROW_H;
    vnode_t *node = row_node(f, first);
    bool edit_shown = false;
    for (int i = first; node; node = node->next, i++) {
        int y = ry0 + i * ROW_H - f->scroll;
        if (y > ry0 + view_h) break;
        bool sel = node == f->sel;
        if (sel) fill_round(c, x0 + 8, y, cw - 16, ROW_H - 2, 4, T.accent, 40);
        else ui_hover_bg(c, x0 + 8, y, cw - 16, ROW_H - 2, 4, w->hover_hit == H_ROW + (i - first), false);
        draw_icon(c, file_icon(node), 16, x0 + 22, y + 7);
        if (f->editing && f->edit_node == node) {
            tf_draw(c, &f->edit, F_BODY, x0 + 46, y + 2, MIN(name_w, 360), ROW_H - 6, true, 0);
            edit_shown = true;
        } else text_draw_fit(c, F_BODY, x0 + 52, y + 7, name_w - 36, node->name, T.text);
        char d[40];
        snprintf(d, sizeof d, "%d/%02d/%02d %d:%02d", node->mtime.year, node->mtime.month, node->mtime.day, node->mtime.hour, node->mtime.minute);
        text_draw(c, F_SMALL, x0 + 24 + name_w, y + 8, d, T.text2);
        char sz[32];
        if (node->dir) { int k = vfs_count(node); snprintf(sz, sizeof sz, "%d item%s", k, k == 1 ? "" : "s"); }
        else fmt_size(sz, sizeof sz, node->size);
        text_draw(c, F_SMALL, x0 + 24 + name_w + 170, y + 8, sz, T.text2);
        if (i - first < 60) hits_add(&w->hits, H_ROW + (i - first), x0 + 8, y, cw - 16, ROW_H - 2);
    }
    if (!n) text_draw_center(c, F_BODY, x0 + cw / 2, ry0 + 40, in_trash ? "The Trash is empty." : "This folder is empty.", T.text2);
    clip_set(c, 0, 0, c->w, c->h);
    ui_scrollbar(c, c->w - 8, ry0, view_h, n * ROW_H, view_h, f->scroll);
    (void)edit_shown;
    /* status bar */
    char st[128];
    if (f->message[0]) strlcpy(st, f->message, sizeof st);
    else snprintf(st, sizeof st, "%d item%s%s", n, n == 1 ? "" : "s", f->sel ? ", 1 selected" : "");
    text_draw(c, F_SMALL, x0 + 16, c->h - 22, st, T.text2);
    if (in_trash && n) {
        const char *lbl = "Empty Trash";
        int bw = text_width(F_SMALL, lbl) + 24;
        ui_button(c, c->w - bw - 16, c->h - 28, bw, 24, lbl, false, w->hover_hit == H_EMPTY);
        hits_add(&w->hits, H_EMPTY, c->w - bw - 16, c->h - 28, bw, 24);
    }
}

static void start_edit(window_t *w, vnode_t *n) {
    files_t *f = w->state;
    f->editing = true;
    f->edit_node = n;
    tf_set(&f->edit, n->name);
    /* select the name without the extension */
    const char *e = vfs_ext(n->name);
    if (!n->dir && *e) f->edit.cur = (int)(e - n->name) - 1;
    int idx = row_index(f, n);
    if (idx >= 0) f->scroll = MIN(f->scroll, idx * ROW_H);
    wm_invalidate(w);
}

static void new_item(window_t *w, bool dir) {
    files_t *f = w->state;
    if (!f->dir) return;
    char name[64];
    const char *base = dir ? "New folder" : "New text file.txt";
    strlcpy(name, base, sizeof name);
    for (int k = 2; vfs_child(f->dir, name) && k < 100; k++) {
        if (dir) snprintf(name, sizeof name, "New folder (%d)", k);
        else snprintf(name, sizeof name, "New text file (%d).txt", k);
    }
    vnode_t *n = vfs_create(f->dir, name, dir);
    if (!n) return;
    f->sel = n;
    int idx = row_index(f, n);
    f->scroll = MAX(0, idx * ROW_H - 100);
    start_edit(w, n);
    kprintf("FILES: created %s\n", name);
}

static void finish_edit(window_t *w, bool commit) {
    files_t *f = w->state;
    if (!f->editing) return;
    f->editing = false;
    if (commit && f->edit.len && strcmp(f->edit.buf, f->edit_node->name)) {
        if (!vfs_move(f->edit_node, f->edit_node->parent, f->edit.buf))
            snprintf(f->message, sizeof f->message, "Can't use the name \"%s\".", f->edit.buf);
        else kprintf("FILES: renamed to %s\n", f->edit.buf);
    }
    wm_invalidate(w);
}

static void delete_sel(window_t *w) {
    files_t *f = w->state;
    if (!f->sel) return;
    vnode_t *t = vfs_lookup("/Trash", 0);
    vnode_t *next = f->sel->next;
    if (vfs_is_inside(f->sel, t)) { vfs_delete(f->sel); snprintf(f->message, sizeof f->message, "Deleted permanently."); }
    else { vfs_trash(f->sel); snprintf(f->message, sizeof f->message, "Moved to the Trash."); }
    f->sel = next;
    kprintf("FILES: deleted\n");
    wm_invalidate(w);
}

static void click(window_t *w, int hit, int lx, int ly) {
    files_t *f = w->state;
    (void)lx; (void)ly;
    if (f->editing && !(hit >= H_ROW && row_node(f, f->scroll / ROW_H + hit - H_ROW) == f->edit_node)) finish_edit(w, true);
    switch (hit) {
    case H_BACK: if (f->hpos > 0) { f->hpos--; go(w, f->hist[f->hpos], false); } return;
    case H_FWD: if (f->hpos < f->hlen - 1) { f->hpos++; go(w, f->hist[f->hpos], false); } return;
    case H_UP: if (f->dir && f->dir->parent) go(w, f->dir->parent, true); return;
    case H_NEWDIR: new_item(w, true); return;
    case H_NEWFILE: new_item(w, false); return;
    case H_RENAME: if (f->sel) start_edit(w, f->sel); return;
    case H_DELETE: delete_sel(w); return;
    case H_EMPTY: {
        vnode_t *t = vfs_lookup("/Trash", 0);
        while (t && t->child) vfs_delete(t->child);
        f->sel = 0;
        snprintf(f->message, sizeof f->message, "The Trash was emptied.");
        wm_invalidate(w);
        return;
    }
    }
    if (hit >= H_NAV && hit < H_NAV + NNAV) {
        int i = hit - H_NAV;
        go(w, nav_paths[i] ? vfs_lookup(nav_paths[i], 0) : 0, true);
        return;
    }
    if (hit >= H_ROW) {
        vnode_t *n = row_node(f, f->scroll / ROW_H + hit - H_ROW);
        if (!n) return;
        f->sel = n;
        f->message[0] = 0;
        if (is_double_click(w, hit)) {
            kprintf("FILES: open %s\n", n->name);
            if (n->dir) go(w, n, true);
            else open_path(n);
        }
        wm_invalidate(w);
    }
}

static void mouse(window_t *w, const event_t *ev, int lx, int ly) {
    files_t *f = w->state;
    (void)lx; (void)ly;
    if (ev->type == EV_MOUSE_WHEEL) { f->scroll += ev->dy * ROW_H * 3; if (f->scroll < 0) f->scroll = 0; wm_invalidate(w); }
}

static void key(window_t *w, const event_t *ev) {
    files_t *f = w->state;
    if (f->editing) {
        if (ev->key == KEY_ENTER) finish_edit(w, true);
        else if (ev->key == KEY_ESC) finish_edit(w, false);
        else if (tf_key(&f->edit, ev)) wm_invalidate(w);
        return;
    }
    if (!f->dir) return;
    int idx = f->sel ? row_index(f, f->sel) : -1, n = vfs_count(f->dir);
    switch (ev->key) {
    case KEY_DOWN: if (n) f->sel = row_node(f, MIN(idx + 1, n - 1)); break;
    case KEY_UP: if (n) f->sel = row_node(f, MAX(idx - 1, 0)); break;
    case KEY_HOME: f->sel = row_node(f, 0); break;
    case KEY_END: if (n) f->sel = row_node(f, n - 1); break;
    case KEY_ENTER: if (f->sel) { if (f->sel->dir) go(w, f->sel, true); else open_path(f->sel); } return;
    case KEY_BACKSPACE: if (f->dir->parent) go(w, f->dir->parent, true); return;
    case KEY_DELETE: delete_sel(w); return;
    case KEY_F2: if (f->sel) start_edit(w, f->sel); return;
    default:
        if ((ev->mods & MOD_CTRL) && ev->key == 'n') { new_item(w, (ev->mods & MOD_SHIFT) != 0); return; }
        return;
    }
    idx = f->sel ? row_index(f, f->sel) : 0;
    if (idx * ROW_H < f->scroll) f->scroll = idx * ROW_H;
    if ((idx + 1) * ROW_H > f->scroll + w->h - 200) f->scroll = (idx + 1) * ROW_H - (w->h - 200);
    wm_invalidate(w);
}

static void closed(window_t *w) { (void)w; files_win = 0; }

void files_open_at(vnode_t *dir) {
    if (files_win) {
        wm_focus(files_win);
        if (dir || !((files_t *)files_win->state)->dir) go(files_win, dir ? dir : vfs_lookup("/Home", 0), true);
        return;
    }
    window_t *w = wm_open("files", "Files", "files", 900, 560);
    if (!w) return;
    files_t *f = kzalloc(sizeof *f);
    w->state = f;
    w->minw = 560; w->minh = 320;
    w->paint = paint; w->click = click; w->mouse = mouse; w->key = key; w->closed = closed;
    files_win = w;
    f->hpos = -1;
    go(w, dir ? dir : vfs_lookup("/Home", 0), true);
}

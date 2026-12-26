/* AuroraOS - Browser: renders a small subset of HTML from local files and built-in pages.
 * There is no network driver yet, so http(s) addresses show an explanation page. */
#include "desktop.h"

#define BAR_H 48
#define MAXITEMS 1500
#define MAXLINKS 96
#define POOL 32768
#define HIST 32

extern const char *page_home, *page_help;

enum { IT_TEXT, IT_IMG, IT_HR, IT_BULLET, IT_BOX };
typedef struct { uint8_t type, font; int16_t link; int x, y, w, h; uint32_t color; int off, len; surface_t *img; } item_t;

typedef struct {
    char url[256];
    char title[96];
    item_t items[MAXITEMS];
    int nitems;
    char pool[POOL];
    int pool_len;
    char links[MAXLINKS][192];
    int nlinks;
    int content_h, layout_w, scroll;
    textfield_t addr;
    bool addr_focus;
    char hist[HIST][256];
    int hpos, hlen;
    int hover_link, press_link;
    char *src;          /* page source being shown (kmalloc'd) */
    int laid_dark, laid_accent;
} browser_t;

enum { B_BACK = 1, B_FWD, B_RELOAD, B_HOME, B_ADDR, B_PAGE };

static void free_items(browser_t *b) {
    for (int i = 0; i < b->nitems; i++) if (b->items[i].img) surface_free(b->items[i].img);
    b->nitems = 0;
    b->pool_len = 0;
    b->nlinks = 0;
}

/* ------------------------------------------------------------------ fetching */

static char *dup_str(const char *s, size_t n) {
    char *r = kmalloc(n + 1);
    if (!r) return 0;
    memcpy(r, s, n);
    r[n] = 0;
    return r;
}

static char *about_page(void) {
    char *buf = kmalloc(2048);
    if (!buf) return 0;
    snprintf(buf, 2048,
        "<html><head><title>About AuroraOS</title></head><body><h1>About AuroraOS</h1>"
        "<p>Version <b>%s</b>, running on %s firmware with %lu MB of memory.</p>"
        "<ul><li>Kernel, drivers, graphics and apps written from scratch in C</li>"
        "<li>Boot loader: Limine (BSD-2-Clause)</li><li>Typeface: Inter (SIL Open Font License 1.1)</li>"
        "<li>Display: %d x %d</li><li>Sound: %s</li></ul>"
        "<p><a href=\"aurora://home\">Start page</a></p></body></html>",
        AURORA_VERSION, firmware_name(), mem_usable_mib(), scr_w, scr_h, audio_present() ? "AC'97" : "no sound device");
    return buf;
}

static char *error_page(const char *title, const char *msg) {
    char *buf = kmalloc(1024);
    if (!buf) return 0;
    snprintf(buf, 1024, "<html><head><title>%s</title></head><body><h1>%s</h1><p>%s</p>"
                        "<p><a href=\"aurora://home\">Go to the start page</a></p></body></html>", title, title, msg);
    return buf;
}

static char *fetch(const char *url) {
    if (!strcmp(url, "aurora://home") || !strcmp(url, "aurora://")) return dup_str(page_home, strlen(page_home));
    if (!strcmp(url, "aurora://help")) return dup_str(page_help, strlen(page_help));
    if (!strcmp(url, "aurora://about")) return about_page();
    if (!strncmp(url, "http://", 7) || !strncmp(url, "https://", 8))
        return error_page("No internet connection",
                          "AuroraOS does not have a network driver yet, so it can't open web sites. "
                          "You can still open pages stored on this computer, such as <a href=\"file:/Home/Sites/index.html\">/Home/Sites/index.html</a>.");
    if (!strncmp(url, "file:", 5)) {
        vnode_t *f = vfs_lookup(url + 5, 0);
        if (!f || f->dir) return error_page("Page not found", "There is no file with this name on this computer.");
        return dup_str((const char *)f->data, f->size);
    }
    return error_page("Page not found", "This address is not known.");
}

static void resolve(const char *base, const char *href, char *out, size_t n) {
    if (strstr(href, "://") || !strncmp(href, "file:", 5)) { strlcpy(out, href, n); return; }
    if (href[0] == '/') { snprintf(out, n, "file:%s", href); return; }
    if (!strncmp(base, "file:", 5)) {
        char dir[256];
        strlcpy(dir, base + 5, sizeof dir);
        char *slash = 0;
        for (char *p = dir; *p; p++) if (*p == '/') slash = p;
        if (slash) slash[1] = 0;
        snprintf(out, n, "file:%s%s", dir, href);
        return;
    }
    snprintf(out, n, "aurora://%s", href);
}

/* ------------------------------------------------------------------ layout */

typedef struct {
    browser_t *b;
    int x, y, left, right, line_h, line_start_item;
    int font, link, indent;
    uint32_t color;
    bool pre, bold, in_title, space_pending, line_empty;
    int list_num[8], list_depth;
    bool ordered[8];
} lay_t;

static void newline(lay_t *L, int extra) {
    if (!L->line_empty || extra) L->y += (L->line_empty ? 0 : L->line_h) + extra;
    L->x = L->left + L->indent;
    L->line_h = font_height(L->font) + 4;
    L->line_empty = true;
    L->space_pending = false;
}

static item_t *add_item(lay_t *L, int type) {
    browser_t *b = L->b;
    if (b->nitems >= MAXITEMS) return 0;
    item_t *it = &b->items[b->nitems++];
    memset(it, 0, sizeof *it);
    it->type = (uint8_t)type;
    it->link = (int16_t)L->link;
    return it;
}

static void put_word(lay_t *L, const char *w, int n) {
    if (!n) return;
    char tmp[256];
    n = MIN(n, 255);
    memcpy(tmp, w, (size_t)n);
    tmp[n] = 0;
    int font = L->bold && L->font == F_BODY ? F_SEMI : L->font;
    int ww = text_width(font, tmp), sp = L->space_pending && !L->line_empty ? text_width(font, " ") : 0;
    if (!L->pre && L->x + sp + ww > L->right && !L->line_empty) { newline(L, 0); sp = 0; }
    L->x += sp;
    item_t *it = add_item(L, IT_TEXT);
    if (!it || L->b->pool_len + n >= POOL) return;
    it->font = (uint8_t)font;
    it->x = L->x; it->y = L->y; it->w = ww; it->h = font_height(font);
    it->color = L->link >= 0 ? T.accent : L->color;
    it->off = L->b->pool_len; it->len = n;
    memcpy(L->b->pool + L->b->pool_len, tmp, (size_t)n);
    L->b->pool_len += n;
    L->x += ww;
    L->line_h = MAX(L->line_h, font_height(font) + 4);
    L->line_empty = false;
    L->space_pending = false;
}

static void put_text(lay_t *L, const char *t, int n) {
    if (L->in_title) {
        int k = (int)strlen(L->b->title);
        for (int i = 0; i < n && k < 95; i++) L->b->title[k++] = t[i] == '\n' ? ' ' : t[i];
        L->b->title[k] = 0;
        return;
    }
    int i = 0;
    while (i < n) {
        if (L->pre && t[i] == '\n') { newline(L, 0); L->line_empty = false; newline(L, 0); L->line_empty = true; i++; continue; }
        if (t[i] == ' ' || t[i] == '\n' || t[i] == '\t' || t[i] == '\r') {
            if (L->pre && t[i] == ' ') { L->x += text_width(L->font, " "); i++; continue; }
            L->space_pending = true; i++; continue;
        }
        int j = i;
        while (j < n && t[j] != ' ' && t[j] != '\n' && t[j] != '\t' && t[j] != '\r') j++;
        put_word(L, t + i, j - i);
        i = j;
    }
}

static void decode_entities(char *s) {
    char *o = s;
    for (char *p = s; *p;) {
        if (*p == '&') {
            if (!strncmp(p, "&lt;", 4)) { *o++ = '<'; p += 4; continue; }
            if (!strncmp(p, "&gt;", 4)) { *o++ = '>'; p += 4; continue; }
            if (!strncmp(p, "&amp;", 5)) { *o++ = '&'; p += 5; continue; }
            if (!strncmp(p, "&quot;", 6)) { *o++ = '"'; p += 6; continue; }
            if (!strncmp(p, "&nbsp;", 6)) { *o++ = ' '; p += 6; continue; }
            if (!strncmp(p, "&copy;", 6)) { *o++ = (char)0xC2; *o++ = (char)0xA9; p += 6; continue; }
            if (p[1] == '#') {
                int v = 0; char *q = p + 2;
                while (*q >= '0' && *q <= '9') v = v * 10 + (*q++ - '0');
                if (*q == ';' && v >= 32 && v < 127) { *o++ = (char)v; p = q + 1; continue; }
            }
        }
        *o++ = *p++;
    }
    *o = 0;
}

static bool attr(const char *tag, int n, const char *name, char *out, size_t outn) {
    size_t nl = strlen(name);
    for (int i = 0; i + (int)nl < n; i++) {
        if ((i == 0 || tag[i - 1] == ' ') && !strncmp(tag + i, name, nl) && tag[i + (int)nl] == '=') {
            const char *v = tag + i + nl + 1;
            char q = (*v == '"' || *v == '\'') ? *v++ : ' ';
            size_t k = 0;
            while (v < tag + n && *v != q && *v != '>' && k + 1 < outn) out[k++] = *v++;
            out[k] = 0;
            decode_entities(out);
            return true;
        }
    }
    return false;
}

static void tag(lay_t *L, const char *t, int n) {
    bool close = t[0] == '/';
    if (close) { t++; n--; }
    char name[12];
    int k = 0;
    while (k < n && k < 11 && t[k] != ' ' && t[k] != '/' && t[k] != '>') { name[k] = (char)(t[k] | 0x20); k++; }
    name[k] = 0;
    int hlevel = (name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && !name[2]) ? name[1] - '0' : 0;
    if (!strcmp(name, "title")) { L->in_title = !close; return; }
    if (hlevel) {
        static const int hf[7] = { 0, F_TITLE, F_SUBTITLE, F_LARGE, F_SEMI, F_SEMI, F_SEMI };
        if (!close) { newline(L, L->y > 20 ? 14 : 0); L->font = hf[hlevel]; L->bold = false; L->line_h = font_height(L->font) + 6; }
        else { newline(L, 6); L->font = F_BODY; }
        return;
    }
    if (!strcmp(name, "p") || !strcmp(name, "div")) { newline(L, close ? 8 : (L->line_empty ? 0 : 8)); return; }
    if (!strcmp(name, "br")) { bool e = L->line_empty; L->line_empty = false; newline(L, e ? font_height(F_BODY) + 4 : 0); return; }
    if (!strcmp(name, "b") || !strcmp(name, "strong")) { L->bold = !close; return; }
    if (!strcmp(name, "pre") || !strcmp(name, "code")) {
        if (!strcmp(name, "pre")) newline(L, 6);
        L->pre = !close && !strcmp(name, "pre") ? true : (close && !strcmp(name, "pre") ? false : L->pre);
        L->color = !close ? (T.dark ? rgb(0xa5, 0xd6, 0xa7) : rgb(0x2e, 0x7d, 0x32)) : T.text;
        return;
    }
    if (!strcmp(name, "hr")) {
        newline(L, 8);
        item_t *it = add_item(L, IT_HR);
        if (it) { it->x = L->left; it->y = L->y; it->w = L->right - L->left; it->h = 1; it->link = -1; }
        L->y += 10;
        return;
    }
    if (!strcmp(name, "ul") || !strcmp(name, "ol")) {
        if (!close && L->list_depth < 7) { newline(L, 4); L->list_depth++; L->ordered[L->list_depth] = name[0] == 'o'; L->list_num[L->list_depth] = 0; L->indent += 28; }
        else if (close && L->list_depth > 0) { newline(L, 4); L->list_depth--; L->indent -= 28; L->x = L->left + L->indent; }
        return;
    }
    if (!strcmp(name, "li")) {
        if (close) { newline(L, 2); return; }
        newline(L, 2);
        item_t *it = add_item(L, IT_BULLET);
        if (it) {
            it->link = -1;
            it->x = L->x - 16; it->y = L->y + font_height(F_BODY) / 2 - 2; it->w = 5; it->h = 5; it->color = L->color;
            if (L->ordered[L->list_depth]) {
                char num[8];
                snprintf(num, sizeof num, "%d.", ++L->list_num[L->list_depth]);
                it->type = IT_TEXT; it->font = F_BODY; it->x = L->x - 20; it->y = L->y; it->w = text_width(F_BODY, num); it->h = font_height(F_BODY);
                it->off = L->b->pool_len; it->len = (int)strlen(num);
                if (L->b->pool_len + it->len < POOL) { memcpy(L->b->pool + L->b->pool_len, num, (size_t)it->len); L->b->pool_len += it->len; }
            }
        }
        return;
    }
    if (!strcmp(name, "a")) {
        if (close) { L->link = -1; return; }
        char href[192];
        if (attr(t, n, "href", href, sizeof href) && L->b->nlinks < MAXLINKS) {
            strlcpy(L->b->links[L->b->nlinks], href, 192);
            L->link = L->b->nlinks++;
        }
        return;
    }
    if (!strcmp(name, "img") && !close) {
        char src[192], ws[16], full[256];
        if (!attr(t, n, "src", src, sizeof src)) return;
        resolve(L->b->url, src, full, sizeof full);
        vnode_t *f = !strncmp(full, "file:", 5) ? vfs_lookup(full + 5, 0) : 0;
        surface_t *img = f && !f->dir ? qoi_decode_mem(f->data, f->size) : 0;
        int w = img ? img->w : 120, h = img ? img->h : 24;
        if (attr(t, n, "width", ws, sizeof ws)) { int v = 0; for (char *p = ws; *p >= '0' && *p <= '9'; p++) v = v * 10 + (*p - '0'); if (v > 0) { h = (int)((int64_t)h * v / w); w = v; } }
        if (w > L->right - L->left) { h = (int)((int64_t)h * (L->right - L->left) / w); w = L->right - L->left; }
        if (L->x + w > L->right && !L->line_empty) newline(L, 0);
        item_t *it = add_item(L, img ? IT_IMG : IT_BOX);
        if (!it) { surface_free(img); return; }
        it->x = L->x; it->y = L->y; it->w = w; it->h = h; it->img = img; it->color = T.text3;
        L->x += w + 4;
        L->line_h = MAX(L->line_h, h + 6);
        L->line_empty = false;
        return;
    }
}

static void layout(browser_t *b, int width) {
    free_items(b);
    b->title[0] = 0;
    b->layout_w = width;
    if (!b->src) return;
    lay_t L = { 0 };
    L.b = b;
    L.left = 32; L.right = width - 32;
    L.x = L.left; L.y = 20;
    L.font = F_BODY; L.color = T.text; L.link = -1;
    L.line_h = font_height(F_BODY) + 4;
    L.line_empty = true;
    const char *p = b->src;
    while (*p) {
        if (*p == '<') {
            if (!strncmp(p, "<!--", 4)) { const char *e = strstr(p, "-->"); p = e ? e + 3 : p + strlen(p); continue; }
            const char *e = p;
            while (*e && *e != '>') e++;
            if (!strncmp(p + 1, "script", 6) || !strncmp(p + 1, "style", 5)) {
                const char *end = strstr(e, p[1] == 's' && p[2] == 'c' ? "</script>" : "</style>");
                p = end ? end : e;
                continue;
            }
            tag(&L, p + 1, (int)(e - p - 1));
            p = *e ? e + 1 : e;
        } else {
            const char *e = p;
            while (*e && *e != '<') e++;
            int n = (int)(e - p);
            char *tmp = kmalloc((size_t)n + 1);
            if (tmp) {
                memcpy(tmp, p, (size_t)n);
                tmp[n] = 0;
                decode_entities(tmp);
                put_text(&L, tmp, (int)strlen(tmp));
                kfree(tmp);
            }
            p = e;
        }
    }
    newline(&L, 0);
    b->content_h = L.y + 40;
}

/* ------------------------------------------------------------------ navigation */

static void navigate(window_t *w, const char *url_in, bool record) {
    browser_t *b = w->state;
    char url[256];
    strlcpy(url, url_in, sizeof url);
    if (!strstr(url, "://") && strncmp(url, "file:", 5)) {
        char t[256];
        if (url[0] == '/') snprintf(t, sizeof t, "file:%s", url);
        else if (strstr(url, ".")) snprintf(t, sizeof t, "https://%s", url);
        else snprintf(t, sizeof t, "aurora://%s", url);
        strlcpy(url, t, sizeof url);
    }
    kfree(b->src);
    b->src = fetch(url);
    strlcpy(b->url, url, sizeof b->url);
    tf_set(&b->addr, url);
    b->addr_focus = false;
    b->scroll = 0;
    b->layout_w = 0;
    if (record) {
        if (b->hpos < HIST - 1) b->hpos++;
        else memmove(b->hist, b->hist + 1, sizeof b->hist[0] * (HIST - 1));
        strlcpy(b->hist[b->hpos], url, 256);
        b->hlen = b->hpos + 1;
    }
    kprintf("BROWSER: %s\n", url);
    wm_invalidate(w);
}

static void paint(window_t *w, surface_t *c) {
    browser_t *b = w->state;
    if (b->layout_w != c->w || b->laid_dark != (int)T.dark || b->laid_accent != (int)T.accent) { layout(b, c->w); b->laid_dark = T.dark; b->laid_accent = (int)T.accent; }
    snprintf(w->title, sizeof w->title, "%s - Browser", b->title[0] ? b->title : b->url);
    fill_rect(c, 0, 0, c->w, BAR_H, T.win_bg);
    ui_icon_button(c, 8, 8, 34, 32, "arrow_left", w->hover_hit == B_BACK, w->press_hit == B_BACK, b->hpos > 0);
    if (b->hpos > 0) hits_add(&w->hits, B_BACK, 8, 8, 34, 32);
    ui_icon_button(c, 44, 8, 34, 32, "arrow_right", w->hover_hit == B_FWD, w->press_hit == B_FWD, b->hpos < b->hlen - 1);
    if (b->hpos < b->hlen - 1) hits_add(&w->hits, B_FWD, 44, 8, 34, 32);
    ui_icon_button(c, 80, 8, 34, 32, "refresh", w->hover_hit == B_RELOAD, w->press_hit == B_RELOAD, true);
    hits_add(&w->hits, B_RELOAD, 80, 8, 34, 32);
    ui_icon_button(c, 116, 8, 34, 32, "home", w->hover_hit == B_HOME, w->press_hit == B_HOME, true);
    hits_add(&w->hits, B_HOME, 116, 8, 34, 32);
    tf_draw(c, &b->addr, F_BODY, 160, 8, c->w - 172, 32, b->addr_focus, "Type an address");
    hits_add(&w->hits, B_ADDR, 160, 8, c->w - 172, 32);
    fill_rect(c, 0, BAR_H, c->w, 1, T.divider);
    /* page */
    uint32_t page_bg = T.dark ? rgb(0x1c, 0x1e, 0x23) : rgb(255, 255, 255);
    int top = BAR_H + 1, vh = c->h - top;
    fill_rect(c, 0, top, c->w, vh, page_bg);
    b->scroll = CLAMP(b->scroll, 0, MAX(0, b->content_h - vh));
    clip_set(c, 0, top, c->w, vh);
    for (int i = 0; i < b->nitems; i++) {
        item_t *it = &b->items[i];
        int y = top + it->y - b->scroll;
        if (y + it->h < top || y > c->h) continue;
        switch (it->type) {
        case IT_TEXT: {
            char tmp[256];
            int n = MIN(it->len, 255);
            memcpy(tmp, b->pool + it->off, (size_t)n);
            tmp[n] = 0;
            uint32_t col = it->link >= 0 ? (it->link == b->hover_link ? T.accent_hover : T.accent) : (it->color == T.text3 ? T.text3 : it->color);
            text_draw(c, it->font, it->x, y, tmp, col);
            if (it->link >= 0) fill_rect(c, it->x, y + font_ascent(it->font) + 2, it->w, 1, col);
            break;
        }
        case IT_IMG: blit_scaled(c, it->img, it->x, y, it->w, it->h); break;
        case IT_BOX: stroke_round(c, it->x, y, it->w, it->h, 4, T.text3, 255); text_draw(c, F_SMALL, it->x + 6, y + 5, "picture", T.text3); break;
        case IT_HR: fill_rect(c, it->x, y, it->w, 1, T.divider); break;
        case IT_BULLET: fill_circle(c, it->x + 2, y + 2, 3, T.text2, 255); break;
        }
    }
    clip_set(c, 0, 0, c->w, c->h);
    ui_scrollbar(c, c->w - 8, top + 4, vh - 8, b->content_h, vh, b->scroll);
    hits_add(&w->hits, B_PAGE, 0, top, c->w, vh);
    if (b->hover_link >= 0 && b->hover_link < b->nlinks) {
        const char *u = b->links[b->hover_link];
        int tw = MIN(text_width(F_SMALL, u) + 16, c->w - 16);
        fill_round(c, 4, c->h - 26, tw, 22, 4, T.card, 255);
        stroke_round(c, 4, c->h - 26, tw, 22, 4, T.card_border, 255);
        text_draw_fit(c, F_SMALL, 12, c->h - 22, tw - 16, u, T.text2);
    }
}

static int link_at(browser_t *b, int lx, int ly) {
    int py = ly - BAR_H - 1 + b->scroll;
    if (ly <= BAR_H) return -1;
    for (int i = 0; i < b->nitems; i++) {
        item_t *it = &b->items[i];
        if (it->link >= 0 && lx >= it->x && lx < it->x + it->w + 4 && py >= it->y && py < it->y + it->h + 2) return it->link;
    }
    return -1;
}

static void click(window_t *w, int hit, int lx, int ly) {
    browser_t *b = w->state;
    (void)lx; (void)ly;
    if (hit != B_ADDR) b->addr_focus = false;
    if (hit == B_BACK && b->hpos > 0) { b->hpos--; navigate(w, b->hist[b->hpos], false); }
    else if (hit == B_FWD && b->hpos < b->hlen - 1) { b->hpos++; navigate(w, b->hist[b->hpos], false); }
    else if (hit == B_RELOAD) navigate(w, b->url, false);
    else if (hit == B_HOME) navigate(w, "aurora://home", true);
    else if (hit == B_ADDR) { if (!b->addr_focus) b->addr.all = b->addr.len > 0; b->addr_focus = true; b->addr.cur = b->addr.len; }
    wm_invalidate(w);
}

static void mouse(window_t *w, const event_t *ev, int lx, int ly) {
    browser_t *b = w->state;
    if (ev->type == EV_MOUSE_WHEEL) { b->scroll += ev->dy * 60; if (b->scroll < 0) b->scroll = 0; wm_invalidate(w); return; }
    int l = link_at(b, lx, ly);
    if (ev->type == EV_MOUSE_MOVE && l != b->hover_link) { b->hover_link = l; wm_invalidate(w); }
    else if (ev->type == EV_MOUSE_DOWN && ev->button == BTN_LEFT) b->press_link = l;
    else if (ev->type == EV_MOUSE_UP && l >= 0 && l == b->press_link) {
        char full[256];
        resolve(b->url, b->links[l], full, sizeof full);
        b->hover_link = -1;
        navigate(w, full, true);
    }
}

static void key(window_t *w, const event_t *ev) {
    browser_t *b = w->state;
    if (b->addr_focus) {
        if (ev->key == KEY_ENTER) navigate(w, b->addr.buf, true);
        else if (ev->key == KEY_ESC) { b->addr_focus = false; tf_set(&b->addr, b->url); }
        else tf_key(&b->addr, ev);
        wm_invalidate(w);
        return;
    }
    int vh = w->h - TITLE_H - BAR_H;
    if ((ev->mods & MOD_CTRL) && ev->key == 'l') { b->addr_focus = true; b->addr.cur = b->addr.len; b->addr.all = b->addr.len > 0; }
    else if (ev->key == KEY_F5) navigate(w, b->url, false);
    else if (ev->key == KEY_DOWN) b->scroll += 40;
    else if (ev->key == KEY_UP) b->scroll = MAX(0, b->scroll - 40);
    else if (ev->key == KEY_PGDN || ev->key == ' ') b->scroll += vh - 40;
    else if (ev->key == KEY_PGUP) b->scroll = MAX(0, b->scroll - (vh - 40));
    else if (ev->key == KEY_HOME) b->scroll = 0;
    else if (ev->key == KEY_END) b->scroll = b->content_h;
    else if (ev->key == KEY_BACKSPACE && b->hpos > 0) { b->hpos--; navigate(w, b->hist[b->hpos], false); return; }
    else return;
    wm_invalidate(w);
}

static void closed(window_t *w) {
    browser_t *b = w->state;
    free_items(b);
    kfree(b->src);
}

void browser_open(const char *url) {
    window_t *w = wm_find_app("browser");
    if (!w) {
        w = wm_open("browser", "Browser", "browser", 1000, 680);
        if (!w) return;
        browser_t *b = kzalloc(sizeof *b);
        if (!b) { wm_close(w); return; }
        w->state = b;
        b->hpos = -1;
        b->hover_link = b->press_link = -1;
        w->minw = 480; w->minh = 320;
        w->paint = paint; w->click = click; w->mouse = mouse; w->key = key; w->closed = closed;
    } else wm_focus(w);
    char u[256];
    if (url && url[0] == '/') snprintf(u, sizeof u, "file:%s", url); else strlcpy(u, url ? url : "aurora://home", sizeof u);
    navigate(w, u, true);
}

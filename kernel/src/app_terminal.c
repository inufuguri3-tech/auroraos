/* AuroraOS - Terminal: a small command shell over the AuroraOS file system */
#include "desktop.h"

#define MAXL 400
#define COLS 160

typedef struct {
    char lines[MAXL][COLS];
    uint32_t color[MAXL];
    int nlines, scroll;               /* scroll = lines up from the bottom */
    textfield_t in;
    vnode_t *cwd;
    char hist[16][256];
    int nhist, hpos;
} term_t;

#define C_FG  0xD8DEE9
#define C_DIM 0x8B95A7
#define C_OK  0x7FD9A8
#define C_DIR 0x6CB6FF
#define C_ERR 0xFF8A80
#define C_BG  0x141821

static void out(term_t *t, uint32_t color, const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    char *p = buf;
    for (;;) {
        char *nl = p;
        while (*nl && *nl != '\n') nl++;
        bool more = *nl == '\n';
        *nl = 0;
        if (t->nlines == MAXL) {
            memmove(t->lines, t->lines + 1, sizeof t->lines[0] * (MAXL - 1));
            memmove(t->color, t->color + 1, sizeof t->color[0] * (MAXL - 1));
            t->nlines--;
        }
        strlcpy(t->lines[t->nlines], p, COLS);
        t->color[t->nlines++] = color;
        if (*p) kprintf("TERM> %s\n", p);          /* mirrored to the serial log for tests */
        if (!more) break;
        p = nl + 1;
    }
}

static void prompt_str(term_t *t, char *b, size_t n) {
    char path[128];
    vfs_path(t->cwd, path, sizeof path);
    snprintf(b, n, "user@aurora:%s$ ", path);
}

static int split(char *line, char **argv, int max) {
    int argc = 0;
    char *p = line;
    while (*p && argc < max) {
        while (*p == ' ') p++;
        if (!*p) break;
        if (*p == '"') {
            argv[argc++] = ++p;
            while (*p && *p != '"') p++;
        } else {
            argv[argc++] = p;
            while (*p && *p != ' ') p++;
        }
        if (*p) *p++ = 0;
    }
    return argc;
}

static vnode_t *resolve(term_t *t, const char *path) {
    if (!strcmp(path, "~")) return vfs_lookup("/Home", 0);
    if (path[0] == '~' && path[1] == '/') { char b[256]; snprintf(b, sizeof b, "/Home%s", path + 1); return vfs_lookup(b, 0); }
    return vfs_lookup(path, t->cwd);
}

/* splits "a/b/c" into the parent folder and the last name */
static vnode_t *parent_of(term_t *t, const char *path, const char **name) {
    const char *slash = 0;
    for (const char *p = path; *p; p++) if (*p == '/') slash = p;
    if (!slash) { *name = path; return t->cwd; }
    *name = slash + 1;
    char dir[256];
    int k = (int)(slash - path);
    memcpy(dir, path, (size_t)k);
    dir[k] = 0;
    return resolve(t, k ? dir : "/");
}

static void cmd_help(term_t *t) {
    static const char *h[] = {
        "help                  show this list",
        "ls [folder]           list files",
        "cd <folder>           change folder (cd .. goes up, cd ~ goes home)",
        "pwd                   show the current folder",
        "cat <file>            print a file",
        "echo <text> [> file]  print text, or write it to a file (>> appends)",
        "mkdir <name>          create a folder",
        "touch <name>          create an empty file",
        "rm <name>             move a file or folder to the Trash",
        "mv <from> <to>        move or rename",
        "cp <from> <to>        copy a file",
        "open <file|app>       open a file or an app (e.g. open notes)",
        "date / uptime         show the date and time / time since start",
        "mem / disks           memory and disk information",
        "sysinfo / uname       about this computer",
        "theme light|dark      change the theme",
        "history / clear / exit",
    };
    for (unsigned i = 0; i < sizeof h / sizeof h[0]; i++) out(t, C_FG, "%s", h[i]);
}

static void run(window_t *w, term_t *t, char *line) {
    char *redir = 0;
    bool append = false;
    for (char *p = line; *p; p++)
        if (*p == '>') {
            append = p[1] == '>';
            *p = 0;
            redir = p + (append ? 2 : 1);
            while (*redir == ' ') redir++;
            char *e = redir + strlen(redir);
            while (e > redir && e[-1] == ' ') *--e = 0;
            break;
        }
    char *argv[16];
    int argc = split(line, argv, 16);
    if (!argc) return;
    const char *c = argv[0];
    if (!strcmp(c, "help")) cmd_help(t);
    else if (!strcmp(c, "clear") || !strcmp(c, "cls")) t->nlines = 0;
    else if (!strcmp(c, "exit")) { wm_close(w); return; }
    else if (!strcmp(c, "pwd")) { char p[200]; vfs_path(t->cwd, p, sizeof p); out(t, C_FG, "%s", p); }
    else if (!strcmp(c, "ls") || !strcmp(c, "dir")) {
        vnode_t *d = argc > 1 ? resolve(t, argv[1]) : t->cwd;
        if (!d) out(t, C_ERR, "ls: %s: no such file or folder", argv[1]);
        else if (!d->dir) out(t, C_FG, "%s", d->name);
        else {
            if (!d->child) out(t, C_DIM, "(empty)");
            for (vnode_t *n = d->child; n; n = n->next) {
                char sz[32];
                if (n->dir) snprintf(sz, sizeof sz, "<folder>"); else fmt_size(sz, sizeof sz, n->size);
                out(t, n->dir ? C_DIR : C_FG, "%-12s  %s%s", sz, n->name, n->dir ? "/" : "");
            }
        }
    } else if (!strcmp(c, "cd")) {
        vnode_t *d = resolve(t, argc > 1 ? argv[1] : "~");
        if (!d) out(t, C_ERR, "cd: %s: no such folder", argv[1]);
        else if (!d->dir) out(t, C_ERR, "cd: %s: not a folder", argv[1]);
        else t->cwd = d;
    } else if (!strcmp(c, "cat") || !strcmp(c, "type")) {
        if (argc < 2) { out(t, C_ERR, "usage: cat <file>"); return; }
        vnode_t *f = resolve(t, argv[1]);
        if (!f) out(t, C_ERR, "cat: %s: no such file", argv[1]);
        else if (f->dir) out(t, C_ERR, "cat: %s: is a folder", argv[1]);
        else if (f->rom || !strcmp(vfs_ext(f->name), "qoi")) out(t, C_DIM, "(%s is a picture, try: open \"%s\")", f->name, argv[1]);
        else {
            char *buf = kmalloc(f->size + 1);
            if (!buf) return;
            memcpy(buf, f->data, f->size);
            buf[f->size] = 0;
            char *p = buf;
            while (*p) {
                char *nl = p;
                while (*nl && *nl != '\n') nl++;
                bool more = *nl;
                *nl = 0;
                out(t, C_FG, "%s", p);
                if (!more) break;
                p = nl + 1;
            }
            kfree(buf);
        }
    } else if (!strcmp(c, "echo")) {
        char text[512] = "";
        for (int i = 1; i < argc; i++) {
            if (i > 1) strlcpy(text + strlen(text), " ", sizeof text - strlen(text));
            strlcpy(text + strlen(text), argv[i], sizeof text - strlen(text));
        }
        if (!redir) { out(t, C_FG, "%s", text); return; }
        const char *name;
        vnode_t *d = parent_of(t, redir, &name);
        vnode_t *f = d ? vfs_child(d, name) : 0;
        if (!f && d) f = vfs_create(d, name, false);
        if (!f || f->dir) { out(t, C_ERR, "echo: can't write to %s", redir); return; }
        size_t tl = strlen(text);
        uint32_t keep = append && !f->rom ? f->size : 0;
        char *buf = kmalloc(keep + tl + 2);
        if (!buf) return;
        if (keep) memcpy(buf, f->data, keep);
        memcpy(buf + keep, text, tl);
        buf[keep + tl] = '\n';
        vfs_write(f, buf, (uint32_t)(keep + tl + 1));
        kfree(buf);
    } else if (!strcmp(c, "mkdir") || !strcmp(c, "touch")) {
        if (argc < 2) { out(t, C_ERR, "usage: %s <name>", c); return; }
        const char *name;
        vnode_t *d = parent_of(t, argv[1], &name);
        if (!d || !vfs_create(d, name, c[0] == 'm')) out(t, C_ERR, "%s: can't create %s", c, argv[1]);
    } else if (!strcmp(c, "rm") || !strcmp(c, "del")) {
        if (argc < 2) { out(t, C_ERR, "usage: rm <name>"); return; }
        vnode_t *f = resolve(t, argv[1]);
        if (!f || f == vfs_root()) out(t, C_ERR, "rm: %s: no such file or folder", argv[1]);
        else if (vfs_is_inside(t->cwd, f)) out(t, C_ERR, "rm: can't remove the folder you are in");
        else { vfs_trash(f); out(t, C_DIM, "moved to the Trash"); }
    } else if (!strcmp(c, "mv") || !strcmp(c, "cp")) {
        if (argc < 3) { out(t, C_ERR, "usage: %s <from> <to>", c); return; }
        vnode_t *f = resolve(t, argv[1]);
        if (!f) { out(t, C_ERR, "%s: %s: no such file", c, argv[1]); return; }
        vnode_t *dest = resolve(t, argv[2]);
        vnode_t *dir; const char *name;
        if (dest && dest->dir) { dir = dest; name = f->name; }
        else dir = parent_of(t, argv[2], &name);
        if (!dir) { out(t, C_ERR, "%s: no such folder", c); return; }
        if (c[0] == 'm') { if (!vfs_move(f, dir, name)) out(t, C_ERR, "mv: can't move there"); }
        else {
            if (f->dir) { out(t, C_ERR, "cp: copying folders is not supported yet"); return; }
            vnode_t *n = vfs_child(dir, name);
            if (!n) n = vfs_create(dir, name, false);
            if (!n || n->dir || !vfs_write(n, f->data, f->size)) out(t, C_ERR, "cp: can't copy");
        }
    } else if (!strcmp(c, "open") || !strcmp(c, "start")) {
        if (argc < 2) { out(t, C_ERR, "usage: open <file|app>"); return; }
        vnode_t *f = resolve(t, argv[1]);
        if (f) { open_path(f); return; }
        for (int i = 0; i < app_count; i++)
            if (!strcmp(apps[i].id, argv[1]) || stristr(apps[i].name, argv[1]) == apps[i].name) { app_launch(apps[i].id); return; }
        out(t, C_ERR, "open: %s: no such file or app", argv[1]);
    } else if (!strcmp(c, "date")) {
        datetime_t d;
        rtc_read_local(&d);
        static const char *wd[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
        out(t, C_FG, "%s %d-%02d-%02d %02d:%02d:%02d (UTC%c%d:%02d)", wd[d.weekday], d.year, d.month, d.day, d.hour, d.minute, d.second,
            S.tz_min < 0 ? '-' : '+', (S.tz_min < 0 ? -S.tz_min : S.tz_min) / 60, (S.tz_min < 0 ? -S.tz_min : S.tz_min) % 60);
    } else if (!strcmp(c, "uptime")) {
        uint64_t s = uptime_ms() / 1000;
        out(t, C_FG, "up %lu h %lu min %lu s", s / 3600, (s / 60) % 60, s % 60);
    } else if (!strcmp(c, "mem")) {
        out(t, C_FG, "memory: %lu MB usable, kernel heap %lu MB free", mem_usable_mib(), heap_free_bytes() >> 20);
        char u[32]; fmt_size(u, sizeof u, vfs_used_bytes(0));
        out(t, C_FG, "files:  %s%s", u, vfs_persistent() ? " (saved on disk)" : " (in memory only)");
    } else if (!strcmp(c, "disks")) {
        if (!disk_count) out(t, C_DIM, "no hard disks");
        for (int i = 0; i < disk_count; i++) { char s[32]; fmt_size(s, sizeof s, disks[i].sectors * 512); out(t, C_FG, "%s  %s  %s", disks[i].name, s, disks[i].model); }
    } else if (!strcmp(c, "uname")) out(t, C_FG, "AuroraOS %s x86_64", AURORA_VERSION);
    else if (!strcmp(c, "whoami")) out(t, C_FG, "user");
    else if (!strcmp(c, "sysinfo")) {
        out(t, C_DIR, "    ##  ##     AuroraOS %s", AURORA_VERSION);
        out(t, C_DIR, "    ##  ##     kernel: AuroraOS (x86-64), written from scratch");
        out(t, C_OK,  "    ##  ##     firmware: %s, boot mode: %s", firmware_name(), boot_mode_name);
        out(t, C_OK,  "    ##  ##     memory: %lu MB, display: %dx%d", mem_usable_mib(), scr_w, scr_h);
        out(t, C_FG,  "               sound: %s", audio_present() ? "AC'97" : "none");
    } else if (!strcmp(c, "theme")) {
        if (argc > 1 && !strcmp(argv[1], "dark")) { S.dark = true; theme_apply(); }
        else if (argc > 1 && !strcmp(argv[1], "light")) { S.dark = false; theme_apply(); }
        else out(t, C_ERR, "usage: theme light|dark");
    } else if (!strcmp(c, "history")) {
        for (int i = 0; i < t->nhist; i++) out(t, C_FG, "%3d  %s", i + 1, t->hist[i]);
    } else out(t, C_ERR, "%s: command not found (type \"help\")", c);
}

static void paint(window_t *w, surface_t *c) {
    term_t *t = w->state;
    fill_rect(c, 0, 0, c->w, c->h, C_BG);
    int lh = font_height(F_BODY) + 3, cw = mono_cell(F_BODY);
    int rows = (c->h - 16) / lh;
    int total = t->nlines + 1;                 /* + the input line */
    t->scroll = CLAMP(t->scroll, 0, MAX(0, total - rows));
    int first = MAX(0, total - rows - t->scroll);
    int maxcols = MAX(10, (c->w - 24) / cw);
    for (int r = 0; r < rows && first + r < total; r++) {
        int i = first + r, y = 8 + r * lh;
        if (i < t->nlines) text_draw_mono(c, F_BODY, 12, y, t->lines[i], maxcols, t->color[i]);
        else {
            char pr[200];
            prompt_str(t, pr, sizeof pr);
            int pl = (int)strlen(pr);
            text_draw_mono(c, F_BODY, 12, y, pr, maxcols, C_OK);
            text_draw_mono(c, F_BODY, 12 + pl * cw, y, t->in.buf, maxcols - pl, C_FG);
            if (w == wm_active()) fill_rect(c, 12 + (pl + t->in.cur) * cw, y, 2, lh - 2, C_FG);
        }
    }
}

static void key(window_t *w, const event_t *ev) {
    term_t *t = w->state;
    if (ev->key == KEY_ENTER) {
        char pr[200], line[256];
        prompt_str(t, pr, sizeof pr);
        out(t, C_OK, "%s%s", pr, t->in.buf);
        strlcpy(line, t->in.buf, sizeof line);
        if (line[0]) {
            if (t->nhist == 16) { memmove(t->hist, t->hist + 1, sizeof t->hist[0] * 15); t->nhist--; }
            strlcpy(t->hist[t->nhist++], line, 256);
            kprintf("TERMINAL: %s\n", line);
        }
        t->hpos = t->nhist;
        tf_set(&t->in, "");
        t->scroll = 0;
        run(w, t, line);
        if (wm_find_app("terminal") == w || 1) wm_invalidate(w);
        return;
    }
    if (ev->key == KEY_UP || ev->key == KEY_DOWN) {
        if (!t->nhist) return;
        t->hpos = CLAMP(t->hpos + (ev->key == KEY_UP ? -1 : 1), 0, t->nhist);
        tf_set(&t->in, t->hpos < t->nhist ? t->hist[t->hpos] : "");
    } else if (ev->key == KEY_PGUP) t->scroll += 10;
    else if (ev->key == KEY_PGDN) t->scroll = MAX(0, t->scroll - 10);
    else if ((ev->mods & MOD_CTRL) && ev->key == 'l') t->nlines = 0;
    else if ((ev->mods & MOD_CTRL) && ev->key == 'c') { out(t, C_DIM, "^C"); tf_set(&t->in, ""); }
    else if ((ev->mods & MOD_CTRL) && ev->key == 'v' && clipboard) {
        for (const char *p = clipboard; *p && *p != '\n'; p++) { event_t e = { 0 }; e.type = EV_KEY_DOWN; e.ch = *p; tf_key(&t->in, &e); }
    } else if (ev->key == KEY_TAB) {
        /* complete a file name */
        char *word = t->in.buf + t->in.len;
        while (word > t->in.buf && word[-1] != ' ') word--;
        int wl = (int)(t->in.buf + t->in.len - word);
        vnode_t *match = 0;
        int count = 0;
        for (vnode_t *n = t->cwd->child; n; n = n->next) if (!strncmp(n->name, word, (size_t)wl)) { match = n; count++; }
        if (count == 1) {
            char rest[128];
            bool space = false;
            for (const char *p = match->name; *p; p++) if (*p == ' ') space = true;
            snprintf(rest, sizeof rest, "%s%s%s", space ? "\"" : "", match->name, space ? "\"" : "");
            t->in.len = (int)(word - t->in.buf);
            t->in.buf[t->in.len] = 0;
            strlcpy(t->in.buf + t->in.len, rest, sizeof t->in.buf - (size_t)t->in.len);
            t->in.len = (int)strlen(t->in.buf);
            t->in.cur = t->in.len;
        }
    } else if (!tf_key(&t->in, ev)) return;
    t->scroll = ev->key == KEY_PGUP || ev->key == KEY_PGDN ? t->scroll : 0;
    wm_invalidate(w);
}

static void mouse(window_t *w, const event_t *ev, int lx, int ly) {
    term_t *t = w->state;
    (void)lx; (void)ly;
    if (ev->type == EV_MOUSE_WHEEL) { t->scroll = MAX(0, t->scroll - ev->dy * 3); wm_invalidate(w); }
}

void terminal_open(void) {
    window_t *w = wm_open("terminal", "Terminal", "terminal", 820, 500);
    if (!w) return;
    term_t *t = kzalloc(sizeof *t);
    if (!t) { wm_close(w); return; }
    w->state = t;
    w->minw = 400; w->minh = 220;
    w->paint = paint; w->key = key; w->mouse = mouse;
    t->cwd = vfs_lookup("/Home", 0);
    out(t, C_DIR, "AuroraOS Terminal %s", AURORA_VERSION);
    out(t, C_DIM, "Type \"help\" to see the commands.");
    out(t, C_FG, "");
}

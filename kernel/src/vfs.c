/* AuroraOS - file system kept in memory, saved to a reserved area of the
 * installed disk ("userdata", located by the installer and passed on the
 * kernel command line as userdata=LBA:SECTORS). In live mode nothing is saved. */
#include "desktop.h"

static vnode_t *root;
static bool dirty;
static uint64_t dirty_since;
static disk_t *ud_disk;
static uint64_t ud_lba;
static uint32_t ud_sectors;
static bool loading;

#define UD_MAGIC "AURUSER1"
#define UD_EMPTY "AURUSER0"

vnode_t *vfs_root(void) { return root; }
bool vfs_persistent(void) { return ud_disk != 0; }
uint64_t vfs_capacity(void) { return (uint64_t)ud_sectors * 512; }

void vfs_touch(void) {
    if (loading) return;
    dirty = true;
    dirty_since = uptime_ms();
}

static vnode_t *node_new(const char *name, bool dir) {
    vnode_t *n = kzalloc(sizeof *n);
    if (!n) return 0;
    strlcpy(n->name, name, sizeof n->name);
    n->dir = dir;
    rtc_read_local(&n->mtime);
    return n;
}

vnode_t *vfs_child(vnode_t *dir, const char *name) {
    if (!dir || !dir->dir) return 0;
    for (vnode_t *c = dir->child; c; c = c->next) if (!strcmp(c->name, name)) return c;
    return 0;
}

static void link_child(vnode_t *dir, vnode_t *n) {
    /* keep folders first, then names in alphabetical order (case-insensitive) */
    n->parent = dir;
    vnode_t **pp = &dir->child;
    while (*pp) {
        vnode_t *c = *pp;
        if (n->dir && !c->dir) break;
        if (n->dir == c->dir) {
            const char *a = n->name, *b = c->name;
            int d = 0;
            for (; *a || *b; a++, b++) {
                char x = (*a >= 'A' && *a <= 'Z') ? *a + 32 : *a, y = (*b >= 'A' && *b <= 'Z') ? *b + 32 : *b;
                if (x != y) { d = x - y; break; }
            }
            if (d < 0) break;
        }
        pp = &c->next;
    }
    n->next = *pp;
    *pp = n;
}

static void unlink_child(vnode_t *n) {
    if (!n->parent) return;
    vnode_t **pp = &n->parent->child;
    while (*pp && *pp != n) pp = &(*pp)->next;
    if (*pp) *pp = n->next;
    n->parent = 0;
    n->next = 0;
}

static bool valid_name(const char *name) {
    if (!name[0] || !strcmp(name, ".") || !strcmp(name, "..")) return false;
    for (const char *p = name; *p; p++) if (*p == '/' || *p < ' ') return false;
    return true;
}

vnode_t *vfs_create(vnode_t *dir, const char *name, bool isdir) {
    if (!dir || !dir->dir || !valid_name(name) || vfs_child(dir, name)) return 0;
    vnode_t *n = node_new(name, isdir);
    if (!n) return 0;
    link_child(dir, n);
    vfs_touch();
    return n;
}

bool vfs_write(vnode_t *f, const void *data, uint32_t size) {
    if (!f || f->dir) return false;
    uint8_t *buf = 0;
    if (size) {
        buf = kmalloc(size);
        if (!buf) return false;
        memcpy(buf, data, size);
    }
    if (!f->rom) kfree(f->data);
    f->data = buf;
    f->size = size;
    f->rom = false;
    f->rom_name[0] = 0;
    rtc_read_local(&f->mtime);
    vfs_touch();
    return true;
}

static void free_tree(vnode_t *n) {
    while (n->child) { vnode_t *c = n->child; n->child = c->next; free_tree(c); }
    if (!n->rom) kfree(n->data);
    kfree(n);
}

void vfs_delete(vnode_t *n) {
    if (!n || n == root || !n->parent) return;
    unlink_child(n);
    free_tree(n);
    vfs_touch();
}

bool vfs_is_inside(vnode_t *n, vnode_t *dir) {
    for (; n; n = n->parent) if (n == dir) return true;
    return false;
}

bool vfs_move(vnode_t *n, vnode_t *dir, const char *newname) {
    if (!n || !dir || !dir->dir || n == root) return false;
    if (vfs_is_inside(dir, n)) return false;              /* no moving a folder into itself */
    const char *name = newname ? newname : n->name;
    if (!valid_name(name)) return false;
    vnode_t *same = vfs_child(dir, name);
    if (same && same != n) return false;
    unlink_child(n);
    if (newname) strlcpy(n->name, newname, sizeof n->name);
    link_child(dir, n);
    vfs_touch();
    return true;
}

/* moves to /Trash, renaming on a clash */
bool vfs_trash(vnode_t *n) {
    vnode_t *t = vfs_lookup("/Trash", 0);
    if (!t || !n || vfs_is_inside(n, t) == true) { vfs_delete(n); return true; }
    char name[64];
    strlcpy(name, n->name, sizeof name);
    for (int k = 2; vfs_child(t, name) && k < 100; k++) snprintf(name, sizeof name, "%s (%d)", n->name, k);
    return vfs_move(n, t, name);
}

void vfs_path(vnode_t *n, char *buf, size_t len) {
    if (!n || n == root) { strlcpy(buf, "/", len); return; }
    char tmp[256];
    tmp[0] = 0;
    for (; n && n != root; n = n->parent) {
        char t2[256];
        snprintf(t2, sizeof t2, "/%s%s", n->name, tmp);
        strlcpy(tmp, t2, sizeof tmp);
    }
    strlcpy(buf, tmp, len);
}

vnode_t *vfs_lookup(const char *path, vnode_t *cwd) {
    vnode_t *n = (path[0] == '/' || !cwd) ? root : cwd;
    char part[64];
    while (*path && n) {
        while (*path == '/') path++;
        if (!*path) break;
        int i = 0;
        while (*path && *path != '/' && i < 63) part[i++] = *path++;
        part[i] = 0;
        while (*path && *path != '/') path++;
        if (!strcmp(part, ".")) continue;
        if (!strcmp(part, "..")) { if (n->parent) n = n->parent; continue; }
        vnode_t *c = vfs_child(n, part);
        if (!c) {   /* case-insensitive fallback, handy in the terminal */
            for (vnode_t *k = n->child; k; k = k->next) if (stristr(k->name, part) == k->name && strlen(k->name) == strlen(part)) c = k;
        }
        n = c;
    }
    return n;
}

const char *vfs_ext(const char *name) {
    const char *dot = 0;
    for (const char *p = name; *p; p++) if (*p == '.') dot = p;
    return dot ? dot + 1 : "";
}

int vfs_count(vnode_t *dir) {
    int k = 0;
    for (vnode_t *c = dir ? dir->child : 0; c; c = c->next) k++;
    return k;
}

uint64_t vfs_used_bytes(vnode_t *n) {
    if (!n) n = root;
    uint64_t t = 80 + (n->rom ? strlen(n->rom_name) : n->size);
    for (vnode_t *c = n->child; c; c = c->next) t += vfs_used_bytes(c);
    return t;
}

/* ------------------------------------------------------------------ default contents */

static void put_text(const char *path, const char *text) {
    char dir[128];
    strlcpy(dir, path, sizeof dir);
    char *slash = 0;
    for (char *p = dir; *p; p++) if (*p == '/') slash = p;
    if (!slash) return;
    *slash = 0;
    vnode_t *d = vfs_lookup(dir[0] ? dir : "/", 0);
    vnode_t *f = vfs_create(d, slash + 1, false);
    if (f) vfs_write(f, text, (uint32_t)strlen(text));
}

static void put_rom(const char *path, const char *asset) {
    char dir[128];
    strlcpy(dir, path, sizeof dir);
    char *slash = 0;
    for (char *p = dir; *p; p++) if (*p == '/') slash = p;
    if (!slash) return;
    *slash = 0;
    const asset_t *a = asset_find(asset);
    vnode_t *f = vfs_create(vfs_lookup(dir, 0), slash + 1, false);
    if (!f || !a) return;
    f->rom = true;
    f->data = (uint8_t *)a->data;
    f->size = a->size;
    strlcpy(f->rom_name, asset, sizeof f->rom_name);
}

extern const char *default_files[][2];

static void seed(void) {
    static const char *dirs[] = { "/Home", "/Home/Desktop", "/Home/Documents", "/Home/Pictures", "/Home/Music",
                                  "/Home/Sites", "/Trash" };
    for (unsigned i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
        char parent[64]; strlcpy(parent, dirs[i], sizeof parent);
        char *s = parent; for (char *p = parent; *p; p++) if (*p == '/') s = p;
        *s = 0;
        vfs_create(vfs_lookup(parent[0] ? parent : "/", 0), dirs[i] + (s - parent) + 1, true);
    }
    for (int i = 0; default_files[i][0]; i++) put_text(default_files[i][0], default_files[i][1]);
    put_rom("/Home/Pictures/Aurora (light).qoi", "wall/light");
    put_rom("/Home/Pictures/Aurora (dark).qoi", "wall/dark");
    put_rom("/Home/Pictures/Lake at dusk.qoi", "photo/lake");
    put_rom("/Home/Pictures/Dunes.qoi", "photo/dunes");
    put_rom("/Home/Pictures/Night city.qoi", "photo/city");
}

/* ------------------------------------------------------------------ save / load */

typedef struct { uint8_t *buf; uint32_t len, cap; bool overflow; } wbuf_t;

static void wb(wbuf_t *w, const void *d, uint32_t n) {
    if (w->len + n > w->cap) { w->overflow = true; return; }
    memcpy(w->buf + w->len, d, n);
    w->len += n;
}

static void save_node(wbuf_t *w, vnode_t *n) {
    uint8_t type = n->dir ? 1 : (n->rom ? 3 : 2);
    uint8_t nl = (uint8_t)strlen(n->name);
    wb(w, &type, 1);
    wb(w, &nl, 1);
    wb(w, n->name, nl);
    wb(w, &n->mtime, sizeof n->mtime);
    if (n->dir) {
        uint32_t cnt = (uint32_t)vfs_count(n);
        wb(w, &cnt, 4);
        for (vnode_t *c = n->child; c; c = c->next) save_node(w, c);
    } else if (n->rom) {
        uint32_t l = (uint32_t)strlen(n->rom_name);
        wb(w, &l, 4);
        wb(w, n->rom_name, l);
    } else {
        wb(w, &n->size, 4);
        wb(w, n->data, n->size);
    }
}

bool vfs_save(void) {
    if (!ud_disk) { dirty = false; return false; }
    wbuf_t w = { 0 };
    w.cap = ud_sectors * 512;
    w.buf = kmalloc(w.cap);
    if (!w.buf) return false;
    uint32_t ver = 1, total = 0, ssize = sizeof(settings_t);
    wb(&w, UD_MAGIC, 8);
    wb(&w, &ver, 4);
    wb(&w, &total, 4);       /* patched below */
    wb(&w, &ssize, 4);
    wb(&w, &S, ssize);
    save_node(&w, root);
    if (w.overflow) { kfree(w.buf); kprintf("vfs: too much data to save\n"); notify("files", "Files", "Storage is full", "Your latest changes could not be saved."); dirty = false; return false; }
    memcpy(w.buf + 12, &w.len, 4);
    uint32_t secs = (w.len + 511) / 512;
    memset(w.buf + w.len, 0, secs * 512 - w.len);
    bool ok = disk_write(ud_disk, ud_lba, secs, w.buf);
    if (ud_disk->flush) ud_disk->flush(ud_disk);
    kfree(w.buf);
    dirty = false;
    kprintf("VFS: saved %u bytes %s\n", w.len, ok ? "ok" : "FAILED");
    return ok;
}

typedef struct { const uint8_t *p; uint32_t left; bool bad; } rbuf_t;

static bool rd(rbuf_t *r, void *d, uint32_t n) {
    if (n > r->left) { r->bad = true; return false; }
    memcpy(d, r->p, n);
    r->p += n; r->left -= n;
    return true;
}

static vnode_t *load_node(rbuf_t *r, int depth) {
    uint8_t type, nl;
    char name[64];
    if (depth > 32 || !rd(r, &type, 1) || !rd(r, &nl, 1) || nl > 63 || !rd(r, name, nl)) { r->bad = true; return 0; }
    name[nl] = 0;
    vnode_t *n = node_new(name, type == 1);
    if (!n) { r->bad = true; return 0; }
    rd(r, &n->mtime, sizeof n->mtime);
    uint32_t len = 0;
    if (!rd(r, &len, 4)) return n;
    if (type == 1) {
        for (uint32_t i = 0; i < len && !r->bad; i++) {
            vnode_t *c = load_node(r, depth + 1);
            if (c) link_child(n, c);
        }
    } else if (type == 3) {
        if (len > 39 || len > r->left) { r->bad = true; return n; }
        rd(r, n->rom_name, len);
        n->rom_name[len] = 0;
        const asset_t *a = asset_find(n->rom_name);
        if (a) { n->rom = true; n->data = (uint8_t *)a->data; n->size = a->size; }
    } else {
        if (len > r->left) { r->bad = true; return n; }
        n->data = len ? kmalloc(len) : 0;
        if (len && !n->data) { r->bad = true; return n; }
        rd(r, n->data, len);
        n->size = len;
    }
    return n;
}

static settings_t saved_settings;

static bool load_from(disk_t *d) {
    uint8_t *first = kmalloc(512);
    if (!first || !disk_read(d, ud_lba, 1, first)) { kfree(first); return false; }
    bool empty = !memcmp(first, UD_EMPTY, 8);
    bool full = !memcmp(first, UD_MAGIC, 8);
    uint32_t total = *(uint32_t *)(first + 12);
    kfree(first);
    if (!empty && !full) return false;
    ud_disk = d;
    if (empty) { kprintf("VFS: userdata area found (empty)\n"); return true; }
    if (total < 20 || total > ud_sectors * 512) { kprintf("VFS: userdata corrupt, starting fresh\n"); return true; }
    uint32_t secs = (total + 511) / 512;
    uint8_t *buf = kmalloc(secs * 512);
    if (!buf || !disk_read(d, ud_lba, secs, buf)) { kfree(buf); return true; }
    rbuf_t r = { buf + 16, total - 16, false };
    uint32_t ssize = 0;
    rd(&r, &ssize, 4);
    if (ssize == sizeof(settings_t)) rd(&r, &S, ssize);
    else if (ssize < r.left) { r.p += ssize; r.left -= ssize; }
    loading = true;
    vnode_t *n = load_node(&r, 0);
    loading = false;
    kfree(buf);
    if (n && n->dir && !r.bad) {
        free_tree(root);
        root = n;
        root->name[0] = 0;
        kprintf("VFS: loaded %u bytes from the disk\n", total);
    } else {
        if (n) free_tree(n);
        kprintf("VFS: userdata could not be read, keeping defaults\n");
    }
    return true;
}

void vfs_init(void) {
    rtc_offset_min = S.tz_min;          /* file times are local times */
    loading = true;
    root = node_new("", true);
    seed();
    loading = false;
    dirty = false;
    saved_settings = S;
    const char *c = cmdline_get(), *u = strstr(c, "userdata=");
    if (!u) { kprintf("VFS: live session, changes are kept in memory only\n"); return; }
    u += 9;
    uint64_t lba = 0; uint32_t cnt = 0;
    while (*u >= '0' && *u <= '9') lba = lba * 10 + (uint64_t)(*u++ - '0');
    if (*u == ':') u++;
    while (*u >= '0' && *u <= '9') cnt = cnt * 10 + (uint32_t)(*u++ - '0');
    ud_lba = lba; ud_sectors = cnt;
    if (!cnt) return;
    for (int i = 0; i < disk_count && !ud_disk; i++)
        if (disks[i].sectors > lba + cnt) load_from(&disks[i]);
    if (!ud_disk) kprintf("VFS: userdata area not found on any disk\n");
    saved_settings = S;
    dirty = false;
}

void vfs_tick(void) {
    if (memcmp(&saved_settings, &S, sizeof S)) { saved_settings = S; vfs_touch(); }
    if (dirty && uptime_ms() - dirty_since > 1500) vfs_save();
}

void vfs_flush(void) { if (dirty) vfs_save(); }

/* ------------------------------------------------------------------ open a file with the right app */

void open_path(vnode_t *n) {
    if (!n) return;
    if (n->dir) { files_open_at(n); return; }
    const char *e = vfs_ext(n->name);
    if (!strcmp(e, "qoi")) photos_open(n);
    else if (!strcmp(e, "tune")) media_open(n);
    else if (!strcmp(e, "html") || !strcmp(e, "htm")) { char p[200]; vfs_path(n, p, sizeof p); browser_open(p); }
    else notes_open(n);
}

/* AuroraOS kernel - writes a bootable AuroraOS system to a disk.
 *
 * Disk layout (MBR partitioning, works for both BIOS and UEFI):
 *   LBA 0         Limine BIOS boot sector + partition table
 *   LBA 8..62     Limine BIOS stage 2 (in the gap before the first partition)
 *   LBA 2048..    Partition 1, type 0xEF (EFI system partition), FAT32, active:
 *                   /EFI/BOOT/BOOTX64.EFI          Limine for UEFI
 *                   /boot/limine/limine-bios.sys   Limine for BIOS
 *                   /boot/limine/limine.conf       boot menu
 *                   /boot/kernel.elf               AuroraOS kernel
 */
#include "kernel.h"

#define PART_START   2048ULL
#define MAX_PART     (32ULL * 1024 * 1024 * 2)   /* 32 GiB in sectors */
#define MIN_DISK     (512ULL * 1024 * 2)          /* 512 MiB in sectors */
#define STAGE2_LOC   4096ULL                      /* byte offset of Limine stage 2 */

/* ---------------- tiny FAT32 image description ---------------- */

typedef struct node {
    const char *name;
    bool dir;
    const uint8_t *data;
    uint32_t size;
    struct node *parent;
    struct node *child[8];
    int nchild;
    uint32_t first_cluster, clusters;
    uint8_t *dirbuf;          /* directory contents, built before writing */
} node_t;

#define USERDATA_BYTES (16u * 1024 * 1024)
static node_t nodes[16];
static int nnodes;

static node_t *add_node(node_t *parent, const char *name, bool dir, const void *data, uint32_t size) {
    node_t *n = &nodes[nnodes++];
    memset(n, 0, sizeof *n);
    n->name = name; n->dir = dir; n->data = data; n->size = size; n->parent = parent;
    if (parent) parent->child[parent->nchild++] = n;
    return n;
}

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }

static char upc(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }

/* Build the 11-byte short name; returns true if an LFN entry is also needed. */
static bool short_name(const char *name, uint8_t out[11], int seq) {
    memset(out, ' ', 11);
    const char *dot = 0;
    for (const char *p = name; *p; p++) if (*p == '.') dot = p;
    size_t base_len = dot ? (size_t)(dot - name) : strlen(name);
    size_t ext_len = dot ? strlen(dot + 1) : 0;
    bool fits = base_len >= 1 && base_len <= 8 && ext_len <= 3;
    for (const char *p = name; *p; p++) {
        char c = *p;
        if (p == dot) continue;
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) fits = false;
    }
    if (fits) {
        for (size_t i = 0; i < base_len; i++) out[i] = (uint8_t)name[i];
        for (size_t i = 0; i < ext_len; i++) out[8 + i] = (uint8_t)dot[1 + i];
        return false;
    }
    int o = 0;
    for (size_t i = 0; i < base_len && o < 6; i++) {
        char c = upc(name[i]);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) out[o++] = (uint8_t)c;
    }
    out[o++] = '~';
    out[o++] = (uint8_t)('0' + seq);
    for (size_t i = 0, e = 8; i < ext_len && e < 11; i++) {
        char c = upc(dot[1 + i]);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) out[e++] = (uint8_t)c;
    }
    return true;
}

static uint8_t lfn_checksum(const uint8_t sn[11]) {
    uint8_t s = 0;
    for (int i = 0; i < 11; i++) s = (uint8_t)(((s & 1) << 7) + (s >> 1) + sn[i]);
    return s;
}

#define FAT_DATE ((uint16_t)(((2026 - 1980) << 9) | (1 << 5) | 1))

static void dir_entry(uint8_t *e, const uint8_t sn[11], uint8_t attr, uint32_t cluster, uint32_t size) {
    memset(e, 0, 32);
    memcpy(e, sn, 11);
    e[11] = attr;
    put16(e + 16, FAT_DATE);              /* creation date */
    put16(e + 18, FAT_DATE);              /* access date */
    put16(e + 20, (uint16_t)(cluster >> 16));
    put16(e + 24, FAT_DATE);              /* write date */
    put16(e + 26, (uint16_t)cluster);
    put32(e + 28, size);
}

/* Appends LFN + short entries for child c; returns number of 32-byte slots used. */
static int emit_entries(uint8_t *buf, node_t *c, int seq) {
    uint8_t sn[11];
    bool lfn = short_name(c->name, sn, seq);
    int slots = 0;
    if (lfn) {
        size_t len = strlen(c->name);
        int count = (int)((len + 12) / 13);
        uint8_t ck = lfn_checksum(sn);
        for (int k = count; k >= 1; k--) {
            uint8_t *e = buf + 32 * slots++;
            memset(e, 0, 32);
            e[0] = (uint8_t)(k | (k == count ? 0x40 : 0));
            e[11] = 0x0F;
            e[13] = ck;
            static const int pos[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
            for (int j = 0; j < 13; j++) {
                size_t idx = (size_t)(k - 1) * 13 + (size_t)j;
                uint16_t ch = idx < len ? (uint16_t)(unsigned char)c->name[idx] : (idx == len ? 0x0000 : 0xFFFF);
                put16(e + pos[j], ch);
            }
        }
    }
    dir_entry(buf + 32 * slots++, sn, c->dir ? 0x10 : 0x20, c->first_cluster, c->dir ? 0 : c->size);
    return slots;
}

/* ---------------- installer ---------------- */

static progress_fn report;
static char *errbuf;
static size_t errlen;

static bool fail(const char *msg) {
    snprintf(errbuf, errlen, "%s", msg);
    kprintf("install: ERROR: %s\n", msg);
    return false;
}

static bool write_zeros(disk_t *d, uint64_t lba, uint64_t count, int pct_from, int pct_to, const char *what) {
    static uint8_t *zero;
    if (!zero) zero = kalloc(128 * 512);
    if (!zero) return false;
    uint64_t done = 0;
    while (done < count) {
        uint32_t n = (uint32_t)MIN(count - done, 128);
        if (!disk_write(d, lba + done, n, zero)) return false;
        done += n;
        if (report && (done % 4096 == 0 || done == count))
            report(pct_from + (int)((pct_to - pct_from) * done / count), what);
    }
    return true;
}

bool install_to_disk(disk_t *d, progress_fn progress, char *err, size_t elen) {
    report = progress; errbuf = err; errlen = elen;
    nnodes = 0;

    const bootfile_t *efi = bootfile_find("BOOTX64.EFI");
    const bootfile_t *bsys = bootfile_find("limine-bios.sys");
    const bootfile_t *hdd = bootfile_find("limine-bios-hdd.bin");
    const bootfile_t *conf = bootfile_find("limine-installed.conf");
    const bootfile_t *kern = bootfile_find("kernel.elf");
    const bootfile_t *assets = bootfile_find("assets.bin");
    nnodes = 0;
    if (!efi || !bsys || !hdd || !conf || !kern) return fail("installation files are missing from the boot medium");
    if (d->sectors < MIN_DISK) return fail("the disk is too small (at least 512 MB is needed)");
    if (hdd->size <= 512 || hdd->size - 512 > 63 * 512 - STAGE2_LOC) return fail("unexpected Limine stage 2 size");

    /* ---- partition and FAT32 geometry ---- */
    uint64_t part_len = MIN(d->sectors - PART_START, MAX_PART) & ~2047ULL;
    uint32_t spc = part_len <= 16ULL * 1024 * 1024 ? 8 : (part_len <= 32ULL * 1024 * 1024 ? 16 : 32);
    uint32_t reserved = 32, nfats = 2;
    uint64_t tmp1 = part_len - reserved, tmp2 = (256ULL * spc + nfats) / 2;
    uint32_t fatsz = (uint32_t)((tmp1 + tmp2 - 1) / tmp2);
    uint64_t data_start = reserved + (uint64_t)nfats * fatsz;
    uint32_t total_clusters = (uint32_t)((part_len - data_start) / spc);
    uint32_t csize = spc * 512;
    kprintf("install: partition %lu sectors, %u sectors/cluster, FAT %u sectors, %u clusters\n",
            part_len, spc, fatsz, total_clusters);
    if (total_clusters < 65525) return fail("partition too small for FAT32");

    /* ---- file tree ---- */
    node_t *root = add_node(0, "", true, 0, 0);
    node_t *efidir = add_node(root, "EFI", true, 0, 0);
    node_t *efiboot = add_node(efidir, "BOOT", true, 0, 0);
    add_node(efiboot, "BOOTX64.EFI", false, efi->data, (uint32_t)efi->size);
    node_t *boot = add_node(root, "boot", true, 0, 0);
    node_t *lim = add_node(boot, "limine", true, 0, 0);
    add_node(lim, "limine-bios.sys", false, bsys->data, (uint32_t)bsys->size);
    /* the installed boot menu tells the kernel where the user data area is;
     * the numbers are fixed width so they can be filled in after allocation */
    static const char key[] = "cmdline: mode=installed";
    const char *cs = conf->data;
    const char *at = 0;
    for (size_t i = 0; i + sizeof key - 1 <= conf->size; i++) if (!memcmp(cs + i, key, sizeof key - 1)) { at = cs + i; break; }
    if (!at) return fail("the installed boot menu is not in the expected format");
    size_t pre = (size_t)(at - cs) + sizeof key - 1;
    static const char ud_fmt[] = " userdata=%010lu:%08u";
    size_t ud_len = 10 + 10 + 1 + 8;
    char *newconf = kalloc(conf->size + ud_len + 1);
    if (!newconf) return fail("out of memory");
    memcpy(newconf, cs, pre);
    memset(newconf + pre, ' ', ud_len);
    memcpy(newconf + pre + ud_len, cs + pre, conf->size - pre);
    uint32_t newconf_len = (uint32_t)(conf->size + ud_len);
    add_node(lim, "limine.conf", false, newconf, newconf_len);
    add_node(boot, "kernel.elf", false, kern->data, (uint32_t)kern->size);
    if (assets) {
        node_t *aur = add_node(boot, "aurora", true, 0, 0);
        add_node(aur, "assets.bin", false, assets->data, (uint32_t)assets->size);
    }
    node_t *boot_aur = 0;
    for (int i = 0; i < nnodes; i++) if (nodes[i].dir && !strcmp(nodes[i].name, "aurora")) boot_aur = &nodes[i];
    if (!boot_aur) boot_aur = add_node(boot, "aurora", true, 0, 0);
    /* space for the user's files and settings: data == NULL means "reserve only" */
    node_t *ud = add_node(boot_aur, "userdata.bin", false, 0, USERDATA_BYTES);

    /* ---- allocate clusters (contiguous, in node order) ---- */
    uint32_t next = 2;
    for (int i = 0; i < nnodes; i++) {
        node_t *n = &nodes[i];
        n->clusters = n->dir ? 1 : (uint32_t)MAX(1, (n->size + csize - 1) / csize);
        n->first_cluster = next;
        next += n->clusters;
    }
    uint32_t used = next - 2;

    {
        uint64_t ud_lba = PART_START + data_start + (uint64_t)(ud->first_cluster - 2) * spc;
        uint32_t ud_secs = ud->clusters * spc;
        char num[32];
        snprintf(num, sizeof num, ud_fmt, ud_lba, ud_secs);
        memcpy(newconf + pre, num, ud_len);
        kprintf("install: user data area at LBA %lu, %u sectors\n", ud_lba, ud_secs);
    }

    /* ---- build directory clusters ---- */
    for (int i = 0; i < nnodes; i++) {
        node_t *n = &nodes[i];
        if (!n->dir) continue;
        n->dirbuf = kalloc(csize);
        if (!n->dirbuf) return fail("out of memory");
        int slot = 0;
        uint8_t dot[11], dotdot[11];
        memset(dot, ' ', 11); dot[0] = '.';
        memset(dotdot, ' ', 11); dotdot[0] = '.'; dotdot[1] = '.';
        if (n == root) {
            uint8_t label[11];
            memcpy(label, "AURORAOS   ", 11);
            dir_entry(n->dirbuf, label, 0x08, 0, 0);
            slot++;
        } else {
            dir_entry(n->dirbuf + 32 * slot++, dot, 0x10, n->first_cluster, 0);
            uint32_t pc = n->parent == root ? 0 : n->parent->first_cluster;
            dir_entry(n->dirbuf + 32 * slot++, dotdot, 0x10, pc, 0);
        }
        for (int c = 0; c < n->nchild; c++)
            slot += emit_entries(n->dirbuf + 32 * slot, n->child[c], c + 1);
    }

    /* ---- 1. clear old partition tables (primary area and GPT backup) ---- */
    report(2, "Preparing the disk");
    if (!write_zeros(d, 0, PART_START, 2, 5, "Preparing the disk")) return fail("could not write to the disk");
    if (!write_zeros(d, d->sectors - 64, 64, 5, 6, "Preparing the disk")) return fail("could not write to the disk");

    /* ---- 2. FAT32 boot sector, FSInfo, backups ---- */
    report(8, "Creating the system partition");
    uint8_t *sec = kalloc(512 * 8);
    if (!sec) return fail("out of memory");
    uint32_t serial = (uint32_t)rdtsc();
    uint8_t *bs = sec;
    static const uint8_t jmp[3] = { 0xEB, 0x58, 0x90 };
    memcpy(bs, jmp, 3);
    memcpy(bs + 3, "AURORAOS", 8);
    put16(bs + 11, 512);
    bs[13] = (uint8_t)spc;
    put16(bs + 14, (uint16_t)reserved);
    bs[16] = (uint8_t)nfats;
    bs[21] = 0xF8;
    put16(bs + 24, 63);                     /* sectors per track */
    put16(bs + 26, 255);                    /* heads */
    put32(bs + 28, (uint32_t)PART_START);   /* hidden sectors */
    put32(bs + 32, (uint32_t)part_len);
    put32(bs + 36, fatsz);
    put32(bs + 44, 2);                      /* root cluster */
    put16(bs + 48, 1);                      /* FSInfo sector */
    put16(bs + 50, 6);                      /* backup boot sector */
    bs[64] = 0x80;
    bs[66] = 0x29;
    put32(bs + 67, serial);
    memcpy(bs + 71, "AURORAOS   ", 11);
    memcpy(bs + 82, "FAT32   ", 8);
    bs[510] = 0x55; bs[511] = 0xAA;
    uint8_t *fsi = sec + 512;
    put32(fsi, 0x41615252);
    put32(fsi + 484, 0x61417272);
    put32(fsi + 488, total_clusters - used);
    put32(fsi + 492, next);
    put32(fsi + 508, 0xAA550000);
    uint8_t *s2 = sec + 1024;               /* third boot sector, signature only */
    s2[510] = 0x55; s2[511] = 0xAA;
    if (!write_zeros(d, PART_START, reserved, 8, 10, "Creating the system partition")) return fail("disk write failed");
    if (!disk_write(d, PART_START, 3, sec) || !disk_write(d, PART_START + 6, 3, sec))
        return fail("could not write the partition boot sector");

    /* ---- 3. FATs: zero, then write the used entries ---- */
    for (uint32_t f = 0; f < nfats; f++)
        if (!write_zeros(d, PART_START + reserved + (uint64_t)f * fatsz, fatsz, 10 + f * 20, 30 + f * 20, "Creating the file system"))
            return fail("could not write the file allocation table");
    uint32_t fat_entries = next;
    uint32_t fat_sectors = (fat_entries * 4 + 511) / 512;
    uint32_t *fat = kalloc((size_t)fat_sectors * 512);
    if (!fat) return fail("out of memory");
    fat[0] = 0x0FFFFFF8; fat[1] = 0x0FFFFFFF;
    for (int i = 0; i < nnodes; i++) {
        node_t *n = &nodes[i];
        for (uint32_t c = 0; c < n->clusters; c++)
            fat[n->first_cluster + c] = (c + 1 == n->clusters) ? 0x0FFFFFFF : n->first_cluster + c + 1;
    }
    for (uint32_t f = 0; f < nfats; f++)
        if (!disk_write(d, PART_START + reserved + (uint64_t)f * fatsz, fat_sectors, fat))
            return fail("could not write the file allocation table");

    /* ---- 4. directories and files ---- */
    report(72, "Copying files");
    for (int i = 0; i < nnodes; i++) {
        node_t *n = &nodes[i];
        uint64_t lba = PART_START + data_start + (uint64_t)(n->first_cluster - 2) * spc;
        uint32_t bytes = n->clusters * csize;
        if (!n->dir && !n->data) bytes = csize;      /* reserved area: only the header is written */
        uint8_t *buf = kalloc(bytes);
        if (!buf) return fail("out of memory");
        if (!n->dir && !n->data) { memset(buf, 0, bytes); memcpy(buf, "AURUSER0", 8); }
        else if (n->dir) memcpy(buf, n->dirbuf, csize);
        else memcpy(buf, n->data, n->size);
        if (!disk_write(d, lba, bytes / 512, buf)) return fail("could not copy files to the disk");
        /* verify what was written */
        uint8_t *chk = kalloc(bytes);
        if (!chk || !disk_read(d, lba, bytes / 512, chk) || memcmp(chk, buf, bytes))
            return fail("verification of the copied files failed");
        kfree(chk);
        kfree(buf);
        report(72 + 18 * (i + 1) / nnodes, "Copying files");
    }

    /* ---- 5. MBR with Limine boot code, and Limine stage 2 ---- */
    report(92, "Installing the boot loader");
    uint8_t *mbr = kalloc(512);
    if (!mbr) return fail("out of memory");
    memcpy(mbr, hdd->data, 512);
    memset(mbr + 218, 0, 6);                 /* timestamp area, as on a fresh disk */
    uint64_t loc = STAGE2_LOC;
    memcpy(mbr + 0x1A4, &loc, 8);            /* where stage 2 lives */
    put32(mbr + 440, serial ^ 0x5A5A5A5A);   /* disk signature */
    put16(mbr + 444, 0);
    uint8_t *pe = mbr + 446;
    memset(pe, 0, 64);
    pe[0] = 0x80;                            /* active */
    pe[1] = 0xFE; pe[2] = 0xFF; pe[3] = 0xFF;  /* CHS start: use LBA */
    pe[4] = 0xEF;                            /* EFI system partition */
    pe[5] = 0xFE; pe[6] = 0xFF; pe[7] = 0xFF;
    put32(pe + 8, (uint32_t)PART_START);
    put32(pe + 12, (uint32_t)part_len);
    mbr[510] = 0x55; mbr[511] = 0xAA;

    uint32_t s2_bytes = (uint32_t)(hdd->size - 512);
    uint32_t s2_secs = (s2_bytes + 511) / 512;
    uint8_t *stage2 = kalloc((size_t)s2_secs * 512);
    if (!stage2) return fail("out of memory");
    memcpy(stage2, (const uint8_t *)hdd->data + 512, s2_bytes);
    if (!disk_write(d, STAGE2_LOC / 512, s2_secs, stage2)) return fail("could not write the boot loader");
    if (!disk_write(d, 0, 1, mbr)) return fail("could not write the master boot record");

    uint8_t *chk = kalloc(512);
    if (!chk || !disk_read(d, 0, 1, chk) || memcmp(chk, mbr, 512)) return fail("boot record verification failed");

    report(97, "Finishing");
    if (d->flush && !d->flush(d)) return fail("the disk did not confirm that data was saved");
    report(100, "Done");
    kprintf("install: complete on %s (%s)\n", d->name, d->model);
    return true;
}

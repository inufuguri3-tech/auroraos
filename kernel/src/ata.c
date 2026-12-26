/* AuroraOS kernel - legacy IDE/ATA disks, PIO mode with LBA48 */
#include "kernel.h"

void ata_copy_string(char *dst, const uint16_t *src, int words);

typedef struct { uint16_t io, ctrl; bool slave; bool lba48; } ata_priv_t;
static ata_priv_t privs[4];
static int npriv;

#define ST_ERR 0x01
#define ST_DRQ 0x08
#define ST_DF  0x20
#define ST_BSY 0x80

static void delay400(uint16_t ctrl) { for (int i = 0; i < 4; i++) (void)inb(ctrl); }

static bool wait_not_busy(uint16_t io, uint32_t ms) {
    uint64_t end = uptime_ms() + ms;
    while (inb(io + 7) & ST_BSY) if (uptime_ms() > end) return false;
    return true;
}

static bool wait_drq(uint16_t io, uint32_t ms) {
    uint64_t end = uptime_ms() + ms;
    for (;;) {
        uint8_t s = inb(io + 7);
        if (s & (ST_ERR | ST_DF)) return false;
        if (!(s & ST_BSY) && (s & ST_DRQ)) return true;
        if (uptime_ms() > end) return false;
    }
}

static void setup_lba48(ata_priv_t *p, uint64_t lba, uint32_t count) {
    outb(p->io + 6, 0x40 | (p->slave ? 0x10 : 0));
    delay400(p->ctrl);
    outb(p->io + 2, (uint8_t)(count >> 8));
    outb(p->io + 3, (uint8_t)(lba >> 24));
    outb(p->io + 4, (uint8_t)(lba >> 32));
    outb(p->io + 5, (uint8_t)(lba >> 40));
    outb(p->io + 2, (uint8_t)count);
    outb(p->io + 3, (uint8_t)lba);
    outb(p->io + 4, (uint8_t)(lba >> 8));
    outb(p->io + 5, (uint8_t)(lba >> 16));
}

static bool ata_read(disk_t *d, uint64_t lba, uint32_t count, void *buf) {
    ata_priv_t *p = d->priv;
    if (!wait_not_busy(p->io, 5000)) return false;
    setup_lba48(p, lba, count);
    outb(p->io + 7, 0x24);  /* READ SECTORS EXT */
    uint16_t *w = buf;
    for (uint32_t s = 0; s < count; s++) {
        if (!wait_drq(p->io, 10000)) { kprintf("ata: read error lba %lu\n", lba + s); return false; }
        __asm__ volatile("rep insw" : "+D"(w), "+c"((uint64_t){256}) : "d"(p->io) : "memory");
    }
    return true;
}

static bool ata_flush(disk_t *d) {
    ata_priv_t *p = d->priv;
    outb(p->io + 6, 0x40 | (p->slave ? 0x10 : 0));
    outb(p->io + 7, 0xEA);  /* FLUSH CACHE EXT */
    return wait_not_busy(p->io, 30000) && !(inb(p->io + 7) & (ST_ERR | ST_DF));
}

static bool ata_write(disk_t *d, uint64_t lba, uint32_t count, const void *buf) {
    ata_priv_t *p = d->priv;
    if (!wait_not_busy(p->io, 5000)) return false;
    setup_lba48(p, lba, count);
    outb(p->io + 7, 0x34);  /* WRITE SECTORS EXT */
    const uint16_t *w = buf;
    for (uint32_t s = 0; s < count; s++) {
        if (!wait_drq(p->io, 10000)) { kprintf("ata: write error lba %lu\n", lba + s); return false; }
        __asm__ volatile("rep outsw" : "+S"(w), "+c"((uint64_t){256}) : "d"(p->io) : "memory");
    }
    return wait_not_busy(p->io, 10000) && !(inb(p->io + 7) & (ST_ERR | ST_DF));
}

static void probe_one(uint16_t io, uint16_t ctrl, bool slave) {
    outb(ctrl, 0x02);                         /* no interrupts */
    outb(io + 6, 0xA0 | (slave ? 0x10 : 0));
    delay400(ctrl);
    if (inb(io + 7) == 0xFF) return;          /* floating bus: no channel */
    outb(io + 2, 0); outb(io + 3, 0); outb(io + 4, 0); outb(io + 5, 0);
    outb(io + 7, 0xEC);                       /* IDENTIFY */
    delay400(ctrl);
    if (inb(io + 7) == 0) return;             /* no device */
    if (!wait_not_busy(io, 2000)) return;
    if (inb(io + 4) || inb(io + 5)) return;   /* ATAPI (CD/DVD) or SATA: not handled here */
    if (!wait_drq(io, 2000)) return;
    uint16_t id[256];
    for (int i = 0; i < 256; i++) id[i] = inw(io);
    if (npriv >= 4) return;
    ata_priv_t *p = &privs[npriv++];
    *p = (ata_priv_t){ io, ctrl, slave, (id[83] & (1 << 10)) != 0 };
    uint64_t sectors = p->lba48 ? (*(uint64_t *)&id[100]) : (*(uint32_t *)&id[60]);
    if (!p->lba48 || sectors == 0) { kprintf("ata: device without LBA48 ignored\n"); npriv--; return; }
    disk_t *d = disk_register();
    if (!d) return;
    ata_copy_string(d->model, &id[27], 20);
    if (!d->model[0]) snprintf(d->model, sizeof d->model, "IDE disk");
    d->sectors = sectors;
    d->read = ata_read; d->write = ata_write; d->flush = ata_flush;
    d->priv = p;
}

void ata_probe(void) {
    static const uint16_t ch[2][2] = { { 0x1F0, 0x3F6 }, { 0x170, 0x376 } };
    for (int c = 0; c < 2; c++)
        for (int s = 0; s < 2; s++)
            probe_one(ch[c][0], ch[c][1], s);
}

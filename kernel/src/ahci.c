/* AuroraOS kernel - AHCI (SATA) disks, polled DMA with a bounce buffer */
#include "kernel.h"

void ata_copy_string(char *dst, const uint16_t *src, int words);

typedef volatile struct {
    uint32_t clb, clbu, fb, fbu, is, ie, cmd, rsv0, tfd, sig, ssts, sctl, serr, sact, ci, sntf, fbs;
    uint32_t rsv1[11], vendor[4];
} hba_port_t;

typedef volatile struct {
    uint32_t cap, ghc, is, pi, vs, ccc_ctl, ccc_pts, em_loc, em_ctl, cap2, bohc;
    uint8_t rsv[0xA0 - 0x2C], vendor[0x100 - 0xA0];
    hba_port_t ports[32];
} hba_mem_t;

typedef struct {
    uint16_t flags;   /* CFL[4:0], A, W, P, R, B, C, rsv, PMP */
    uint16_t prdtl;
    uint32_t prdbc;
    uint32_t ctba, ctbau;
    uint32_t rsv[4];
} cmd_header_t;

typedef struct {
    uint32_t dba, dbau, rsv, dbc;
} prdt_t;

typedef struct {
    uint8_t cfis[64];
    uint8_t acmd[16];
    uint8_t rsv[48];
    prdt_t prdt[1];
} cmd_table_t;

#define BOUNCE_BYTES (128 * 512)

typedef struct {
    hba_port_t *port;
    cmd_header_t *clist;
    cmd_table_t *table;
    uint64_t table_phys;
    uint8_t *bounce;
    uint64_t bounce_phys;
} ahci_priv_t;

static ahci_priv_t privs[8];
static int npriv;

#define PxCMD_ST  (1u << 0)
#define PxCMD_FRE (1u << 4)
#define PxCMD_FR  (1u << 14)
#define PxCMD_CR  (1u << 15)
#define TFD_BSY 0x80
#define TFD_DRQ 0x08
#define TFD_ERR 0x01

static bool port_stop(hba_port_t *p) {
    p->cmd &= ~PxCMD_ST;
    uint64_t end = uptime_ms() + 600;
    while (p->cmd & PxCMD_CR) if (uptime_ms() > end) return false;
    p->cmd &= ~PxCMD_FRE;
    end = uptime_ms() + 600;
    while (p->cmd & PxCMD_FR) if (uptime_ms() > end) return false;
    return true;
}

static bool issue(ahci_priv_t *a, uint8_t command, uint64_t lba, uint32_t count, bool write, uint32_t bytes) {
    hba_port_t *p = a->port;
    uint64_t end = uptime_ms() + 2000;
    while (p->tfd & (TFD_BSY | TFD_DRQ)) if (uptime_ms() > end) { kprintf("ahci: port busy\n"); return false; }

    cmd_header_t *h = &a->clist[0];
    h->flags = (uint16_t)(5 | (write ? (1 << 6) : 0));   /* 5-dword FIS */
    h->prdtl = bytes ? 1 : 0;
    h->prdbc = 0;
    h->ctba = (uint32_t)a->table_phys;
    h->ctbau = (uint32_t)(a->table_phys >> 32);

    cmd_table_t *t = a->table;
    memset(t, 0, sizeof *t);
    if (bytes) {
        t->prdt[0].dba = (uint32_t)a->bounce_phys;
        t->prdt[0].dbau = (uint32_t)(a->bounce_phys >> 32);
        t->prdt[0].dbc = bytes - 1;
    }
    uint8_t *f = t->cfis;
    f[0] = 0x27;        /* host to device FIS */
    f[1] = 0x80;        /* command */
    f[2] = command;
    f[4] = (uint8_t)lba; f[5] = (uint8_t)(lba >> 8); f[6] = (uint8_t)(lba >> 16);
    f[7] = 0x40;        /* LBA mode */
    f[8] = (uint8_t)(lba >> 24); f[9] = (uint8_t)(lba >> 32); f[10] = (uint8_t)(lba >> 40);
    f[12] = (uint8_t)count; f[13] = (uint8_t)(count >> 8);

    p->is = 0xFFFFFFFF;
    __asm__ volatile("mfence" ::: "memory");
    p->ci = 1;
    end = uptime_ms() + 30000;
    for (;;) {
        if (!(p->ci & 1)) break;
        if (p->is & (1u << 30)) { kprintf("ahci: task file error, tfd=%x\n", p->tfd); return false; }
        if (uptime_ms() > end) { kprintf("ahci: command %x timed out\n", command); return false; }
    }
    if (p->tfd & TFD_ERR) { kprintf("ahci: error tfd=%x\n", p->tfd); return false; }
    return true;
}

static bool ahci_read(disk_t *d, uint64_t lba, uint32_t count, void *buf) {
    ahci_priv_t *a = d->priv;
    if (!issue(a, 0x25, lba, count, false, count * 512)) return false;   /* READ DMA EXT */
    memcpy(buf, a->bounce, (size_t)count * 512);
    return true;
}

static bool ahci_write(disk_t *d, uint64_t lba, uint32_t count, const void *buf) {
    ahci_priv_t *a = d->priv;
    memcpy(a->bounce, buf, (size_t)count * 512);
    return issue(a, 0x35, lba, count, true, count * 512);                /* WRITE DMA EXT */
}

static bool ahci_flush(disk_t *d) { return issue(d->priv, 0xEA, 0, 0, false, 0); }

static void port_init(hba_port_t *p, int portno) {
    if (npriv >= 8) return;
    if (!port_stop(p)) { kprintf("ahci: port %d would not stop\n", portno); return; }
    ahci_priv_t *a = &privs[npriv];
    uint64_t clb = pmm_alloc(1024, 1024), fb = pmm_alloc(256, 256);
    a->table_phys = pmm_alloc(sizeof(cmd_table_t), 128);
    a->bounce_phys = pmm_alloc(BOUNCE_BYTES, 4096);
    if (!clb || !fb || !a->table_phys || !a->bounce_phys) return;
    a->port = p;
    a->clist = phys_to_virt(clb);
    a->table = phys_to_virt(a->table_phys);
    a->bounce = phys_to_virt(a->bounce_phys);
    p->clb = (uint32_t)clb; p->clbu = (uint32_t)(clb >> 32);
    p->fb = (uint32_t)fb; p->fbu = (uint32_t)(fb >> 32);
    p->serr = 0xFFFFFFFF;
    p->is = 0xFFFFFFFF;
    p->ie = 0;
    p->cmd |= PxCMD_FRE;
    p->cmd |= PxCMD_ST;

    if (!issue(a, 0xEC, 0, 0, false, 512)) { kprintf("ahci: IDENTIFY failed on port %d\n", portno); return; }
    uint16_t *id = (uint16_t *)a->bounce;
    uint64_t sectors = *(uint64_t *)&id[100];
    if (!sectors) sectors = *(uint32_t *)&id[60];
    disk_t *d = disk_register();
    if (!d) return;
    npriv++;
    ata_copy_string(d->model, &id[27], 20);
    if (!d->model[0]) snprintf(d->model, sizeof d->model, "SATA disk");
    d->sectors = sectors;
    d->read = ahci_read; d->write = ahci_write; d->flush = ahci_flush;
    d->priv = a;
}

void ahci_probe(const pci_dev_t *pci) {
    bool io;
    uint64_t abar = pci_bar(pci, 5, &io);
    if (io || !abar) return;
    pci_enable_busmaster(pci);
    hba_mem_t *hba = map_mmio(abar, sizeof(hba_mem_t));
    if (!hba) return;
    hba->ghc |= (1u << 31);   /* AHCI enable */
    hba->ghc &= ~2u;          /* no interrupts, we poll */
    uint32_t pi = hba->pi;
    kprintf("ahci: controller at %lx, ports %x, version %x\n", abar, pi, hba->vs);
    for (int i = 0; i < 32; i++) {
        if (!(pi & (1u << i))) continue;
        hba_port_t *p = &hba->ports[i];
        uint32_t ssts = p->ssts;
        if ((ssts & 0xF) != 3 || ((ssts >> 8) & 0xF) != 1) continue;   /* no device / not active */
        if (p->sig != 0x00000101) continue;                             /* only plain SATA disks */
        port_init(p, i);
    }
}

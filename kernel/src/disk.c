/* AuroraOS kernel - block device registry and probing */
#include "kernel.h"

disk_t disks[MAX_DISKS];
int disk_count;

disk_t *disk_register(void) {
    if (disk_count >= MAX_DISKS) return 0;
    disk_t *d = &disks[disk_count];
    memset(d, 0, sizeof *d);
    snprintf(d->name, sizeof d->name, "disk%d", disk_count);
    disk_count++;
    return d;
}

#define CHUNK 128   /* sectors per driver call (64 KiB) */

bool disk_read(disk_t *d, uint64_t lba, uint32_t count, void *buf) {
    uint8_t *p = buf;
    while (count) {
        uint32_t n = MIN(count, CHUNK);
        if (lba + n > d->sectors) return false;
        if (!d->read(d, lba, n, p)) return false;
        lba += n; count -= n; p += (size_t)n * 512;
    }
    return true;
}

bool disk_write(disk_t *d, uint64_t lba, uint32_t count, const void *buf) {
    const uint8_t *p = buf;
    while (count) {
        uint32_t n = MIN(count, CHUNK);
        if (lba + n > d->sectors) return false;
        if (!d->write(d, lba, n, p)) return false;
        lba += n; count -= n; p += (size_t)n * 512;
    }
    return true;
}

/* Copy an ATA IDENTIFY string (byte-swapped words) and trim spaces. */
void ata_copy_string(char *dst, const uint16_t *src, int words) {
    int n = 0;
    for (int i = 0; i < words; i++) { dst[n++] = (char)(src[i] >> 8); dst[n++] = (char)src[i]; }
    dst[n] = 0;
    while (n > 0 && (dst[n - 1] == ' ' || dst[n - 1] == 0)) dst[--n] = 0;
    int s = 0;
    while (dst[s] == ' ') s++;
    if (s) memmove(dst, dst + s, (size_t)(n - s + 1));
}

void disk_probe_all(void) {
    static bool probed;
    if (probed) return;
    probed = true;
    disk_count = 0;
    static pci_dev_t devs[64];
    int n = pci_scan(devs, 64);
    bool have_ide = false;
    for (int i = 0; i < n; i++) {
        kprintf("pci %02x:%02x.%x %04x:%04x class %02x.%02x.%02x\n", devs[i].bus, devs[i].dev, devs[i].fn,
                devs[i].vendor, devs[i].device, devs[i].class_code, devs[i].subclass, devs[i].prog_if);
        if (devs[i].class_code == 0x01 && devs[i].subclass == 0x06 && devs[i].prog_if == 0x01)
            ahci_probe(&devs[i]);
        if (devs[i].class_code == 0x01 && devs[i].subclass == 0x01)
            have_ide = true;
    }
    if (have_ide) ata_probe();
    for (int i = 0; i < disk_count; i++)
        kprintf("%s: %s, %lu MiB\n", disks[i].name, disks[i].model, disks[i].sectors / 2048);
}

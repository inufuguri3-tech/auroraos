/* AuroraOS kernel - PCI configuration space (mechanism #1) */
#include "kernel.h"

static uint32_t addr(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) {
    return 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) | ((uint32_t)fn << 8) | (off & 0xFC);
}

uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) {
    outl(0xCF8, addr(bus, dev, fn, off));
    return inl(0xCFC);
}

void pci_write32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint32_t v) {
    outl(0xCF8, addr(bus, dev, fn, off));
    outl(0xCFC, v);
}

int pci_scan(pci_dev_t *out, int max) {
    int n = 0;
    for (int bus = 0; bus < 256; bus++)
        for (int dev = 0; dev < 32; dev++) {
            uint32_t id = pci_read32(bus, dev, 0, 0);
            if ((id & 0xFFFF) == 0xFFFF) continue;
            int fns = (pci_read32(bus, dev, 0, 0x0C) >> 16) & 0x80 ? 8 : 1;
            for (int fn = 0; fn < fns; fn++) {
                id = pci_read32(bus, dev, fn, 0);
                if ((id & 0xFFFF) == 0xFFFF) continue;
                uint32_t cls = pci_read32(bus, dev, fn, 0x08);
                if (n < max) {
                    out[n] = (pci_dev_t){ (uint8_t)bus, (uint8_t)dev, (uint8_t)fn,
                        (uint16_t)id, (uint16_t)(id >> 16),
                        (uint8_t)(cls >> 24), (uint8_t)(cls >> 16), (uint8_t)(cls >> 8) };
                }
                n++;
            }
        }
    return n < max ? n : max;
}

uint64_t pci_bar(const pci_dev_t *d, int bar, bool *is_io) {
    uint8_t off = 0x10 + bar * 4;
    uint32_t v = pci_read32(d->bus, d->dev, d->fn, off);
    if (v & 1) { *is_io = true; return v & ~3u; }
    *is_io = false;
    uint64_t a = v & ~0xFu;
    if (((v >> 1) & 3) == 2)  /* 64-bit BAR */
        a |= (uint64_t)pci_read32(d->bus, d->dev, d->fn, off + 4) << 32;
    return a;
}

void pci_enable_busmaster(const pci_dev_t *d) {
    uint32_t cmd = pci_read32(d->bus, d->dev, d->fn, 0x04);
    cmd |= 0x07;           /* I/O space + memory space + bus master */
    cmd &= ~(1u << 10);    /* interrupts stay enabled at the device; we poll */
    pci_write32(d->bus, d->dev, d->fn, 0x04, cmd);
}

bool pci_find(uint16_t vendor, uint16_t device, pci_dev_t *out) {
    static pci_dev_t devs[64];
    int n = pci_scan(devs, 64);
    for (int i = 0; i < n; i++)
        if (devs[i].vendor == vendor && devs[i].device == device) { *out = devs[i]; return true; }
    return false;
}

bool pci_find_class(uint8_t cls, uint8_t sub, pci_dev_t *out) {
    static pci_dev_t devs[64];
    int n = pci_scan(devs, 64);
    for (int i = 0; i < n; i++)
        if (devs[i].class_code == cls && devs[i].subclass == sub) { *out = devs[i]; return true; }
    return false;
}

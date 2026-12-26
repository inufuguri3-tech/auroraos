/* AuroraOS kernel - physical memory (bump allocator), MMIO mapping, TSC timer */
#include "kernel.h"
#include "limine.h"

uint64_t hhdm_offset;

#define MAX_REGIONS 32
static struct { uint64_t base, end; } regions[MAX_REGIONS];
static int region_count, cur_region;
static uint64_t cur_ptr;
static uint64_t usable_total;

void mem_init(void *memmap_response, uint64_t hhdm) {
    struct limine_memmap_response *mm = memmap_response;
    hhdm_offset = hhdm;
    for (uint64_t i = 0; i < mm->entry_count; i++) {
        struct limine_memmap_entry *e = mm->entries[i];
        if (e->type != LIMINE_MEMMAP_USABLE) continue;
        usable_total += e->length;
        uint64_t base = ALIGN_UP(e->base, 4096), end = e->base + e->length;
        if (base < 0x100000) base = 0x100000;          /* keep low memory untouched */
        if (end > 0x100000000ULL) end = 0x100000000ULL;  /* DMA-friendly: below 4 GiB */
        if (end <= base + 4096 || region_count >= MAX_REGIONS) continue;
        regions[region_count].base = base;
        regions[region_count].end = end;
        region_count++;
    }
    cur_region = 0;
    cur_ptr = region_count ? regions[0].base : 0;
    kprintf("mem: %lu MiB usable, %d allocator regions, HHDM at %lx\n", usable_total >> 20, region_count, hhdm);
}

uint64_t mem_usable_mib(void) { return usable_total >> 20; }

uint64_t pmm_alloc(size_t bytes, size_t align) {
    if (align < 16) align = 16;
    while (cur_region < region_count) {
        uint64_t p = ALIGN_UP(cur_ptr, align);
        if (p + bytes <= regions[cur_region].end) {
            cur_ptr = p + bytes;
            memset(phys_to_virt(p), 0, bytes);
            return p;
        }
        cur_region++;
        if (cur_region < region_count) cur_ptr = regions[cur_region].base;
    }
    kprintf("pmm: out of memory (wanted %lu bytes)\n", (uint64_t)bytes);
    return 0;
}

void *kalloc(size_t bytes) {
    uint64_t p = pmm_alloc(bytes, 16);
    return p ? phys_to_virt(p) : 0;
}

/* ---- page tables ---- */
#define PTE_P   (1ULL << 0)
#define PTE_W   (1ULL << 1)
#define PTE_PWT (1ULL << 3)
#define PTE_PCD (1ULL << 4)
#define PTE_PS  (1ULL << 7)
#define PTE_NX  (1ULL << 63)
#define PTE_ADDR 0x000FFFFFFFFFF000ULL

static uint64_t *next_table(uint64_t *table, int idx, bool *huge) {
    uint64_t e = table[idx];
    if (e & PTE_P) {
        if (e & PTE_PS) { *huge = true; return 0; }
        return phys_to_virt(e & PTE_ADDR);
    }
    uint64_t p = pmm_alloc(4096, 4096);
    if (!p) return 0;
    table[idx] = p | PTE_P | PTE_W;
    return phys_to_virt(p);
}

static bool map_page(uint64_t virt, uint64_t phys, uint64_t flags) {
    uint64_t cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    uint64_t *pml4 = phys_to_virt(cr3 & PTE_ADDR);
    bool huge = false;
    uint64_t *pdpt = next_table(pml4, (virt >> 39) & 511, &huge);
    if (huge) return true;
    if (!pdpt) return false;
    uint64_t *pd = next_table(pdpt, (virt >> 30) & 511, &huge);
    if (huge) return true;   /* already covered by a 1 GiB page */
    if (!pd) return false;
    uint64_t *pt = next_table(pd, (virt >> 21) & 511, &huge);
    if (huge) return true;   /* already covered by a 2 MiB page */
    if (!pt) return false;
    pt[(virt >> 12) & 511] = (phys & PTE_ADDR) | flags;
    __asm__ volatile("invlpg (%0)" :: "r"(virt) : "memory");
    return true;
}

void *map_mmio(uint64_t phys, size_t size) {
    uint64_t start = phys & ~0xFFFULL, end = ALIGN_UP(phys + size, 4096);
    for (uint64_t p = start; p < end; p += 4096)
        if (!map_page(p + hhdm_offset, p, PTE_P | PTE_W | PTE_PCD | PTE_PWT)) {
            kprintf("map_mmio: failed at %lx\n", p);
            return 0;
        }
    return phys_to_virt(phys);
}

/* ---- TSC timer, calibrated against PIT channel 2 ---- */
static uint64_t tsc_per_ms = 2000000;  /* fallback: assume 2 GHz */
static uint64_t tsc_boot;

void timer_init(void) {
    tsc_boot = rdtsc();
    uint8_t p61 = inb(0x61);
    outb(0x61, (p61 & ~0x02) | 0x01);     /* gate on, speaker off */
    outb(0x43, 0xB0);                      /* channel 2, lo/hi, mode 0 */
    uint16_t count = 11932;                /* 10 ms */
    outb(0x42, count & 0xFF);
    outb(0x42, count >> 8);
    uint8_t t = inb(0x61) & ~0x01;
    outb(0x61, t);
    outb(0x61, t | 0x01);                  /* restart the count */
    uint64_t t0 = rdtsc();
    uint64_t guard = 0;
    while (!(inb(0x61) & 0x20) && ++guard < 50000000ULL) {}
    uint64_t t1 = rdtsc();
    outb(0x61, p61);
    if (guard < 50000000ULL && t1 > t0) tsc_per_ms = (t1 - t0) / 10;
    if (tsc_per_ms < 100000) tsc_per_ms = 100000;
    kprintf("timer: TSC %lu kHz\n", tsc_per_ms);
}

void sleep_ms(uint32_t ms) {
    uint64_t end = rdtsc() + (uint64_t)ms * tsc_per_ms;
    while (rdtsc() < end) cpu_pause();
}

uint64_t uptime_ms(void) { return (rdtsc() - tsc_boot) / tsc_per_ms; }

/* ---- reboot: keyboard controller pulse, then triple fault ---- */
void reboot(void) {
    kprintf("reboot requested\n");
    for (int i = 0; i < 100000 && (inb(0x64) & 0x02); i++) {}
    outb(0x64, 0xFE);
    sleep_ms(200);
    outb(0xCF9, 0x02); outb(0xCF9, 0x06);  /* PCI reset control register */
    sleep_ms(200);
    struct { uint16_t l; uint64_t b; } __attribute__((packed)) z = { 0, 0 };
    __asm__ volatile("lidt %0; int3" :: "m"(z));
    hcf();
}

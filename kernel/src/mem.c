/* AuroraOS kernel - physical memory, kernel heap, MMIO mapping, TSC timer, power */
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

/* ---- kernel heap: first-fit block list with coalescing ----
 * Carved from the end of the largest low-memory region; pmm_alloc keeps
 * using the start of the regions for page tables and DMA buffers. */
typedef struct block {
    uint64_t size;            /* whole block including this header */
    uint64_t magic_free;      /* HEAP_MAGIC | 1 when free */
    struct block *next, *prev;
} block_t;
#define HEAP_MAGIC 0xA0A0A0A0B0B0B0B0ULL
static block_t *heap_first;
static uint64_t heap_size, heap_free;

void heap_init(void) {
    int best = -1;
    uint64_t best_len = 0;
    for (int i = 0; i < region_count; i++) {
        uint64_t len = regions[i].end - (i == cur_region ? ALIGN_UP(cur_ptr, 4096) : regions[i].base);
        if (i >= cur_region && len > best_len) { best_len = len; best = i; }
    }
    if (best < 0 || best_len < (24ULL << 20)) { kprintf("heap: not enough memory\n"); return; }
    uint64_t size = best_len - (16ULL << 20);       /* leave 16 MiB for DMA and page tables */
    if (size > (1536ULL << 20)) size = 1536ULL << 20;
    size &= ~0xFFFULL;
    uint64_t base = regions[best].end - size;
    regions[best].end = base;
    heap_first = phys_to_virt(base);
    heap_first->size = size;
    heap_first->magic_free = HEAP_MAGIC | 1;
    heap_first->next = heap_first->prev = 0;
    heap_size = heap_free = size;
    kprintf("heap: %lu MiB at %lx\n", size >> 20, base);
}

uint64_t heap_free_bytes(void) { return heap_free; }
uint64_t heap_total_bytes(void) { return heap_size; }

void *kmalloc(size_t bytes) {
    if (!heap_first) return 0;
    uint64_t need = ALIGN_UP(bytes + sizeof(block_t), 16);
    for (block_t *b = heap_first; b; b = b->next) {
        if (b->magic_free != (HEAP_MAGIC | 1) || b->size < need) continue;
        if (b->size - need >= sizeof(block_t) + 64) {     /* split */
            block_t *n = (block_t *)((uint8_t *)b + need);
            n->size = b->size - need;
            n->magic_free = HEAP_MAGIC | 1;
            n->next = b->next; n->prev = b;
            if (b->next) b->next->prev = n;
            b->next = n;
            b->size = need;
        }
        b->magic_free = HEAP_MAGIC;
        heap_free -= b->size;
        return b + 1;
    }
    kprintf("heap: out of memory (wanted %lu bytes, %lu free)\n", (uint64_t)bytes, heap_free);
    return 0;
}

void *kzalloc(size_t bytes) {
    void *p = kmalloc(bytes);
    if (p) memset(p, 0, bytes);
    return p;
}

void *kalloc(size_t bytes) { return kzalloc(bytes); }

void kfree(void *p) {
    if (!p) return;
    block_t *b = (block_t *)p - 1;
    if (b->magic_free != HEAP_MAGIC) { kprintf("heap: bad free %p\n", p); return; }
    b->magic_free = HEAP_MAGIC | 1;
    heap_free += b->size;
    if (b->next && b->next->magic_free == (HEAP_MAGIC | 1)) {   /* merge with next */
        block_t *n = b->next;
        b->size += n->size;
        b->next = n->next;
        if (n->next) n->next->prev = b;
    }
    if (b->prev && b->prev->magic_free == (HEAP_MAGIC | 1)) {   /* merge with previous */
        block_t *pv = b->prev;
        pv->size += b->size;
        pv->next = b->next;
        if (b->next) b->next->prev = pv;
    }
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

/* ---- power off: ACPI sleep-state ports used by QEMU and VirtualBox ---- */
void power_off(void) {
    kprintf("power off requested\n");
    outw(0x604, 0x2000);    /* QEMU (q35 / pc with recent machine types) */
    outw(0xB004, 0x2000);   /* Bochs and older QEMU */
    outw(0x4004, 0x3400);   /* VirtualBox */
    sleep_ms(500);
}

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

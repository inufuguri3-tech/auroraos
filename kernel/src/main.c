/* AuroraOS kernel - entry point (stage a: boot, framebuffer, boot screen) */
#include "kernel.h"
#include "limine.h"

__attribute__((used, section(".limine_requests_start")))
static volatile uint64_t requests_start[] = LIMINE_REQUESTS_START_MARKER;

__attribute__((used, section(".limine_requests")))
static volatile uint64_t base_revision[] = LIMINE_BASE_REVISION(3);

__attribute__((used, section(".limine_requests")))
static volatile struct limine_framebuffer_request fb_req = { .id = LIMINE_FRAMEBUFFER_REQUEST_ID, .revision = 0 };

__attribute__((used, section(".limine_requests")))
static volatile struct limine_memmap_request memmap_req = { .id = LIMINE_MEMMAP_REQUEST_ID, .revision = 0 };

__attribute__((used, section(".limine_requests")))
static volatile struct limine_firmware_type_request fw_req = { .id = LIMINE_FIRMWARE_TYPE_REQUEST_ID, .revision = 0 };

__attribute__((used, section(".limine_requests")))
static volatile struct limine_bootloader_info_request bl_req = { .id = LIMINE_BOOTLOADER_INFO_REQUEST_ID, .revision = 0 };

__attribute__((used, section(".limine_requests_end")))
static volatile uint64_t requests_end[] = LIMINE_REQUESTS_END_MARKER;

static const char *firmware_name(void) {
    if (!fw_req.response) return "unknown";
    switch (fw_req.response->firmware_type) {
    case LIMINE_FIRMWARE_TYPE_X86BIOS: return "BIOS";
    case LIMINE_FIRMWARE_TYPE_EFI32: return "UEFI (32-bit)";
    case LIMINE_FIRMWARE_TYPE_EFI64: return "UEFI (64-bit)";
    default: return "other";
    }
}

static uint64_t usable_memory_mib(void) {
    if (!memmap_req.response) return 0;
    uint64_t total = 0;
    for (uint64_t i = 0; i < memmap_req.response->entry_count; i++) {
        struct limine_memmap_entry *e = memmap_req.response->entries[i];
        if (e->type == LIMINE_MEMMAP_USABLE) total += e->length;
    }
    return total / (1024 * 1024);
}

/* The AuroraOS mark: four rounded panes arranged as a tilted aurora band. */
static void draw_logo(surface_t *s, int cx, int cy, int size) {
    int gap = size / 12, half = (size - gap) / 2, r = size / 10;
    uint32_t c1 = rgb(0x3d, 0xd6, 0xb5), c2 = rgb(0x4f, 0x9d, 0xff);
    uint32_t c3 = rgb(0x8a, 0x6c, 0xff), c4 = rgb(0x26, 0xb3, 0xe6);
    int x0 = cx - size / 2, y0 = cy - size / 2;
    fill_round_rect(s, x0, y0 + gap, half, half, r, c1);
    fill_round_rect(s, x0 + half + gap, y0, half, half, r, c2);
    fill_round_rect(s, x0, y0 + half + gap * 2, half, half, r, c4);
    fill_round_rect(s, x0 + half + gap, y0 + half + gap, half, half, r, c3);
}

void kmain(void) {
    serial_init();
    kprintf("\nAuroraOS kernel %s starting\n", AURORA_VERSION);

    if (!LIMINE_BASE_REVISION_SUPPORTED(base_revision)) {
        kprintf("FATAL: Limine base revision 3 not supported by bootloader\n");
        hcf();
    }
    if (bl_req.response)
        kprintf("Bootloader: %s %s\n", bl_req.response->name, bl_req.response->version);
    kprintf("Firmware: %s\n", firmware_name());
    kprintf("Usable memory: %lu MiB\n", usable_memory_mib());

    if (!fb_req.response || fb_req.response->framebuffer_count < 1) {
        kprintf("FATAL: no framebuffer\n");
        hcf();
    }
    struct limine_framebuffer *fb = fb_req.response->framebuffers[0];
    if (!fb_init(fb->address, fb->width, fb->height, fb->pitch, fb->bpp)) {
        kprintf("FATAL: unsupported framebuffer bpp=%u\n", fb->bpp);
        hcf();
    }
    kprintf("Framebuffer: %lux%lu, %u bpp\n", fb->width, fb->height, fb->bpp);

    draw_gradient(&screen, rgb(0x0b, 0x1a, 0x3a), rgb(0x1d, 0x4e, 0x7a));
    int cx = (int)screen.width / 2, cy = (int)screen.height / 2;
    int logo = (int)screen.height / 6;
    draw_logo(&screen, cx, cy - logo / 2, logo);

    const char *title = "AuroraOS";
    draw_text(&screen, cx - text_width(title, 6) / 2, cy + logo / 2 + 20, title, rgb(255, 255, 255), 6);

    char line[128];
    snprintf(line, sizeof line, "Kernel %s  |  %s  |  %lu MiB  |  %lux%lu",
             AURORA_VERSION, firmware_name(), usable_memory_mib(), fb->width, fb->height);
    draw_text(&screen, cx - text_width(line, 2) / 2, cy + logo / 2 + 90, line, rgb(0xc8, 0xd8, 0xf0), 2);

    const char *note = "Stage (a): boot test build";
    draw_text(&screen, cx - text_width(note, 2) / 2, (int)screen.height - 40, note, rgb(0x90, 0xa8, 0xc8), 2);

    kprintf("AURORAOS-BOOT-OK\n");
    for (;;) __asm__ volatile("hlt");
}

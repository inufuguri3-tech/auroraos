/* AuroraOS kernel - entry point */
#include "kernel.h"
#include "limine.h"

__attribute__((used, section(".limine_requests_start")))
static volatile uint64_t requests_start[] = LIMINE_REQUESTS_START_MARKER;

__attribute__((used, section(".limine_requests")))
static volatile uint64_t base_revision[] = LIMINE_BASE_REVISION(3);

#define REQ(type, name, ID) \
    __attribute__((used, section(".limine_requests"))) \
    static volatile struct type name = { .id = ID, .revision = 0 }

REQ(limine_framebuffer_request, fb_req, LIMINE_FRAMEBUFFER_REQUEST_ID);
REQ(limine_memmap_request, memmap_req, LIMINE_MEMMAP_REQUEST_ID);
REQ(limine_hhdm_request, hhdm_req, LIMINE_HHDM_REQUEST_ID);
REQ(limine_firmware_type_request, fw_req, LIMINE_FIRMWARE_TYPE_REQUEST_ID);
REQ(limine_bootloader_info_request, bl_req, LIMINE_BOOTLOADER_INFO_REQUEST_ID);
REQ(limine_module_request, mod_req, LIMINE_MODULE_REQUEST_ID);
REQ(limine_executable_cmdline_request, cmd_req, LIMINE_EXECUTABLE_CMDLINE_REQUEST_ID);
REQ(limine_executable_file_request, exe_req, LIMINE_EXECUTABLE_FILE_REQUEST_ID);

__attribute__((used, section(".limine_requests_end")))
static volatile uint64_t requests_end[] = LIMINE_REQUESTS_END_MARKER;

/* ---- boot information ---- */

#define MAX_BOOTFILES 16
static bootfile_t bootfiles[MAX_BOOTFILES];
static int nbootfiles;

const bootfile_t *bootfile_find(const char *name) {
    for (int i = 0; i < nbootfiles; i++)
        if (!strcmp(bootfiles[i].name, name)) return &bootfiles[i];
    return 0;
}

static void collect_bootfiles(void) {
    if (exe_req.response && exe_req.response->executable_file) {
        struct limine_file *f = exe_req.response->executable_file;
        bootfiles[nbootfiles++] = (bootfile_t){ "kernel.elf", f->address, f->size };
    }
    if (!mod_req.response) return;
    for (uint64_t i = 0; i < mod_req.response->module_count && nbootfiles < MAX_BOOTFILES; i++) {
        struct limine_file *f = mod_req.response->modules[i];
        bootfiles[nbootfiles++] = (bootfile_t){ f->string, f->address, f->size };
        kprintf("module: %s (%lu bytes)\n", f->string, f->size);
    }
}

const char *firmware_name(void) {
    if (!fw_req.response) return "unknown";
    switch (fw_req.response->firmware_type) {
    case LIMINE_FIRMWARE_TYPE_X86BIOS: return "BIOS";
    case LIMINE_FIRMWARE_TYPE_EFI32: return "UEFI (32-bit)";
    case LIMINE_FIRMWARE_TYPE_EFI64: return "UEFI (64-bit)";
    default: return "other";
    }
}

const char *cmdline_get(void) {
    return (cmd_req.response && cmd_req.response->cmdline) ? cmd_req.response->cmdline : "";
}

/* ---- boot screen ---- */

static void boot_screen(const char *mode) {
    draw_gradient(&screen, rgb(0x0b, 0x1a, 0x3a), rgb(0x1d, 0x4e, 0x7a));
    int cx = (int)screen.width / 2, cy = (int)screen.height / 2;
    int logo = (int)screen.height / 6;
    draw_logo(&screen, cx, cy - logo / 2, logo);
    const char *title = "AuroraOS";
    draw_text(&screen, cx - text_width(title, 6) / 2, cy + logo / 2 + 20, title, rgb(255, 255, 255), 6);

    char line[160];
    snprintf(line, sizeof line, "Kernel %s  |  %s  |  %lu MiB  |  %ux%u",
             AURORA_VERSION, firmware_name(), mem_usable_mib(), screen.width, screen.height);
    draw_text(&screen, cx - text_width(line, 2) / 2, cy + logo / 2 + 90, line, rgb(0xc8, 0xd8, 0xf0), 2);

    const char *note = !strcmp(mode, "installed")
        ? "Running from the hard disk. The desktop arrives in stage (c)."
        : "Running from the installation disc. The desktop arrives in stage (c).";
    draw_text(&screen, cx - text_width(note, 2) / 2, (int)screen.height - 40, note, rgb(0x90, 0xa8, 0xc8), 2);
}

static const char *boot_mode(void) {
    const char *c = cmdline_get();
    if (strstr(c, "mode=installer")) return "installer";
    if (strstr(c, "mode=installed")) return "installed";
    return "live";
}

void kmain(void) {
    serial_init();
    kprintf("\nAuroraOS kernel %s starting\n", AURORA_VERSION);
    idt_init();

    if (!LIMINE_BASE_REVISION_SUPPORTED(base_revision)) {
        kprintf("FATAL: Limine base revision 3 not supported by bootloader\n");
        hcf();
    }
    if (!memmap_req.response || !hhdm_req.response) { kprintf("FATAL: no memory map\n"); hcf(); }
    mem_init(memmap_req.response, hhdm_req.response->offset);
    timer_init();

    if (bl_req.response)
        kprintf("Bootloader: %s %s\n", bl_req.response->name, bl_req.response->version);
    kprintf("Firmware: %s\n", firmware_name());
    kprintf("Command line: %s\n", cmdline_get());

    if (!fb_req.response || fb_req.response->framebuffer_count < 1) { kprintf("FATAL: no framebuffer\n"); hcf(); }
    struct limine_framebuffer *fb = fb_req.response->framebuffers[0];
    if (!fb_init(fb->address, fb->width, fb->height, fb->pitch, fb->bpp)) {
        kprintf("FATAL: unsupported framebuffer bpp=%u\n", fb->bpp);
        hcf();
    }
    kprintf("Framebuffer: %lux%lu, %u bpp\n", fb->width, fb->height, fb->bpp);

    collect_bootfiles();
    kbd_init();

    const char *mode = boot_mode();
    kprintf("Boot mode: %s\n", mode);
    if (!strcmp(mode, "installer")) installer_run();   /* returns if the user cancels */

    boot_screen(!strcmp(mode, "installer") ? "live" : mode);
    kprintf("AURORAOS-BOOT-OK mode=%s\n", mode);
    for (;;) {
        int k = kbd_poll();
        if (k == KEY_F12) reboot();
        cpu_pause();
    }
}

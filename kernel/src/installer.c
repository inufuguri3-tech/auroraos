/* AuroraOS kernel - graphical setup program (keyboard driven) */
#include "kernel.h"

#define C_BG_TOP   rgb(0x0b, 0x1a, 0x3a)
#define C_BG_BOT   rgb(0x1d, 0x4e, 0x7a)
#define C_CARD     rgb(0xf6, 0xf8, 0xfb)
#define C_TEXT     rgb(0x1a, 0x1f, 0x2b)
#define C_MUTED    rgb(0x5a, 0x66, 0x78)
#define C_ACCENT   rgb(0x2f, 0x7d, 0xf6)
#define C_SEL      rgb(0xdc, 0xe9, 0xfd)
#define C_DANGER   rgb(0xc4, 0x2b, 0x1c)
#define C_LINE     rgb(0xd5, 0xdb, 0xe5)

static int cx0, cy0, cw, ch;   /* card rectangle */

static void card(const char *title, const char *step) {
    draw_gradient(&screen, C_BG_TOP, C_BG_BOT);
    cw = MIN(screen.w - 80, 900);
    ch = MIN(screen.h - 80, 560);
    cx0 = (screen.w - cw) / 2;
    cy0 = (screen.h - ch) / 2;
    blend_rect(&screen, cx0 + 6, cy0 + 10, cw, ch, rgb(0, 0, 0), 60);      /* soft shadow */
    fill_round(&screen, cx0, cy0, cw, ch, 16, C_CARD, 255);
    draw_logo(&screen, cx0 + 52, cy0 + 52, 40);
    text_draw(&screen, F_SEMI, cx0 + 90, cy0 + 32, "AuroraOS Setup", C_MUTED);
    text_draw(&screen, F_SMALL, cx0 + 90, cy0 + 54, step, C_MUTED);
    text_draw(&screen, F_TITLE, cx0 + 40, cy0 + 104, title, C_TEXT);
}

static void text(int x, int y, const char *t, uint32_t c) { text_draw(&screen, F_LARGE, cx0 + x, cy0 + y - 2, t, c); }

static void button(int x, int y, const char *label, bool primary) {
    int w = text_width(F_SEMI, label) + 48;
    fill_round(&screen, cx0 + x, cy0 + y, w, 44, 8, primary ? C_ACCENT : C_LINE, 255);
    text_draw(&screen, F_SEMI, cx0 + x + 24, cy0 + y + (44 - font_height(F_SEMI)) / 2, label, primary ? rgb(255, 255, 255) : C_TEXT);
}

static void footer(const char *hint) {
    fill_rect(&screen, cx0 + 1, cy0 + ch - 70, cw - 2, 1, C_LINE);
    text(40, ch - 44, hint, C_MUTED);
}

static void size_str(char *buf, size_t n, uint64_t sectors) {
    uint64_t mib = sectors / 2048;
    if (mib >= 10240) snprintf(buf, n, "%lu GB", mib / 1024);
    else if (mib >= 1024) snprintf(buf, n, "%lu.%lu GB", mib / 1024, (mib % 1024) * 10 / 1024);
    else snprintf(buf, n, "%lu MB", mib);
}

static void wait_enter(void) { for (;;) { int k = kbd_wait(); if (k == KEY_ENTER) return; } }

/* ---------- screens ---------- */

static bool screen_welcome(void) {
    kprintf("INSTALLER: screen=welcome\n");
    card("Welcome", "Step 1 of 4");
    text(40, 190, "This program installs AuroraOS on a hard disk of this computer.", C_TEXT);
    text(40, 220, "The whole disk you choose will be erased and used for AuroraOS.", C_TEXT);
    text(40, 270, "Tip: in VirtualBox, give the virtual machine a 40 GB hard disk.", C_MUTED);
    button(40, ch - 150, "Install AuroraOS  (Enter)", true);
    button(420, ch - 150, "Cancel  (Esc)", false);
    footer("Enter: continue    Esc: try AuroraOS without installing");
    for (;;) {
        int k = kbd_wait();
        if (k == KEY_ENTER) return true;
        if (k == KEY_ESC) return false;
    }
}

/* returns chosen disk index, or -1 to go back */
static int screen_disks(void) {
    int sel = 0;
    for (;;) {
        kprintf("INSTALLER: screen=disks count=%d\n", disk_count);
        card("Choose a disk", "Step 2 of 4");
        if (disk_count == 0) {
            text(40, 190, "No hard disk was found.", C_DANGER);
            text(40, 230, "In VirtualBox: power off the VM, open Settings > Storage,", C_TEXT);
            text(40, 260, "add a new hard disk (40 GB), then start the VM again.", C_TEXT);
            footer("Enter: restart the computer    Esc: back");
            for (;;) {
                int k = kbd_wait();
                if (k == KEY_ENTER) reboot();
                if (k == KEY_ESC) return -1;
            }
        }
        text(40, 180, "Select the disk where AuroraOS will be installed:", C_TEXT);
        for (int i = 0; i < disk_count; i++) {
            int y = 220 + i * 60;
            if (i == sel) fill_round(&screen, cx0 + 36, cy0 + y - 8, cw - 72, 52, 8, C_SEL, 255);
            char sz[32], line[96];
            size_str(sz, sizeof sz, disks[i].sectors);
            snprintf(line, sizeof line, "Disk %d   %s", i + 1, disks[i].model);
            text(56, y, line, C_TEXT);
            text(56, y + 22, sz, C_MUTED);
            if (disks[i].sectors < 512ULL * 2048) text(cw - 260, y, "too small", C_DANGER);
        }
        footer("Up/Down: select    Enter: continue    Esc: back");
        for (;;) {
            int k = kbd_wait();
            if (k == KEY_UP && sel > 0) { sel--; break; }
            if (k == KEY_DOWN && sel < disk_count - 1) { sel++; break; }
            if (k == KEY_ESC) return -1;
            if (k == KEY_ENTER) return sel;
        }
    }
}

static bool screen_confirm(disk_t *d) {
    kprintf("INSTALLER: screen=confirm\n");
    card("Ready to install", "Step 3 of 4");
    char sz[32], line[128];
    size_str(sz, sizeof sz, d->sectors);
    snprintf(line, sizeof line, "Disk: %s (%s)", d->model, sz);
    text(40, 190, line, C_TEXT);
    fill_round(&screen, cx0 + 40, cy0 + 236, cw - 80, 70, 8, rgb(0xfd, 0xe7, 0xe4), 255);
    text(60, 252, "ALL DATA ON THIS DISK WILL BE ERASED.", C_DANGER);
    text(60, 278, "This cannot be undone.", C_DANGER);
    button(40, ch - 150, "Install now  (Y)", true);
    button(340, ch - 150, "Back  (Esc)", false);
    footer("Y: erase the disk and install    Esc: back");
    for (;;) {
        int k = kbd_wait();
        if (k == 'y' || k == 'Y') return true;
        if (k == KEY_ESC) return false;
    }
}

static void progress(int pct, const char *what) {
    static int last = -1;
    if (pct == last) return;
    last = pct;
    int bx = cx0 + 40, by = cy0 + 250, bw = cw - 80;
    fill_rect(&screen, bx, by - 50, bw, 40, C_CARD);
    text_draw(&screen, F_LARGE, bx, by - 42, what, C_TEXT);
    char p[16];
    snprintf(p, sizeof p, "%d%%", pct);
    text_draw(&screen, F_LARGE, bx + bw - text_width(F_LARGE, p), by - 42, p, C_MUTED);
    fill_round(&screen, bx, by, bw, 14, 7, C_LINE, 255);
    if (pct > 0) fill_round(&screen, bx, by, MAX(14, bw * pct / 100), 14, 7, C_ACCENT, 255);
    kprintf("INSTALLER: progress %d%% %s\n", pct, what);
}

bool installer_run(void) {
    kprintf("INSTALLER: starting\n");
    clip_reset(&screen);
    card("Looking for disks...", "Please wait");
    disk_probe_all();
    kprintf("INSTALLER-READY\n");

    for (;;) {
        if (!screen_welcome()) { kprintf("INSTALLER: cancelled\n"); return false; }
        int idx;
        for (;;) {
            idx = screen_disks();
            if (idx < 0) break;
            if (disks[idx].sectors < 512ULL * 2048) continue;
            if (screen_confirm(&disks[idx])) break;
        }
        if (idx < 0) continue;

        disk_t *d = &disks[idx];
        kprintf("INSTALLER: screen=progress\n");
        card("Installing AuroraOS", "Step 4 of 4");
        text(40, 300, "Do not turn off the computer.", C_MUTED);
        char err[128] = "";
        bool ok = install_to_disk(d, progress, err, sizeof err);

        if (!ok) {
            kprintf("INSTALLER: screen=error\n");
            card("Installation failed", "Setup could not finish");
            text(40, 190, err, C_DANGER);
            text(40, 240, "Nothing else on this computer was changed.", C_TEXT);
            footer("Enter: back to the start");
            wait_enter();
            continue;
        }

        kprintf("AURORAOS-INSTALL-OK\n");
        kprintf("INSTALLER: screen=done\n");
        card("All done!", "AuroraOS is installed");
        text(40, 190, "AuroraOS was installed successfully.", C_TEXT);
        text(40, 240, "1. Remove the installation disc.", C_TEXT);
        text(40, 268, "   In VirtualBox: Devices > Optical Drives > Remove disk", C_MUTED);
        text(40, 300, "2. Press Enter to restart.", C_TEXT);
        button(40, ch - 150, "Restart now  (Enter)", true);
        footer("Enter: restart");
        wait_enter();
        reboot();
    }
    return true;
}

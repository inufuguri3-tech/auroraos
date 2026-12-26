/* AuroraOS kernel - interrupt descriptor table, exceptions and IRQ entry */
#include "kernel.h"

struct idt_entry {
    uint16_t off0, sel;
    uint8_t ist, flags;
    uint16_t off1;
    uint32_t off2, zero;
} __attribute__((packed));

struct int_frame {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8, rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t vector, err, rip, cs, rflags, rsp, ss;
};

static struct idt_entry idt[256] __attribute__((aligned(16)));
static uint16_t kernel_cs;
extern const uint64_t isr_table[48];
extern void isr_spurious(void);

static const char *exc_names[32] = {
    "Divide error", "Debug", "NMI", "Breakpoint", "Overflow", "Bound range", "Invalid opcode",
    "Device not available", "Double fault", "Coprocessor overrun", "Invalid TSS", "Segment not present",
    "Stack fault", "General protection fault", "Page fault", "Reserved", "x87 error", "Alignment check",
    "Machine check", "SIMD error", "Virtualization", "Control protection", "Reserved", "Reserved",
    "Reserved", "Reserved", "Reserved", "Reserved", "Hypervisor injection", "VMM communication",
    "Security", "Reserved",
};

void isr_handler(struct int_frame *f) {
    if (f->vector >= 32 && f->vector < 48) {
        irq_dispatch((int)f->vector - 32);
        return;
    }
    uint64_t cr2;
    __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    const char *name = f->vector < 32 ? exc_names[f->vector] : "Unexpected interrupt";
    kprintf("\n*** KERNEL PANIC: %s (vector %lu, error %lx)\n", name, f->vector, f->err);
    kprintf("RIP=%lx RSP=%lx CR2=%lx RFLAGS=%lx\n", f->rip, f->rsp, cr2, f->rflags);
    kprintf("RAX=%lx RBX=%lx RCX=%lx RDX=%lx RSI=%lx RDI=%lx\n", f->rax, f->rbx, f->rcx, f->rdx, f->rsi, f->rdi);
    if (screen.px) {
        clip_reset(&screen);
        fill_rect(&screen, 0, 0, screen.w, 120, rgb(0x60, 0x10, 0x18));
        char line[160];
        snprintf(line, sizeof line, "AuroraOS stopped: %s (vector %lu)", name, f->vector);
        draw_text_5x7(&screen, 24, 24, line, rgb(255, 255, 255), 3);
        snprintf(line, sizeof line, "RIP %lx   CR2 %lx   error %lx", f->rip, cr2, f->err);
        draw_text_5x7(&screen, 24, 70, line, rgb(255, 220, 220), 2);
    }
    hcf();
}

void idt_set(int vec, uint64_t a) {
    idt[vec] = (struct idt_entry){
        .off0 = (uint16_t)a, .sel = kernel_cs, .ist = 0, .flags = 0x8E,
        .off1 = (uint16_t)(a >> 16), .off2 = (uint32_t)(a >> 32), .zero = 0,
    };
}

void idt_init(void) {
    __asm__ volatile("mov %%cs, %0" : "=r"(kernel_cs));
    for (int i = 0; i < 48; i++) idt_set(i, isr_table[i]);
    idt_set(255, (uint64_t)isr_spurious);
    struct { uint16_t limit; uint64_t base; } __attribute__((packed)) idtr = { sizeof idt - 1, (uint64_t)idt };
    __asm__ volatile("lidt %0" :: "m"(idtr));
}

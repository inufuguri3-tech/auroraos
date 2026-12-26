/* AuroraOS kernel - legacy PIC, PIT timer and IRQ routing.
 * The keyboard (IRQ 1) and mouse (IRQ 12) handlers only queue raw bytes;
 * input.c decodes them. If interrupts turn out not to work, the system
 * falls back to polling the PS/2 controller. */
#include "kernel.h"

bool irq_enabled;
volatile uint64_t irq_ticks;

/* raw byte queues, filled by interrupt handlers */
#define QSIZE 256
volatile uint8_t kbd_q[QSIZE], mouse_q[QSIZE];
volatile uint32_t kbd_head, kbd_tail, mouse_head, mouse_tail;

static void q_push(volatile uint8_t *q, volatile uint32_t *head, volatile uint32_t *tail, uint8_t b) {
    uint32_t n = (*head + 1) % QSIZE;
    if (n == *tail) return;          /* full: drop */
    q[*head] = b;
    *head = n;
}

static void pic_eoi(int irq) {
    if (irq >= 8) outb(0xA0, 0x20);
    outb(0x20, 0x20);
}

void irq_dispatch(int irq) {
    switch (irq) {
    case 0:
        irq_ticks++;
        break;
    case 1:
        while (inb(0x64) & 1) {
            uint8_t st = inb(0x64);
            uint8_t b = inb(0x60);
            if (st & 0x20) q_push(mouse_q, &mouse_head, &mouse_tail, b);
            else q_push(kbd_q, &kbd_head, &kbd_tail, b);
        }
        break;
    case 12:
        while (inb(0x64) & 1) {
            uint8_t st = inb(0x64);
            uint8_t b = inb(0x60);
            if (st & 0x20) q_push(mouse_q, &mouse_head, &mouse_tail, b);
            else q_push(kbd_q, &kbd_head, &kbd_tail, b);
        }
        break;
    case 7: case 15: {
        /* possible spurious IRQ: check the in-service register */
        uint16_t port = irq == 7 ? 0x20 : 0xA0;
        outb(port, 0x0B);
        if (!(inb(port) & 0x80)) { if (irq == 15) outb(0x20, 0x20); return; }
        break;
    }
    default:
        break;
    }
    pic_eoi(irq);
}

static void lapic_route_extint(void) {
    uint32_t a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    if (!(d & (1u << 9))) return;              /* no local APIC */
    uint64_t base = rdmsr(0x1B);
    if (!(base & (1u << 11))) return;          /* APIC globally disabled: PIC goes straight to the CPU */
    if (base & (1u << 10)) {                   /* x2APIC mode */
        wrmsr(0x80F, 0x1FF);                   /* spurious vector 0xFF, APIC enabled */
        wrmsr(0x835, 0x700);                   /* LINT0: ExtINT */
        wrmsr(0x836, 0x400);                   /* LINT1: NMI */
        wrmsr(0x832, 0x10000);                 /* timer masked */
        return;
    }
    volatile uint32_t *lapic = map_mmio(base & 0xFFFFF000ULL, 0x1000);
    if (!lapic) return;
    lapic[0xF0 / 4] = 0x1FF;
    lapic[0x350 / 4] = 0x700;
    lapic[0x360 / 4] = 0x400;
    lapic[0x320 / 4] = 0x10000;
    lapic[0x340 / 4] = 0x10000;
    lapic[0x370 / 4] = 0x10000;
}

bool irq_init(void) {
    /* remap the two 8259 PICs to vectors 32..47 */
    outb(0x20, 0x11); io_wait(); outb(0xA0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait(); outb(0xA1, 0x28); io_wait();
    outb(0x21, 0x04); io_wait(); outb(0xA1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait(); outb(0xA1, 0x01); io_wait();
    /* unmask IRQ0 (timer), IRQ1 (keyboard), IRQ2 (cascade), IRQ12 (mouse) */
    outb(0x21, (uint8_t)~((1 << 0) | (1 << 1) | (1 << 2)));
    outb(0xA1, (uint8_t)~(1 << 4));

    /* PIT channel 0, square wave, 100 Hz */
    uint16_t div = 11932;
    outb(0x43, 0x36);
    outb(0x40, div & 0xFF);
    outb(0x40, div >> 8);

    lapic_route_extint();

    __asm__ volatile("sti");
    uint64_t start = irq_ticks;
    sleep_ms(120);
    if (irq_ticks - start < 3) {
        __asm__ volatile("cli");
        outb(0x21, 0xFF); outb(0xA1, 0xFF);
        irq_enabled = false;
        kprintf("irq: timer interrupts did not arrive; using polling\n");
        return false;
    }
    irq_enabled = true;
    kprintf("irq: PIC and 100 Hz timer running (%lu ticks in 120 ms)\n", irq_ticks - start);
    return true;
}

void cpu_idle(void) {
    if (!irq_enabled) { for (int i = 0; i < 200; i++) cpu_pause(); return; }
    __asm__ volatile("cli");
    if (kbd_head != kbd_tail || mouse_head != mouse_tail) { __asm__ volatile("sti"); return; }
    __asm__ volatile("sti; hlt");   /* sti takes effect after hlt starts: no lost wake-ups */
}

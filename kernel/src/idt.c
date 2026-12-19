#include "kernel.h"
#include "io.h"
#include "regs.h"

typedef struct __attribute__((packed)) {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  ist;
    uint8_t  type_attr;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t zero;
} idt_entry_t;

typedef struct __attribute__((packed)) {
    uint16_t limit;
    uint64_t base;
} idt_ptr_t;

static idt_entry_t idt[256];
static idt_ptr_t idt_ptr;

extern uint64_t isr_stub_table[48];
extern void isr128(void);
extern void isr_ignore(void);
extern long syscall_dispatch(regs_t *r);

static void idt_set_gate(int vec, uint64_t handler, uint8_t attr) {
    idt[vec].offset_low = (uint16_t)(handler & 0xFFFF);
    idt[vec].selector = 0x18;
    idt[vec].ist = 0;
    idt[vec].type_attr = attr;
    idt[vec].offset_mid = (uint16_t)((handler >> 16) & 0xFFFF);
    idt[vec].offset_high = (uint32_t)((handler >> 32) & 0xFFFFFFFF);
    idt[vec].zero = 0;
}

static void pic_remap(void) {
    outb(0x20, 0x11); io_wait();
    outb(0xA0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait();
    outb(0xA1, 0x28); io_wait();
    outb(0x21, 0x04); io_wait();
    outb(0xA1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait();
    outb(0xA1, 0x01); io_wait();

    outb(0x21, 0xF8);

    outb(0xA1, 0xEF);
}

static void pic_eoi(int irq) {
    if (irq >= 8) outb(0xA0, 0x20);
    outb(0x20, 0x20);
}

static uint64_t read_cr2(void) {
    uint64_t v;
    __asm__ volatile("mov %%cr2, %0" : "=r"(v));
    return v;
}

static const char *const exc_names[32] = {
    "Divide error", "Debug", "Non-maskable interrupt", "Breakpoint",
    "Overflow", "Bound range exceeded", "Invalid opcode", "Device not available",
    "Double fault", "Coprocessor segment overrun", "Invalid TSS", "Segment not present",
    "Stack-segment fault", "General protection fault", "Page fault", "Reserved",
    "x87 floating-point exception", "Alignment check", "Machine check", "SIMD floating-point exception",
    "Virtualization exception", "Control protection exception", "Reserved", "Reserved",
    "Reserved", "Reserved", "Reserved", "Reserved", "Hypervisor injection exception",
    "VMM communication exception", "Security exception", "Reserved"
};

static void exception_panic(regs_t *r) {
    cli();
    term_show_cursor(1);
    term_reset_region();
    term_printf("\n\033[1;31m*** PrefixKernel fatal exception %u: %s ***\033[0m\n",
                (unsigned)r->int_no,
                r->int_no < 32 ? exc_names[r->int_no] : "Unknown");
    term_printf("RIP=%p CS=%x RFLAGS=%p\n", (void *)r->rip, (unsigned)r->cs, (void *)r->rflags);
    term_printf("RAX=%p RBX=%p RCX=%p RDX=%p\n", (void *)r->rax, (void *)r->rbx, (void *)r->rcx, (void *)r->rdx);
    term_printf("RSI=%p RDI=%p RBP=%p RSP=%p\n", (void *)r->rsi, (void *)r->rdi, (void *)r->rbp, (void *)r->rsp);
    term_printf("ERR=%x CR2=%p\n", (unsigned)r->err_code, (void *)read_cr2());
    term_printf("System halted. Use the QEMU monitor to quit or reset.\n");
    for (;;) { cli(); hlt(); }
}

void interrupt_handler(regs_t *r) {
    uint64_t v = r->int_no;
    if (v == 128) {
        r->rax = (uint64_t)syscall_dispatch(r);
        return;
    }
    if (v >= 32 && v <= 47) {
        int irq = (int)v - 32;
        if (irq == 0) {
            timer_irq();
            pic_eoi(irq);
            if (sched_need_resched) {
                sched_need_resched = 0;
                schedule();
            }
            return;
        }
        if (irq == 1) {
            kbd_irq();
            pic_eoi(irq);
            return;
        }
        if (irq == 12) {
            mouse_irq();
            pic_eoi(irq);
            return;
        }
        if (irq == 7 || irq == 15) return;
        pic_eoi(irq);
        return;
    }
    if (v == 0xFE) return;
    exception_panic(r);
}

void idt_init(void) {
    memset(idt, 0, sizeof(idt));
    for (int i = 0; i < 256; i++) idt_set_gate(i, (uint64_t)isr_ignore, 0x8E);
    for (int i = 0; i < 48; i++) idt_set_gate(i, isr_stub_table[i], 0x8E);
    idt_set_gate(128, (uint64_t)isr128, 0x8E);
    idt_ptr.limit = (uint16_t)(sizeof(idt) - 1);
    idt_ptr.base = (uint64_t)&idt[0];
    pic_remap();
    __asm__ volatile("lidt %0" :: "m"(idt_ptr));

    for (int i = 0; i < 1000; i++) {
        if (!(inb(0x64) & 0x01)) break;
        (void)inb(0x60);
    }
    kbd_flush();
    sti();
}

#include "kestrel.h"

struct gdt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

struct idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  ist;
    uint8_t  type_attr;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t zero;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

extern uint64_t isr_stub_table[48];

static uint64_t gdt[3];
static struct idt_entry idt[256];
static volatile uint64_t ticks;

static const char *excep_name[32] = {
    "Divide by zero", "Debug", "NMI", "Breakpoint", "Overflow",
    "BOUND range", "Invalid opcode", "Device not available",
    "Double fault", "Coprocessor overrun", "Invalid TSS",
    "Segment not present", "Stack fault", "General protection",
    "Page fault", "Reserved", "x87 FP", "Alignment check",
    "Machine check", "SIMD FP", "Virtualization", "Control protection",
    "Reserved", "Reserved", "Reserved", "Reserved", "Reserved",
    "Reserved", "Hypervisor injection", "VMM comm", "Security", "Reserved"
};

void gdt_init(void)
{
    gdt[0] = 0;
    gdt[1] = 0x00209A0000000000ull;
    gdt[2] = 0x0000920000000000ull;
    struct gdt_ptr gp = { .limit = sizeof(gdt) - 1, .base = (uint64_t)(uintptr_t)gdt };
    __asm__ volatile("lgdt %0" :: "m"(gp));
    __asm__ volatile(
        "pushq $0x08\n"
        "leaq 1f(%%rip), %%rax\n"
        "pushq %%rax\n"
        "lretq\n"
        "1:\n"
        "movw $0x10, %%ax\n"
        "movw %%ax, %%ds\n"
        "movw %%ax, %%es\n"
        "movw %%ax, %%ss\n"
        "movw %%ax, %%fs\n"
        "movw %%ax, %%gs\n"
        ::: "rax"
    );
}

static void idt_set(int vec, uint64_t handler)
{
    idt[vec].offset_low  = (uint16_t)(handler & 0xFFFF);
    idt[vec].selector    = 0x08;
    idt[vec].ist         = 0;
    idt[vec].type_attr   = 0x8E; /* present, DPL0, interrupt gate */
    idt[vec].offset_mid  = (uint16_t)((handler >> 16) & 0xFFFF);
    idt[vec].offset_high = (uint32_t)(handler >> 32);
    idt[vec].zero        = 0;
}

void idt_init(void)
{
    memset(idt, 0, sizeof(idt));
    for (int i = 0; i < 48; i++)
        idt_set(i, isr_stub_table[i]);
    struct idt_ptr ip = { .limit = sizeof(idt) - 1, .base = (uint64_t)(uintptr_t)idt };
    __asm__ volatile("lidt %0" :: "m"(ip));
}

void pic_init(void)
{
    outb(0x20, 0x11);
    outb(0xA0, 0x11);
    outb(0x21, 0x20); /* master offset 32 */
    outb(0xA1, 0x28); /* slave  offset 40 */
    outb(0x21, 0x04);
    outb(0xA1, 0x02);
    outb(0x21, 0x01);
    outb(0xA1, 0x01);
    /* Unmask IRQ0 (PIT), IRQ1 (kbd), IRQ2 (cascade), IRQ12 (mouse) */
    outb(0x21, 0xF8);
    outb(0xA1, 0xEF);
}

void pic_eoi(uint8_t irq)
{
    if (irq >= 8) outb(0xA0, 0x20);
    outb(0x20, 0x20);
}

void pit_init(void)
{
    uint32_t div = 1193182 / PIT_HZ;
    outb(0x43, 0x36); /* ch0, lo/hi, mode 3 */
    outb(0x40, (uint8_t)(div & 0xFF));
    outb(0x40, (uint8_t)((div >> 8) & 0xFF));
    ticks = 0;
}

uint64_t pit_ticks(void) { return ticks; }
uint64_t uptime_ms(void) { return ticks * (1000 / PIT_HZ); }

static uint8_t cmos_read(uint8_t reg)
{
    outb(0x70, (uint8_t)(reg | 0x80)); /* also NMI disable */
    return inb(0x71);
}

static int bcd_bin(uint8_t v, int bcd)
{
    return bcd ? (int)((v >> 4) * 10 + (v & 0x0F)) : (int)v;
}

void rtc_read(int *h, int *m, int *s)
{
    /* Wait until update-in-progress clears (with timeout). */
    for (int i = 0; i < 10000; i++) {
        if ((cmos_read(0x0A) & 0x80) == 0) break;
    }
    uint8_t sec = cmos_read(0x00);
    uint8_t min = cmos_read(0x02);
    uint8_t hour = cmos_read(0x04);
    uint8_t b = cmos_read(0x0B);
    int bcd = (b & 0x04) == 0;
    int hour24 = (b & 0x02) != 0;
    int ss = bcd_bin(sec, bcd);
    int mm = bcd_bin(min, bcd);
    int hh;
    if (bcd && !hour24) {
        int pm = hour & 0x80;
        hh = bcd_bin(hour & 0x7F, 1);
        if (pm && hh < 12) hh += 12;
        if (!pm && hh == 12) hh = 0;
    } else {
        hh = bcd_bin(hour & (hour24 ? 0xFF : 0x7F), bcd);
        if (!hour24 && (hour & 0x80) && hh < 12) hh += 12;
        if (!hour24 && !(hour & 0x80) && hh == 12) hh = 0;
    }
    if (h) *h = hh;
    if (m) *m = mm;
    if (s) *s = ss;
}

void cpuid_vendor(char out[13])
{
    uint32_t a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0), "c"(0));
    memcpy(out + 0, &b, 4);
    memcpy(out + 4, &d, 4);
    memcpy(out + 8, &c, 4);
    out[12] = 0;
}

void cpuid_brand(char out[49])
{
    uint32_t a, b, c, d, max;
    memset(out, 0, 49);
    __asm__ volatile("cpuid" : "=a"(max), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000000), "c"(0));
    if (max < 0x80000004) {
        strcpy(out, "Unknown CPU");
        return;
    }
    for (uint32_t leaf = 0; leaf < 3; leaf++) {
        __asm__ volatile("cpuid"
                         : "=a"(a), "=b"(b), "=c"(c), "=d"(d)
                         : "a"(0x80000002 + leaf), "c"(0));
        memcpy(out + leaf * 16 + 0, &a, 4);
        memcpy(out + leaf * 16 + 4, &b, 4);
        memcpy(out + leaf * 16 + 8, &c, 4);
        memcpy(out + leaf * 16 + 12, &d, 4);
    }
    out[48] = 0;
    /* Trim leading spaces */
    char *p = out;
    while (*p == ' ') p++;
    if (p != out) memmove(out, p, strlen(p) + 1);
}

void panic(const char *fmt, ...)
{
    cpu_cli();
    kprintf("\n*** KERNEL PANIC ***\n");
    va_list ap;
    va_start(ap, fmt);
    kvprintf(fmt, ap);
    va_end(ap);
    kprintf("\n");
    if (fb_ready()) {
        fb_panic_fill(0x00180C0Cu);
        fb_text(24, 32, "KERNEL PANIC", 0x00E8A0A0u, TRANSPARENT);
        /* Message is already on serial; keep the screen clean and halt. */
        fb_text(24, 56, "System halted. See the serial log for details.", COL_TEXT_DIM, TRANSPARENT);
        fb_blit();
    }
    for (;;) cpu_hlt();
}

void isr_dispatch(regs_t *r)
{
    if (r->int_no < 32) {
        kprintf("[panic] exception %lu (%s) err=0x%lx rip=0x%lx cr2=",
                (unsigned long)r->int_no,
                r->int_no < 32 ? excep_name[r->int_no] : "?",
                (unsigned long)r->err,
                (unsigned long)r->rip);
        uint64_t cr2;
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
        kprintf("0x%lx rax=0x%lx rsp=0x%lx\n",
                (unsigned long)cr2, (unsigned long)r->rax, (unsigned long)r->rsp);
        if (fb_ready()) {
            char line[96];
            fb_panic_fill(0x00180C0Cu);
            fb_text(24, 28, "KERNEL PANIC", 0x00E8A0A0u, TRANSPARENT);
            const char *name = r->int_no < 32 ? excep_name[r->int_no] : "Unknown";
            fb_text(24, 56, name, COL_TEXT, TRANSPARENT);
            /* RIP */
            strcpy(line, "RIP  0x");
            utoa_hex(r->rip, line + strlen(line), 32, 16, 0);
            fb_text(24, 80, line, COL_TEXT_DIM, TRANSPARENT);
            strcpy(line, "ERR  0x");
            utoa_hex(r->err, line + strlen(line), 32, 4, 0);
            fb_text(24, 100, line, COL_TEXT_DIM, TRANSPARENT);
            strcpy(line, "CR2  0x");
            utoa_hex(cr2, line + strlen(line), 32, 16, 0);
            fb_text(24, 120, line, COL_TEXT_DIM, TRANSPARENT);
            strcpy(line, "RSP  0x");
            utoa_hex(r->rsp, line + strlen(line), 32, 16, 0);
            fb_text(24, 140, line, COL_TEXT_DIM, TRANSPARENT);
            fb_text(24, 180, "System halted.", COL_TEXT_MUTED, TRANSPARENT);
            fb_blit();
        }
        cpu_cli();
        for (;;) cpu_hlt();
    }

    uint8_t irq = (uint8_t)(r->int_no - 32);
    switch (irq) {
    case 0:
        ticks++;
        gui_tick();
        break;
    case 1:
        kbd_irq();
        break;
    case 12:
        mouse_irq();
        break;
    default:
        break;
    }
    pic_eoi(irq);
}

#include "kestrel.h"

void kestrel_reboot(void)
{
    kprintf("[kestrel] reboot\n");
    cpu_cli();
    /* Pulse the keyboard-controller reset line. */
    for (int i = 0; i < 100000; i++) {
        if ((inb(0x64) & 0x02) == 0) break;
    }
    outb(0x64, 0xFE);
    /* Triple-fault fallback */
    __asm__ volatile(
        "lidt (%0)\n"
        "int $0"
        :: "r"(&(struct { uint16_t l; uint64_t b; } __attribute__((packed))){0, 0})
    );
    for (;;) cpu_hlt();
}

void kestrel_poweroff(void)
{
    kprintf("[kestrel] poweroff\n");
    cpu_cli();
    /* QEMU / Bochs / VirtualBox ACPI-like shutdown ports */
    outw(0x604, 0x2000);
    outw(0xB004, 0x2000);
    outw(0x4004, 0x3400);
    /* If still running, halt. */
    for (;;) cpu_hlt();
}

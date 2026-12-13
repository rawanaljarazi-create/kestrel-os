/* KestrelOS 0.3.0 - power: ACPI first, then legacy fallbacks */
#include "kestrel.h"

void kestrel_reboot(void)
{
    kprintf("[kestrel] reboot\n");
    cpu_cli();
    acpi_reboot();                                   /* FADT RESET_REG */
    if (ps2_present()) {                             /* 8042 reset line */
        for (int i = 0; i < 100000; i++) if ((inb(0x64) & 0x02) == 0) break;
        outb(0x64, 0xFE);
        for (int i = 0; i < 100000; i++) (void)inb(0x80);
    }
    outb(0xCF9, 0x02); outb(0xCF9, 0x06);            /* PCI reset control (Intel/AMD chipsets) */
    for (int i = 0; i < 100000; i++) (void)inb(0x80);
    __asm__ volatile("lidt (%0)\n" "int $0" :: "r"(&(struct { uint16_t l; uint64_t b; } __attribute__((packed))){0, 0}));
    for (;;) cpu_hlt();
}

void kestrel_poweroff(void)
{
    kprintf("[kestrel] poweroff\n");
    cpu_cli();
    acpi_poweroff();                                 /* PM1a_CNT <- SLP_TYPa|SLP_EN from DSDT _S5 */
    kprintf("[kestrel] ACPI S5 unavailable/failed: trying QEMU/Bochs/VirtualBox ports\n");
    outw(0x604, 0x2000);
    outw(0xB004, 0x2000);
    outw(0x4004, 0x3400);
    for (;;) cpu_hlt();
}

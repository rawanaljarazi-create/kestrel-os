/* KestrelOS 0.3.0 - microkernel entry: bring up the core, then spawn isolated services */
#include "ipc_proto.h"

void kmain(uint64_t magic, uint64_t mb2)
{
    serial_init();
    kprintf("\n==================================================\n");
    kprintf("  %s %s  (%s)\n", KESTREL_NAME, KESTREL_VERSION, KESTREL_EDITION);
    kprintf("  HongMeng-inspired microkernel, x86_64\n");
    kprintf("==================================================\n");
    kprintf("[boot] multiboot2 magic=0x%x info=%p\n", (unsigned)magic, (void *)(uintptr_t)mb2);
    gdt_init(); idt_init(); pic_init(); pit_init();
    kprintf("[ukernel] GDT/IDT/PIC ready, PIT %d Hz\n", PIT_HZ);
    mm_init(magic, mb2);
    kprintf("[boot] firmware: %s via '%s'\n", boot_info()->uefi ? "UEFI" : "legacy BIOS", boot_info()->loader[0] ? boot_info()->loader : "?");
    acpi_init();
    apic_quiesce();
    fb_hw_init();
    if (!fb_hw_ready()) panic("no 32-bit linear framebuffer");
    ps2_init();
    pci_init();
    sched_init();
    ipc_init();
    kprintf("[ukernel] core ready: scheduler + IPC bus + capabilities. spawning services...\n");
    task_spawn("inputd", inputd_main, 0, CAP_IPC | CAP_INPUT_HW | CAP_COMPOSE, 32768);
    task_spawn("compositor", compositor_main, 0, CAP_IPC | CAP_FB | CAP_COMPOSE | CAP_NOTIFY | CAP_VFS | CAP_APPS | CAP_SYSMON, 131072);
    task_spawn("notifyd", notifyd_main, 0, CAP_IPC | CAP_COMPOSE, 32768);
    task_spawn("vfsd", vfsd_main, 0, CAP_IPC, 32768);
    task_spawn("appmgr", appmgr_main, 0, CAP_IPC | CAP_COMPOSE | CAP_NOTIFY | CAP_POWER, 32768);
    task_spawn("usbd", usbd_main, 0, CAP_IPC | CAP_INPUT_HW, 32768);
    task_spawn("sysmond", sysmond_main, 0, CAP_IPC | CAP_SYSINFO | CAP_NOTIFY | CAP_COMPOSE, 32768);
    kprintf("[ukernel] entering idle loop\n");
    cpu_sti();
    sched_idle_loop();
}

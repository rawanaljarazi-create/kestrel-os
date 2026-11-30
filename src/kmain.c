#include "kestrel.h"

void kmain(uint64_t magic, uint64_t mb2)
{
    serial_init();
    kprintf("\n========================================\n");
    kprintf("  %s %s\n", KESTREL_NAME, KESTREL_VERSION);
    kprintf("  from-scratch x86_64 kernel\n");
    kprintf("========================================\n");
    kprintf("[boot] serial COM1 ready\n");
    kprintf("[boot] multiboot2 magic=0x%x info=%p\n", (unsigned)magic, (void *)(uintptr_t)mb2);

    gdt_init();
    kprintf("[boot] GDT reloaded\n");
    idt_init();
    pic_init();
    pit_init();
    kprintf("[boot] IDT, PIC, PIT (100 Hz) ready\n");

    mm_init(magic, mb2);
    fb_init();
    if (!fb_ready()) {
        panic("no linear framebuffer — cannot start the desktop");
    }

    kbd_init();
    mouse_init();

    shell_init();
    gui_init();
    gui_render();

    kprintf("[boot] shell ready\n");
    kprintf("[boot] %s %s is up.\n", KESTREL_NAME, KESTREL_VERSION);

    cpu_sti();
    for (;;) {
        key_event_t kev;
        while (kbd_pop(&kev))
            gui_handle_key(&kev);

        mouse_event_t mev;
        while (mouse_pop(&mev))
            gui_handle_mouse(&mev);

        gui_render();
        cpu_hlt();
    }
}

/* KestrelOS microkernel: minimal hardware brokering (framebuffer + PS/2 rings).
   Drivers' policy (scancode decode, mouse packets, drawing) lives in user services. */
#include "kestrel.h"

static fb_info_t fbi;
static int fb_ok;
void fb_hw_init(void)
{
    const fb_info_t *m = mb2_fb();
    if (!m || !m->valid || !m->addr || m->bpp != 32) { fb_ok = 0; return; }
    fbi = *m; fb_ok = 1;
    mm_map_mmio(fbi.addr, (size_t)fbi.pitch * fbi.height);   /* GOP fb may live above 4 GiB */
    kprintf("[ukernel] framebuffer %ux%ux32 pitch %u @0x%lx R%u G%u B%u held for CAP_FB holders\n", fbi.width, fbi.height, fbi.pitch, (unsigned long)fbi.addr, fbi.red_shift, fbi.green_shift, fbi.blue_shift);
}
int fb_hw_ready(void) { return fb_ok; }
const fb_info_t *fb_hw_info(void) { return &fbi; }
uint32_t *fb_map(void)
{
    if (!cap_check(CAP_FB, "fb_map")) return 0;
    return fb_ok ? (uint32_t *)(uintptr_t)fbi.addr : 0;
}

static int ps2_ok;
#define RING 256
static volatile uint16_t ring[RING];
static volatile unsigned rr, rw;
void ps2_irq(void)
{
    if (!ps2_ok) return;
    for (int i = 0; i < 8; i++) {
        uint8_t st = inb(0x64);
        if (!(st & 1)) break;
        uint8_t b = inb(0x60);
        unsigned n = (rw + 1) % RING;
        if (n != rr) { ring[rw] = (uint16_t)(b | ((st & 0x20) ? 0x100 : 0)); rw = n; }
    }
}
int sys_input_drain(uint16_t *out, int max)
{
    if (!cap_check(CAP_INPUT_HW, "input_drain")) return -1;
    int n = 0;
    while (rr != rw && n < max) { out[n++] = ring[rr]; rr = (rr + 1) % RING; }
    return n;
}

static int wait_in(void) { for (int i = 0; i < 100000; i++) if (!(inb(0x64) & 2)) return 0; return -1; }
static int wait_out(void) { for (int i = 0; i < 100000; i++) if (inb(0x64) & 1) return 0; return -1; }
static void ctl(uint8_t c) { wait_in(); outb(0x64, c); }
static void dat(uint8_t d) { wait_in(); outb(0x60, d); }
static void aux(uint8_t c) { ctl(0xD4); dat(c); if (!wait_out()) (void)inb(0x60); }
int ps2_present(void) { return ps2_ok; }
void ps2_init(void)
{
    ps2_ok = 0;
    /* Modern UEFI machines often have no 8042: the status port floats to 0xFF. Probe with
       bounded timeouts so we never hang, and fall back to USB HID (usbd) for input. */
    if (inb(0x64) == 0xFF) { kprintf("[ukernel] PS/2: no 8042 controller (status 0xFF) - USB HID only\n"); return; }
    for (int i = 0; i < 256 && (inb(0x64) & 1); i++) (void)inb(0x60);
    if (wait_in()) { kprintf("[ukernel] PS/2: controller input buffer stuck - skipping 8042\n"); return; }
    ctl(0x20);
    if (wait_out()) { kprintf("[ukernel] PS/2: no reply to config read - skipping 8042\n"); return; }
    (void)inb(0x60);
    ctl(0xA8);
    ctl(0x20);
    if (!wait_out()) {
        uint8_t cfg = inb(0x60);
        cfg |= 0x03; cfg &= (uint8_t)~0x30;
        ctl(0x60); dat(cfg);
    }
    dat(0xF4); if (!wait_out()) (void)inb(0x60);
    aux(0xF6); aux(0xF4);
    rr = rw = 0; ps2_ok = 1;
    kprintf("[ukernel] PS/2 controller up: kbd IRQ1 + aux IRQ12 -> raw ring (decode in inputd)\n");
}

int sys_hw_snapshot(hw_snapshot_t *o)
{
    if (!cap_check(CAP_SYSINFO, "hw_snapshot")) return -1;
    memset(o, 0, sizeof(*o));
    const bootinfo_t *bi = boot_info();
    o->uefi = bi->uefi; kstrlcpy(o->loader, bi->loader, sizeof(o->loader));
    cpuid_brand(o->cpu);
    o->fb = fbi; o->ram = mem_total_usable();
    o->npci = pci_count(); for (int i = 0; i < o->npci; i++) o->pci[i] = *pci_get(i);
    o->nusb = sys_usb_list(o->usb, USB_MAX_HID);
    o->acpi = *acpi_info(); o->ps2 = ps2_ok;
    kstrlcpy(o->xhci, xhci_status(), sizeof(o->xhci));
    return 0;
}

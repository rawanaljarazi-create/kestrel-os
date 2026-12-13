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
    kprintf("[ukernel] framebuffer %ux%ux32 @0x%lx held for CAP_FB holders\n", fbi.width, fbi.height, (unsigned long)fbi.addr);
}
int fb_hw_ready(void) { return fb_ok; }
const fb_info_t *fb_hw_info(void) { return &fbi; }
uint32_t *fb_map(void)
{
    if (!cap_check(CAP_FB, "fb_map")) return 0;
    return fb_ok ? (uint32_t *)(uintptr_t)fbi.addr : 0;
}

#define RING 256
static volatile uint16_t ring[RING];
static volatile unsigned rr, rw;
void ps2_irq(void)
{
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
void ps2_init(void)
{
    for (int i = 0; i < 256 && (inb(0x64) & 1); i++) (void)inb(0x60);
    ctl(0xA8);
    ctl(0x20);
    if (!wait_out()) {
        uint8_t cfg = inb(0x60);
        cfg |= 0x03; cfg &= (uint8_t)~0x30;
        ctl(0x60); dat(cfg);
    }
    dat(0xF4); if (!wait_out()) (void)inb(0x60);
    aux(0xF6); aux(0xF4);
    rr = rw = 0;
    kprintf("[ukernel] PS/2 controller up: kbd IRQ1 + aux IRQ12 -> raw ring (decode in inputd)\n");
}

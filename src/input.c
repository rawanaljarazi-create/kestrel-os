#include "kestrel.h"

#define KQ_MAX 64
#define MQ_MAX 32

static volatile uint8_t  kq[KQ_MAX];
static volatile unsigned kq_r, kq_w;
static volatile mouse_event_t mq[MQ_MAX];
static volatile unsigned mq_r, mq_w;

static int shift_l, shift_r, caps, ctrl_l, e0;

/* US QWERTY, scancode set 1 */
static const char map_plain[128] = {
    0,  27, '1','2','3','4','5','6','7','8','9','0','-','=', '\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n',
    0,  'a','s','d','f','g','h','j','k','l',';','\'','`',
    0,  '\\','z','x','c','v','b','n','m',',','.','/', 0,  '*',
    0,  ' ', 0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 0, 0
};

static const char map_shift[128] = {
    0,  27, '!','@','#','$','%','^','&','*','(',')','_','+', '\b',
    '\t','Q','W','E','R','T','Y','U','I','O','P','{','}','\n',
    0,  'A','S','D','F','G','H','J','K','L',':','"','~',
    0,  '|','Z','X','C','V','B','N','M','<','>','?', 0,  '*',
    0,  ' ', 0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 0, 0
};

static int wait_ibf_clear(void)
{
    for (int i = 0; i < 100000; i++) {
        if ((inb(0x64) & 2) == 0) return 0;
    }
    return -1;
}

static int wait_obf_set(void)
{
    for (int i = 0; i < 100000; i++) {
        if (inb(0x64) & 1) return 0;
    }
    return -1;
}

static void kq_push(uint8_t sc)
{
    unsigned n = (kq_w + 1) % KQ_MAX;
    if (n == kq_r) return;
    kq[kq_w] = sc;
    kq_w = n;
}

static void mq_push(mouse_event_t ev)
{
    unsigned n = (mq_w + 1) % MQ_MAX;
    if (n == mq_r) return;
    mq[mq_w] = ev;
    mq_w = n;
}

void kbd_irq(void)
{
    uint8_t st = inb(0x64);
    if (st & 1) kq_push(inb(0x60));
}

void mouse_irq(void)
{
    static uint8_t pkt[3];
    static int idx;
    if ((inb(0x64) & 0x21) != 0x21) {
        /* Not an aux byte — drain anyway if output full. */
        if (inb(0x64) & 1) (void)inb(0x60);
        return;
    }
    uint8_t b = inb(0x60);
    if (idx == 0 && (b & 0x08) == 0) return; /* out of sync */
    pkt[idx++] = b;
    if (idx < 3) return;
    idx = 0;
    if (pkt[0] & 0xC0) return; /* overflow */
    int dx = (int8_t)pkt[1];
    int dy = (int8_t)pkt[2];
    if (pkt[0] & 0x10) dx |= ~0xFF;
    if (pkt[0] & 0x20) dy |= ~0xFF;
    mouse_event_t ev = {
        .dx = dx,
        .dy = -dy, /* screen Y grows downward */
        .buttons = pkt[0] & 0x07,
        .packed = 1
    };
    mq_push(ev);
}

static int kbd_cmd(uint8_t cmd)
{
    if (wait_ibf_clear()) return -1;
    outb(0x64, cmd);
    return 0;
}

static int kbd_write(uint8_t data)
{
    if (wait_ibf_clear()) return -1;
    outb(0x60, data);
    return 0;
}

static int mouse_cmd(uint8_t cmd)
{
    if (wait_ibf_clear()) return -1;
    outb(0x64, 0xD4);
    if (wait_ibf_clear()) return -1;
    outb(0x60, cmd);
    if (wait_obf_set()) return -1;
    uint8_t ack = inb(0x60);
    return ack == 0xFA ? 0 : -1;
}

void kbd_init(void)
{
    kq_r = kq_w = 0;
    shift_l = shift_r = caps = ctrl_l = e0 = 0;

    /* Flush output buffer */
    for (int i = 0; i < 256; i++) {
        if (!(inb(0x64) & 1)) break;
        (void)inb(0x60);
    }

    /* Enable keyboard clock + IRQ in the controller config */
    kbd_cmd(0x20);
    if (wait_obf_set() == 0) {
        uint8_t cfg = inb(0x60);
        cfg |= 0x01;   /* kbd IRQ */
        cfg &= (uint8_t)~0x10; /* enable kbd clock */
        kbd_cmd(0x60);
        kbd_write(cfg);
    }

    /* Enable scanning */
    kbd_write(0xF4);
    if (wait_obf_set() == 0) (void)inb(0x60);

    kprintf("[input] PS/2 keyboard ready\n");
}

void mouse_init(void)
{
    mq_r = mq_w = 0;

    kbd_cmd(0xA8); /* enable aux */

    kbd_cmd(0x20);
    if (wait_obf_set() == 0) {
        uint8_t cfg = inb(0x60);
        cfg |= 0x02;           /* aux IRQ */
        cfg &= (uint8_t)~0x20; /* enable aux clock */
        kbd_cmd(0x60);
        kbd_write(cfg);
    }

    mouse_cmd(0xF6); /* defaults */
    mouse_cmd(0xF4); /* enable streaming */
    kprintf("[input] PS/2 mouse ready\n");
}

int kbd_pop(key_event_t *ev)
{
    if (kq_r == kq_w) return 0;
    uint8_t sc = kq[kq_r];
    kq_r = (kq_r + 1) % KQ_MAX;

    if (sc == 0xE0) { e0 = 1; return 0; }

    int released = sc & 0x80;
    uint8_t code = sc & 0x7F;
    int ext = e0;
    e0 = 0;

    if (ext) {
        if (code == 0x1D) { ctrl_l = !released; return 0; }
        if (released) return 0;
        ev->shift = shift_l || shift_r;
        ev->caps = caps;
        ev->ctrl = ctrl_l;
        switch (code) {
        case 0x48: ev->ch = KEY_UP; return 1;
        case 0x50: ev->ch = KEY_DOWN; return 1;
        case 0x4B: ev->ch = KEY_LEFT; return 1;
        case 0x4D: ev->ch = KEY_RIGHT; return 1;
        default: return 0;
        }
    }

    if (code == 0x2A) { shift_l = !released; return 0; }
    if (code == 0x36) { shift_r = !released; return 0; }
    if (code == 0x1D) { ctrl_l = !released; return 0; }
    if (code == 0x3A && !released) { caps = !caps; return 0; }
    if (released) return 0;

    ev->shift = shift_l || shift_r;
    ev->caps = caps;
    ev->ctrl = ctrl_l;

    if (code == 0x1C) { ev->ch = KEY_ENTER; return 1; }
    if (code == 0x0E) { ev->ch = KEY_BACKSPACE; return 1; }
    if (code == 0x01) { ev->ch = KEY_ESC; return 1; }
    if (code == 0x0F) { ev->ch = KEY_TAB; return 1; }

    char ch = ev->shift ? map_shift[code] : map_plain[code];
    if (!ch) return 0;

    /* Caps lock flips letters only. */
    if (ch >= 'a' && ch <= 'z' && caps && !ev->shift) ch = (char)(ch - 'a' + 'A');
    if (ch >= 'A' && ch <= 'Z' && caps && ev->shift) ch = (char)(ch - 'A' + 'a');

    if (ev->ctrl && (ch == 'l' || ch == 'L')) {
        ev->ch = KEY_CTRL_L;
        return 1;
    }
    ev->ch = (unsigned char)ch;
    return 1;
}

int mouse_pop(mouse_event_t *ev)
{
    if (mq_r == mq_w) return 0;
    *ev = mq[mq_r];
    mq_r = (mq_r + 1) % MQ_MAX;
    return 1;
}

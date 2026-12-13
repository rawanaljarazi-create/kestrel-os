/* inputd: PS/2 scancodes + USB HID reports (keyboard / mouse / absolute tablet) -> IPC events */
#include "ipc_proto.h"
static const char map_plain[128] = {
    0, 27, '1','2','3','4','5','6','7','8','9','0','-','=', '\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n',
    0, 'a','s','d','f','g','h','j','k','l',';','\'',96,
    0, '\\','z','x','c','v','b','n','m',',','.','/', 0, '*', 0, ' ' };
static const char map_shift[128] = {
    0, 27, '!','@','#','$','%','^','&','*','(',')','_','+', '\b',
    '\t','Q','W','E','R','T','Y','U','I','O','P','{','}','\n',
    0, 'A','S','D','F','G','H','J','K','L',':','"','~',
    0, '|','Z','X','C','V','B','N','M','<','>','?', 0, '*', 0, ' ' };

static const char hid_plain[] = "abcdefghijklmnopqrstuvwxyz1234567890\n\x1b\b\t -=[]\\#;'`,./";
static const char hid_shift[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()\n\x1b\b\t _+{}|~:\"~<>?";
static int hid_key(int u, int shift, int caps)
{
    if (u >= 0x04 && u <= 0x38) {
        char c = shift ? hid_shift[u - 4] : hid_plain[u - 4];
        if (u <= 0x1D && caps) c = (char)(c ^ 0x20);
        if (c == '\n') return KEY_ENTER; if (c == '\b') return KEY_BACKSPACE; if (c == 0x1b) return KEY_ESC; if (c == '\t') return KEY_TAB;
        return (unsigned char)c;
    }
    if (u >= 0x3A && u <= 0x3E) return KEY_F1 + u - 0x3A;
    if (u == 0x4F) return KEY_RIGHT; if (u == 0x50) return KEY_LEFT; if (u == 0x51) return KEY_DOWN; if (u == 0x52) return KEY_UP;
    if (u == 0x58) return KEY_ENTER;
    if (u >= 0x59 && u <= 0x61) return '1' + u - 0x59; if (u == 0x62) return '0'; if (u == 0x63) return '.';
    if (u == 0x54) return '/'; if (u == 0x55) return '*'; if (u == 0x56) return '-'; if (u == 0x57) return '+';
    return 0;
}
static int32_t bits(const uint8_t *d, int len, int off, int size, int sign)
{
    uint32_t v = 0;
    for (int i = 0; i < size && i < 32; i++) { int b = off + i; if (b / 8 >= len) break; if (d[b / 8] & (1 << (b % 8))) v |= 1u << i; }
    if (sign && size < 32 && (v & (1u << (size - 1)))) v |= ~((1u << size) - 1);
    return (int32_t)v;
}
static uint8_t kprev[USB_MAX_HID][6]; static int ucaps, held, held_mods; static uint64_t held_t, rep_t;
static int usb_seen[5];
static void usb_report(int comp, const usb_report_t *r)
{
    if (!usb_seen[r->kind]) { usb_seen[r->kind] = 1; kprintf("[inputd] first USB HID %s report (dev %d, %d bytes) -> compositor\n", r->kind == USB_KBD ? "keyboard" : r->kind == USB_MOUSE ? "mouse" : "tablet", r->dev, r->len); }
    if (r->kind == USB_KBD) {
        if (r->len < 3 || r->data[2] == 1) return;
        int mods = r->data[0], shift = (mods & 0x22) != 0, ctrl = (mods & 0x11) != 0;
        int newheld = 0;
        for (int i = 2; i < 8 && i < r->len; i++) {
            int u = r->data[i]; if (!u) continue;
            int was = 0; for (int j = 0; j < 6; j++) if (kprev[r->dev][j] == u) was = 1;
            if (was) { if (u == held) newheld = u; continue; }
            if (u == 0x39) { ucaps = !ucaps; continue; }
            int ch = hid_key(u, shift, ucaps);
            if (ch) { ipc_msg_t m = { .type = MSG_KEY, .a = ch, .b = (shift ? MOD_SHIFT : 0) | (ctrl ? MOD_CTRL : 0) }; ipc_send(comp, &m); newheld = u; held_t = pit_ticks(); rep_t = 0; }
        }
        held = newheld; held_mods = mods;
        for (int j = 0; j < 6; j++) kprev[r->dev][j] = (uint8_t)(j + 2 < r->len ? r->data[j + 2] : 0);
        return;
    }
    if (r->kind == USB_MOUSE && !sys_hid_layout(r->dev)->valid) {   /* boot protocol: btn, dx, dy */
        if (r->len < 3) return;
        ipc_msg_t m = { .type = MSG_MOUSE, .a = (int8_t)r->data[1], .b = (int8_t)r->data[2], .c = r->data[0] & 7 }; ipc_send(comp, &m);
        return;
    }
    const hid_layout_t *L = sys_hid_layout(r->dev);
    if (!L || !L->valid) return;
    const uint8_t *d = r->data; int len = r->len;
    if (L->report_id) { if (d[0] != L->report_id) return; d++; len--; }
    int btn = L->btn_cnt ? bits(d, len, L->btn_off, L->btn_cnt, 0) & 7 : 0;
    int32_t x = bits(d, len, L->x_off, L->x_size, L->x_min < 0), y = bits(d, len, L->y_off, L->y_size, L->y_min < 0);
    ipc_msg_t m = { .type = MSG_MOUSE, .c = btn };
    if (L->absolute) {
        const fb_info_t *fi = fb_hw_info();
        int64_t sx = L->x_max > L->x_min ? L->x_max - L->x_min : 32767, sy = L->y_max > L->y_min ? L->y_max - L->y_min : 32767;
        m.a = (int64_t)(x - L->x_min) * (int64_t)(fi->width - 1) / sx;
        m.b = (int64_t)(y - L->y_min) * (int64_t)(fi->height - 1) / sy;
        m.d = 1;                                        /* absolute pixel coordinates */
    } else { m.a = x; m.b = y; }
    ipc_send(comp, &m);
}

void inputd_main(void *arg)
{
    (void)arg;
    int comp = ipc_lookup_wait("compositor");
    kprintf("[inputd] online: decoding PS/2 (%s) + USB HID -> MSG_KEY/MSG_MOUSE on port %d\n", ps2_present() ? "present" : "absent", comp);
    uint16_t buf[128];
    usb_report_t ub[32];
    int shift = 0, ctrl = 0, caps = 0, e0 = 0, idx = 0, mdx = 0, mdy = 0, mb = 0, have = 0;
    uint8_t pkt[3];
    for (;;) {
        int n = sys_input_drain(buf, 128);
        for (int k = 0; k < n; k++) {
            uint8_t b = buf[k] & 0xFF;
            if (buf[k] & 0x100) {
                if (idx == 0 && !(b & 0x08)) continue;
                pkt[idx++] = b;
                if (idx < 3) continue;
                idx = 0;
                if (pkt[0] & 0xC0) continue;
                int dx = (int8_t)pkt[1], dy = (int8_t)pkt[2], bt = pkt[0] & 7;
                if (have && bt != mb) {
                    ipc_msg_t m = { .type = MSG_MOUSE, .a = mdx, .b = mdy, .c = mb };
                    ipc_send(comp, &m); mdx = mdy = 0;
                }
                mdx += dx; mdy -= dy; mb = bt; have = 1;
                continue;
            }
            if (b == 0xE0) { e0 = 1; continue; }
            int rel = b & 0x80, code = b & 0x7F, ch = 0;
            if (e0) {
                e0 = 0;
                if (code == 0x1D) { ctrl = !rel; continue; }
                if (rel) continue;
                ch = code == 0x48 ? KEY_UP : code == 0x50 ? KEY_DOWN : code == 0x4B ? KEY_LEFT : code == 0x4D ? KEY_RIGHT : 0;
            } else {
                if (code == 0x2A || code == 0x36) { shift = !rel; continue; }
                if (code == 0x1D) { ctrl = !rel; continue; }
                if (code == 0x3A && !rel) { caps = !caps; continue; }
                if (rel) continue;
                if (code == 0x1C) ch = KEY_ENTER; else if (code == 0x0E) ch = KEY_BACKSPACE;
                else if (code == 0x01) ch = KEY_ESC; else if (code == 0x0F) ch = KEY_TAB;
                else if (code >= 0x3B && code <= 0x3F) ch = KEY_F1 + code - 0x3B;
                else {
                    char c = shift ? map_shift[code] : map_plain[code];
                    if (c >= 'a' && c <= 'z' && caps) c = (char)(c - 32);
                    else if (c >= 'A' && c <= 'Z' && caps) c = (char)(c + 32);
                    ch = (unsigned char)c;
                }
            }
            if (ch) { ipc_msg_t m = { .type = MSG_KEY, .a = ch, .b = (shift ? MOD_SHIFT : 0) | (ctrl ? MOD_CTRL : 0) }; ipc_send(comp, &m); }
        }
        int un = sys_usb_drain(ub, 32);
        for (int k = 0; k < un; k++) usb_report(comp, &ub[k]);
        if (held && pit_ticks() - held_t > 50 && pit_ticks() - rep_t >= 4) {   /* USB typematic repeat */
            int ch = hid_key(held, (held_mods & 0x22) != 0, ucaps); rep_t = pit_ticks();
            if (ch) { ipc_msg_t m = { .type = MSG_KEY, .a = ch, .b = (held_mods & 0x22) ? MOD_SHIFT : 0 }; ipc_send(comp, &m); }
        }
        if (have) { ipc_msg_t m = { .type = MSG_MOUSE, .a = mdx, .b = mdy, .c = mb }; ipc_send(comp, &m); have = 0; mdx = mdy = 0; }
        sched_sleep(1);
    }
}

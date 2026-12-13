/* inputd: PS/2 scancode + mouse packet decoding, published as IPC events */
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

void inputd_main(void *arg)
{
    (void)arg;
    int comp = ipc_lookup_wait("compositor");
    kprintf("[inputd] online: decoding PS/2 -> MSG_KEY/MSG_MOUSE on port %d\n", comp);
    uint16_t buf[128];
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
        if (have) { ipc_msg_t m = { .type = MSG_MOUSE, .a = mdx, .b = mdy, .c = mb }; ipc_send(comp, &m); have = 0; mdx = mdy = 0; }
        sched_sleep(1);
    }
}

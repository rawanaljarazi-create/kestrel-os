#include "kestrel.h"

static fb_info_t info;
static uint32_t *front;
static uint32_t *back;
static uint32_t bw, bh, pitch_bytes;
static int ready;
static uint32_t static_back[1024 * 768];

void fb_init(void)
{
    ready = 0;
    front = 0;
    back = 0;
    const fb_info_t *m = mb2_fb();
    if (!m || !m->valid || !m->addr || m->width < 320 || m->height < 200) {
        kprintf("[fb] no usable linear framebuffer\n");
        return;
    }
    info = *m;
    front = (uint32_t *)(uintptr_t)info.addr;
    pitch_bytes = info.pitch;
    bw = info.width;
    bh = info.height;
    size_t pixels = (size_t)bw * (size_t)bh;
    back = (uint32_t *)kmalloc(pixels * 4);
    if (!back && bw <= 1024 && bh <= 768) {
        back = static_back;
    }
    if (!back) {
        kprintf("[fb] no backbuffer\n");
        return;
    }
    ready = 1;
    kprintf("[fb] %ux%u 32-bit, pitch %u, backbuffer ok\n", bw, bh, pitch_bytes);
}

int fb_ready(void) { return ready; }
uint32_t fb_width(void) { return bw; }
uint32_t fb_height(void) { return bh; }

uint32_t fb_pack(uint32_t xrgb)
{
    uint32_t r = (xrgb >> 16) & 0xFF;
    uint32_t g = (xrgb >> 8) & 0xFF;
    uint32_t b = xrgb & 0xFF;
    if (info.red_size && info.red_size < 8) r >>= (8 - info.red_size);
    if (info.green_size && info.green_size < 8) g >>= (8 - info.green_size);
    if (info.blue_size && info.blue_size < 8) b >>= (8 - info.blue_size);
    return (r << info.red_shift) | (g << info.green_shift) | (b << info.blue_shift);
}

void fb_clear_back(uint32_t color)
{
    if (!ready) return;
    uint32_t p = fb_pack(color);
    size_t n = (size_t)bw * bh;
    for (size_t i = 0; i < n; i++) back[i] = p;
}

void fb_pixel(int x, int y, uint32_t color)
{
    if (!ready || x < 0 || y < 0 || (uint32_t)x >= bw || (uint32_t)y >= bh) return;
    back[(uint32_t)y * bw + (uint32_t)x] = fb_pack(color);
}

uint32_t fb_get_back(int x, int y)
{
    if (!ready || x < 0 || y < 0 || (uint32_t)x >= bw || (uint32_t)y >= bh) return 0;
    return back[(uint32_t)y * bw + (uint32_t)x];
}

void fb_fill(int x, int y, int w, int h, uint32_t color)
{
    if (!ready || w <= 0 || h <= 0) return;
    int x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)bw) x1 = (int)bw;
    if (y1 > (int)bh) y1 = (int)bh;
    if (x0 >= x1 || y0 >= y1) return;
    uint32_t p = fb_pack(color);
    for (int j = y0; j < y1; j++) {
        uint32_t *row = back + (uint32_t)j * bw + (uint32_t)x0;
        for (int i = 0; i < x1 - x0; i++) row[i] = p;
    }
}

void fb_line_h(int x, int y, int w, uint32_t color)
{
    fb_fill(x, y, w, 1, color);
}

void fb_line_v(int x, int y, int h, uint32_t color)
{
    fb_fill(x, y, 1, h, color);
}

void fb_rect(int x, int y, int w, int h, uint32_t color)
{
    if (w <= 0 || h <= 0) return;
    fb_line_h(x, y, w, color);
    fb_line_h(x, y + h - 1, w, color);
    fb_line_v(x, y, h, color);
    fb_line_v(x + w - 1, y, h, color);
}

void fb_char(int x, int y, uint8_t c, uint32_t fg, uint32_t bg)
{
    const uint8_t *g = font8x16[c];
    int trans = (bg == TRANSPARENT);
    for (int row = 0; row < 16; row++) {
        uint8_t bits = g[row];
        for (int col = 0; col < 8; col++) {
            if (bits & (0x80 >> col)) fb_pixel(x + col, y + row, fg);
            else if (!trans) fb_pixel(x + col, y + row, bg);
        }
    }
}

void fb_text(int x, int y, const char *s, uint32_t fg, uint32_t bg)
{
    int cx = x;
    if (!s) return;
    while (*s) {
        if (*s == '\n') { /* callers handle wrapping */ }
        fb_char(cx, y, (uint8_t)*s, fg, bg);
        cx += 8;
        s++;
    }
}

int fb_text_width(const char *s)
{
    return s ? (int)strlen(s) * 8 : 0;
}

/* Barycentric triangle fill — used for the Kestrel emblem. */
void fb_triangle(int x1, int y1, int x2, int y2, int x3, int y3, uint32_t color)
{
    int minx = x1, maxx = x1, miny = y1, maxy = y1;
    if (x2 < minx) minx = x2;
    if (x2 > maxx) maxx = x2;
    if (x3 < minx) minx = x3;
    if (x3 > maxx) maxx = x3;
    if (y2 < miny) miny = y2;
    if (y2 > maxy) maxy = y2;
    if (y3 < miny) miny = y3;
    if (y3 > maxy) maxy = y3;
    int den = (y2 - y3) * (x1 - x3) + (x3 - x2) * (y1 - y3);
    if (den == 0) return;
    for (int y = miny; y <= maxy; y++) {
        for (int x = minx; x <= maxx; x++) {
            int w1 = (y2 - y3) * (x - x3) + (x3 - x2) * (y - y3);
            int w2 = (y3 - y1) * (x - x3) + (x1 - x3) * (y - y3);
            int w3 = den - w1 - w2;
            if (den > 0) {
                if (w1 >= 0 && w2 >= 0 && w3 >= 0) fb_pixel(x, y, color);
            } else {
                if (w1 <= 0 && w2 <= 0 && w3 <= 0) fb_pixel(x, y, color);
            }
        }
    }
}

void fb_blit(void)
{
    if (!ready || !front || !back) return;
    for (uint32_t y = 0; y < bh; y++) {
        uint8_t *dst = (uint8_t *)front + (size_t)y * pitch_bytes;
        uint8_t *src = (uint8_t *)(back + (size_t)y * bw);
        memcpy(dst, src, (size_t)bw * 4);
    }
}

void fb_panic_fill(uint32_t color)
{
    if (!ready) return;
    fb_clear_back(color);
    fb_blit();
}

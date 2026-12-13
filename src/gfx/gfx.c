#include "gfx.h"
#include "kestrel.h"

uint32_t *g_px;
int g_w, g_h;
static int cx0, cy0, cx1, cy1, galpha = 256;

void gfx_bind(uint32_t *px, int w, int h) { g_px = px; g_w = w; g_h = h; g_clip_reset(); galpha = 256; }
void g_clip_set(int x, int y, int w, int h)
{
    cx0 = x < 0 ? 0 : x; cy0 = y < 0 ? 0 : y;
    cx1 = x + w > g_w ? g_w : x + w; cy1 = y + h > g_h ? g_h : y + h;
}
void g_clip_reset(void) { cx0 = 0; cy0 = 0; cx1 = g_w; cy1 = g_h; }
void g_alpha_set(int a) { galpha = a < 0 ? 0 : a > 256 ? 256 : a; }
static inline int A(int a) { if (a < 0) a = 0; if (a > 255) a = 255; a += a >> 7; return (a * galpha) >> 8; }
static inline void bl(int x, int y, uint32_t c, int a)
{
    if (a <= 0) return;
    uint32_t *p = &g_px[y * g_w + x];
    *p = a >= 256 ? c : mixc(*p, c, (uint32_t)a);
}

uint32_t isqrt64(uint64_t v)
{
    uint64_t r = 0, b = 1ull << 62;
    while (b > v) b >>= 2;
    while (b) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
    return (uint32_t)r;
}

/* coverage (0..256) of pixel (px,py) inside rounded rect; 0 outside bbox */
static int rr_cov(int px, int py, int x, int y, int w, int h, int r)
{
    int lx = px - x, ly = py - y, cx, cy;
    if (lx < 0 || ly < 0 || lx >= w || ly >= h) return 0;
    if (lx < r) cx = x + r; else if (lx >= w - r) cx = x + w - r; else return 256;
    if (ly < r) cy = y + r; else if (ly >= h - r) cy = y + h - r; else return 256;
    int dx = px * 16 + 8 - cx * 16, dy = py * 16 + 8 - cy * 16;
    int d = (int)isqrt64((uint64_t)(dx * dx + dy * dy));
    int c = (r * 16 + 8 - d) * 16;
    return c < 0 ? 0 : c > 256 ? 256 : c;
}

#define CLIPBOX(x, y, w, h) int X0 = x < cx0 ? cx0 : x, Y0 = y < cy0 ? cy0 : y, \
    X1 = x + w > cx1 ? cx1 : x + w, Y1 = y + h > cy1 ? cy1 : y + h; if (X0 >= X1 || Y0 >= Y1) return;

void g_fill(int x, int y, int w, int h, uint32_t c, int a)
{
    CLIPBOX(x, y, w, h);
    int aa = A(a);
    for (int j = Y0; j < Y1; j++) for (int i = X0; i < X1; i++) bl(i, j, c, aa);
}

void g_rrect_grad(int x, int y, int w, int h, int r, uint32_t c0, uint32_t c1, int a)
{
    CLIPBOX(x, y, w, h);
    int aa = A(a);
    for (int j = Y0; j < Y1; j++) {
        int ly = j - y;
        uint32_t c = c0 == c1 ? c0 : mixc(c0, c1, (uint32_t)(ly * 256 / (h > 1 ? h - 1 : 1)));
        int corner = ly < r || ly >= h - r;
        for (int i = X0; i < X1; i++) {
            int cov = corner ? rr_cov(i, j, x, y, w, h, r) : 256;
            bl(i, j, c, (cov * aa) >> 8);
        }
    }
}
void g_rrect(int x, int y, int w, int h, int r, uint32_t c, int a) { g_rrect_grad(x, y, w, h, r, c, c, a); }

void g_rrect_ring(int x, int y, int w, int h, int r, uint32_t c, int a_top, int a_bot)
{
    CLIPBOX(x, y, w, h);
    for (int j = Y0; j < Y1; j++) {
        int ly = j - y;
        int aa = A(a_top + (a_bot - a_top) * ly / (h > 1 ? h : 1));
        int band = ly <= r || ly >= h - r - 1;
        for (int i = X0; i < X1; i++) {
            if (!band && i != x && i != x + w - 1) { i = x + w - 2 < i ? i : x + w - 2; continue; }
            int ring = rr_cov(i, j, x, y, w, h, r) - rr_cov(i, j, x + 1, y + 1, w - 2, h - 2, r > 1 ? r - 1 : 0);
            if (ring > 0) bl(i, j, c, (ring * aa) >> 8);
        }
    }
}

void g_shadow(int x, int y, int w, int h, int r, int blur, int dy, int a)
{
    int sx = x - blur, sy = y + dy - blur, sw = w + 2 * blur, sh = h + 2 * blur;
    CLIPBOX(sx, sy, sw, sh);
    int aa = A(a);
    int hx = w * 8, hy = h * 8, ccx = x * 16 + hx, ccy = (y + dy) * 16 + hy, r16 = r * 16;
    for (int j = Y0; j < Y1; j++) {
        for (int i = X0; i < X1; i++) {
            if (i >= x + r && i < x + w - r && j >= y && j < y + h) { i = x + w - r - 1; continue; }
            if (rr_cov(i, j, x, y, w, h, r) >= 256) continue;
            int qx = i * 16 + 8 - ccx; if (qx < 0) qx = -qx; qx -= hx - r16;
            int qy = j * 16 + 8 - ccy; if (qy < 0) qy = -qy; qy -= hy - r16;
            int d;
            if (qx > 0 && qy > 0) d = (int)isqrt64((uint64_t)(qx * qx + qy * qy));
            else d = qx > qy ? qx : qy;
            d -= r16;
            if (d >= blur * 16) continue;
            int t = d <= 0 ? 256 : 256 - d * 16 / blur;
            bl(i, j, 0x02040Au, (aa * ((t * t) >> 8)) >> 8);
        }
    }
}

/* frosted glass: downsample 4x, separable box blur x2, bilinear upsample, tint */
#define SBW (1024 / 4 + 16)
#define SBH (768 / 4 + 16)
static uint32_t sb[SBW * SBH], sb2[SBW * SBH];
static void boxblur(uint32_t *src, uint32_t *dst, int w, int h, int rad, int horiz)
{
    int n = horiz ? w : h, m = horiz ? h : w, div = 2 * rad + 1;
    for (int k = 0; k < m; k++) {
        int sr = 0, sg = 0, sbb = 0;
        for (int t = -rad; t <= rad; t++) {
            int q = t < 0 ? 0 : t >= n ? n - 1 : t;
            uint32_t c = horiz ? src[k * w + q] : src[q * w + k];
            sr += (c >> 16) & 255; sg += (c >> 8) & 255; sbb += c & 255;
        }
        for (int t = 0; t < n; t++) {
            uint32_t *o = horiz ? &dst[k * w + t] : &dst[t * w + k];
            *o = ((uint32_t)(sr / div) << 16) | ((uint32_t)(sg / div) << 8) | (uint32_t)(sbb / div);
            int qa = t - rad < 0 ? 0 : t - rad, qb = t + rad + 1 >= n ? n - 1 : t + rad + 1;
            uint32_t ca = horiz ? src[k * w + qa] : src[qa * w + k];
            uint32_t cb = horiz ? src[k * w + qb] : src[qb * w + k];
            sr += (int)((cb >> 16) & 255) - (int)((ca >> 16) & 255);
            sg += (int)((cb >> 8) & 255) - (int)((ca >> 8) & 255);
            sbb += (int)(cb & 255) - (int)(ca & 255);
        }
    }
}
void g_glass(int x, int y, int w, int h, int r, uint32_t tint, int tint_a, int lift)
{
    CLIPBOX(x, y, w, h);
    int m = 12;
    int ex0 = X0 - m < 0 ? 0 : X0 - m, ey0 = Y0 - m < 0 ? 0 : Y0 - m;
    int ex1 = X1 + m > g_w ? g_w : X1 + m, ey1 = Y1 + m > g_h ? g_h : Y1 + m;
    int sw = (ex1 - ex0 + 3) / 4, sh = (ey1 - ey0 + 3) / 4;
    if (sw > SBW) sw = SBW;
    if (sh > SBH) sh = SBH;
    for (int sy = 0; sy < sh; sy++) for (int sx = 0; sx < sw; sx++) {
        int rr = 0, gg = 0, b = 0, n = 0;
        for (int yy = 0; yy < 4; yy++) {
            int py = ey0 + sy * 4 + yy; if (py >= ey1) break;
            uint32_t *row = &g_px[py * g_w];
            for (int xx = 0; xx < 4; xx++) {
                int px = ex0 + sx * 4 + xx; if (px >= ex1) break;
                uint32_t c = row[px]; rr += (c >> 16) & 255; gg += (c >> 8) & 255; b += c & 255; n++;
            }
        }
        if (!n) n = 1;
        sb[sy * SBW + sx] = ((uint32_t)(rr / n) << 16) | ((uint32_t)(gg / n) << 8) | (uint32_t)(b / n);
    }
    /* compact into w-stride buffers for blur */
    static uint32_t ta[SBW * SBH], tb[SBW * SBH];
    for (int sy = 0; sy < sh; sy++) for (int sx = 0; sx < sw; sx++) ta[sy * sw + sx] = sb[sy * SBW + sx];
    boxblur(ta, tb, sw, sh, 2, 1); boxblur(tb, ta, sw, sh, 2, 0);
    boxblur(ta, tb, sw, sh, 2, 1); boxblur(tb, ta, sw, sh, 2, 0);
    (void)sb2;
    int ga = galpha, ta256 = tint_a + (tint_a >> 7);
    uint32_t liftc = (uint32_t)lift * 0x010101u;
    for (int j = Y0; j < Y1; j++) {
        int s256y = (j - ey0) * 64 - 96; if (s256y < 0) s256y = 0;
        int iy = s256y >> 8, fy = s256y & 255; if (iy >= sh - 1) { iy = sh - 1; fy = 0; }
        int iy2 = iy + 1 < sh ? iy + 1 : iy;
        int ly = j - y, corner = ly < r || ly >= h - r;
        for (int i = X0; i < X1; i++) {
            int cov = corner ? rr_cov(i, j, x, y, w, h, r) : 256;
            if (!cov) continue;
            int s256x = (i - ex0) * 64 - 96; if (s256x < 0) s256x = 0;
            int ix = s256x >> 8, fx = s256x & 255; if (ix >= sw - 1) { ix = sw - 1; fx = 0; }
            int ix2 = ix + 1 < sw ? ix + 1 : ix;
            uint32_t top = mixc(ta[iy * sw + ix], ta[iy * sw + ix2], (uint32_t)fx);
            uint32_t bot = mixc(ta[iy2 * sw + ix], ta[iy2 * sw + ix2], (uint32_t)fx);
            uint32_t c = mixc(top, bot, (uint32_t)fy);
            c = mixc(c, tint, (uint32_t)ta256);
            if (lift) {
                uint32_t s = c + liftc;
                if ((c & 0xFF) + (uint32_t)lift > 255) s = (s & 0xFFFF00) | 0xFF;
                c = s;
            }
            bl(i, j, c, (cov * ga) >> 8);
        }
    }
}

void g_circle(int cx, int cy, int r, uint32_t c, int a)
{
    int x = (cx - r) / 16 - 1, y = (cy - r) / 16 - 1, s = 2 * r / 16 + 3;
    CLIPBOX(x, y, s, s);
    int aa = A(a);
    for (int j = Y0; j < Y1; j++) for (int i = X0; i < X1; i++) {
        int dx = i * 16 + 8 - cx, dy = j * 16 + 8 - cy;
        int d = (int)isqrt64((uint64_t)(dx * dx + dy * dy));
        int cov = (r - d + 8) * 16; if (cov <= 0) continue; if (cov > 256) cov = 256;
        bl(i, j, c, (cov * aa) >> 8);
    }
}
void g_ring(int cx, int cy, int r, int th, uint32_t c, int a)
{
    int x = (cx - r) / 16 - 1, y = (cy - r) / 16 - 1, s = 2 * r / 16 + 3;
    CLIPBOX(x, y, s, s);
    int aa = A(a);
    for (int j = Y0; j < Y1; j++) for (int i = X0; i < X1; i++) {
        int dx = i * 16 + 8 - cx, dy = j * 16 + 8 - cy;
        int d = (int)isqrt64((uint64_t)(dx * dx + dy * dy));
        int co = (r - d + 8) * 16, ci = (r - th - d + 8) * 16;
        co = co < 0 ? 0 : co > 256 ? 256 : co; ci = ci < 0 ? 0 : ci > 256 ? 256 : ci;
        if (co - ci > 0) bl(i, j, c, ((co - ci) * aa) >> 8);
    }
}
void g_capsule(int x0, int y0, int x1, int y1, int rad, uint32_t c, int a)
{
    int minx = (x0 < x1 ? x0 : x1) - rad, maxx = (x0 > x1 ? x0 : x1) + rad;
    int miny = (y0 < y1 ? y0 : y1) - rad, maxy = (y0 > y1 ? y0 : y1) + rad;
    int bx = minx / 16 - 1, by = miny / 16 - 1;
    CLIPBOX(bx, by, (maxx - minx) / 16 + 3, (maxy - miny) / 16 + 3);
    int aa = A(a);
    int64_t vx = x1 - x0, vy = y1 - y0, vv = vx * vx + vy * vy; if (!vv) vv = 1;
    for (int j = Y0; j < Y1; j++) for (int i = X0; i < X1; i++) {
        int64_t px = i * 16 + 8 - x0, py = j * 16 + 8 - y0;
        int64_t t = (px * vx + py * vy) * 256 / vv; if (t < 0) t = 0; if (t > 256) t = 256;
        int64_t dx = px - vx * t / 256, dy = py - vy * t / 256;
        int d = (int)isqrt64((uint64_t)(dx * dx + dy * dy));
        int cov = (rad - d + 8) * 16; if (cov <= 0) continue; if (cov > 256) cov = 256;
        bl(i, j, c, (cov * aa) >> 8);
    }
}
void g_glow(int cx, int cy, int r, uint32_t c, int a)
{
    CLIPBOX(cx - r, cy - r, 2 * r, 2 * r);
    int aa = A(a), rr = r * r;
    for (int j = Y0; j < Y1; j++) for (int i = X0; i < X1; i++) {
        int d2 = (i - cx) * (i - cx) + (j - cy) * (j - cy);
        if (d2 >= rr) continue;
        int f = 256 - d2 * 256 / rr; f = (f * f) >> 8;
        int k = (f * aa) >> 8;
        uint32_t p = g_px[j * g_w + i];
        int R = ((p >> 16) & 255) + ((((c >> 16) & 255) * k) >> 8);
        int G = ((p >> 8) & 255) + ((((c >> 8) & 255) * k) >> 8);
        int B = (p & 255) + (((c & 255) * k) >> 8);
        g_px[j * g_w + i] = ((uint32_t)(R > 255 ? 255 : R) << 16) | ((uint32_t)(G > 255 ? 255 : G) << 8) | (uint32_t)(B > 255 ? 255 : B);
    }
}
void g_mask_grad(const kmask_t *m, int x, int y, uint32_t c0, uint32_t c1, int a)
{
    CLIPBOX(x, y, m->w, m->h);
    int aa = A(a);
    for (int j = Y0; j < Y1; j++) {
        uint32_t c = mixc(c0, c1, (uint32_t)((j - y) * 256 / m->h));
        const uint8_t *row = m->a + (j - y) * m->w - x;
        for (int i = X0; i < X1; i++) { int v = row[i]; if (v) bl(i, j, c, ((v + (v >> 7)) * aa) >> 8); }
    }
}
void g_mask(const kmask_t *m, int x, int y, uint32_t c, int a) { g_mask_grad(m, x, y, c, c, a); }

static const kglyph_t *glyph(const kfont_t *f, unsigned char ch)
{
    if (ch >= 32 && ch < 127) return &f->g[ch - 32];
    if (ch >= 0x80 && ch <= 0x86) return &f->g[95 + ch - 0x80];
    return &f->g['?' - 32];
}
int g_text(int font, int x, int y, const char *s, uint32_t c, int a)
{
    const kfont_t *f = k_fonts[font];
    int pen = x * 64, aa = A(a);
    for (; *s; s++) {
        if (*s == '\n') break;
        const kglyph_t *g = glyph(f, (unsigned char)*s);
        int gx = ((pen + 32) >> 6) + g->xoff, gy = y + g->yoff;
        if (g->w && gx < cx1 && gx + g->w > cx0 && gy < cy1 && gy + g->h > cy0) {
            const uint8_t *d = f->data + g->off;
            for (int j = 0; j < g->h; j++) {
                int py = gy + j; if (py < cy0 || py >= cy1) continue;
                for (int i = 0; i < g->w; i++) {
                    int px = gx + i; if (px < cx0 || px >= cx1) continue;
                    int v = d[j * g->w + i]; if (v) bl(px, py, c, ((v + (v >> 7)) * aa) >> 8);
                }
            }
        }
        pen += g->adv64;
    }
    return (pen + 32) / 64 - x;
}
int g_text_w(int font, const char *s)
{
    const kfont_t *f = k_fonts[font];
    int pen = 0;
    for (; *s && *s != '\n'; s++) pen += glyph(f, (unsigned char)*s)->adv64;
    return (pen + 32) / 64;
}
int g_text_right(int font, int xr, int y, const char *s, uint32_t c, int a) { int w = g_text_w(font, s); g_text(font, xr - w, y, s, c, a); return w; }
int g_text_center(int font, int cx, int y, const char *s, uint32_t c, int a) { int w = g_text_w(font, s); g_text(font, cx - w / 2, y, s, c, a); return w; }
int g_line_h(int font) { return k_fonts[font]->line_h; }
void g_cursor(int x, int y)
{
    g_mask(&mask_cur_shadow, x - 2, y - 1, 0x000000, 110);
    g_mask(&mask_cur_dark, x - 2, y - 1, 0x0B0E14, 255);
    g_mask(&mask_cur_fill, x - 2, y - 1, 0xF4F6FA, 255);
}

/* kernel panic screen (kernel writes the framebuffer directly) */
void gfx_panic_screen(const char *title, const char *msg)
{
    if (!fb_hw_ready()) return;
    const fb_info_t *fi = fb_hw_info();
    gfx_bind((uint32_t *)(uintptr_t)fi->addr, (int)(fi->pitch / 4), (int)fi->height);
    g_clip_set(0, 0, (int)fi->width, (int)fi->height);
    g_fill(0, 0, (int)fi->width, g_h, 0x14090Bu, 255);
    g_text(F_TITLE, 40, 40, title, 0xF0B0A8u, 255);
    g_text(F_UI, 40, 72, msg, 0xC8CDD6u, 255);
}

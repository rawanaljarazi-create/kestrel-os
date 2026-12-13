#pragma once
#include <stdint.h>
#include "font_aa.h"
/* KestrelOS gfx: 32-bit XRGB anti-aliased drawing library (linked into services) */
extern uint32_t *g_px;
extern int g_w, g_h;
static inline uint32_t mixc(uint32_t d, uint32_t s, uint32_t a) /* a: 0..256 */
{
    uint32_t rb = ((((s & 0xFF00FFu) * a) + ((d & 0xFF00FFu) * (256 - a))) >> 8) & 0xFF00FFu;
    uint32_t g = ((((s & 0x00FF00u) * a) + ((d & 0x00FF00u) * (256 - a))) >> 8) & 0x00FF00u;
    return rb | g;
}
void gfx_bind(uint32_t *px, int w, int h);
void g_clip_set(int x, int y, int w, int h);
void g_clip_reset(void);
void g_alpha_set(int a256);
uint32_t isqrt64(uint64_t v);
void g_fill(int x, int y, int w, int h, uint32_t c, int a);
void g_rrect(int x, int y, int w, int h, int r, uint32_t c, int a);
void g_rrect_grad(int x, int y, int w, int h, int r, uint32_t c0, uint32_t c1, int a);
void g_rrect_ring(int x, int y, int w, int h, int r, uint32_t c, int a_top, int a_bot);
void g_shadow(int x, int y, int w, int h, int r, int blur, int dy, int a);
void g_glass(int x, int y, int w, int h, int r, uint32_t tint, int tint_a, int lift);
void g_circle(int cx16, int cy16, int r16, uint32_t c, int a);
void g_ring(int cx16, int cy16, int r16, int th16, uint32_t c, int a);
void g_capsule(int x0, int y0, int x1, int y1, int rad16, uint32_t c, int a); /* coords in 1/16 px */
void g_glow(int cx, int cy, int r, uint32_t c, int a);
void g_mask(const kmask_t *m, int x, int y, uint32_t c, int a);
void g_mask_grad(const kmask_t *m, int x, int y, uint32_t c0, uint32_t c1, int a);
int  g_text(int font, int x, int y, const char *s, uint32_t c, int a);
int  g_text_w(int font, const char *s);
int  g_text_right(int font, int xr, int y, const char *s, uint32_t c, int a);
int  g_text_center(int font, int cx, int y, const char *s, uint32_t c, int a);
int  g_line_h(int font);
void g_cursor(int x, int y);

/* compositor: owns the framebuffer (CAP_FB); Liquid Glass desktop, windows, dock, toasts, dust */
#include "apps.h"

#define TOP_H 30
#define TITLE_H 36
static uint32_t *front, *back, *wall;
static int SW, SH, pitchpx, port, appmgr_p, notifyd_p, sysmond_p;
static int mx = 512, my = 384, mbtn, conv;
static uint32_t rs_, gs_, bs_;
static hw_snapshot_t hwsnap;
const hw_snapshot_t *comp_hw(void)
{
    ipc_msg_t q = { .type = MSG_SYSMON_HW }, r;
    if (ipc_call(sysmond_p, &q, &r) == 0 && r.grant && r.grant_len == sizeof(hwsnap)) memcpy(&hwsnap, r.grant, sizeof(hwsnap));
    return &hwsnap;
}
static sysmon_snapshot_t snap;
static int8_t sintab[256];

typedef struct { int open, minimized, x, y, w, h, t, target, mode; } win_t;  /* mode 0 scale, 1 dock */
static win_t win[APP_COUNT];
static int z[APP_COUNT], nz, focus = -1, drag = -1, dox, doy;
static int hov[6], hov_t[6];   /* dock 0..4, dust button 5 */

#define DC 3
typedef struct { int32_t x, y, vx, vy; uint16_t delay, life, age; uint32_t col; uint8_t a, seed, sx, sy; } part_t;
typedef struct { int used, id, kind, state; uint64_t born; int y16; char title[48], body[72]; part_t *p; int np; uint32_t *snap; int sx, sy; } toast_t;
#define TW 336
#define TH 74
static toast_t toasts[6];
static uint32_t rng = 0x9E3779B9u;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

const sysmon_snapshot_t *comp_snapshot(void) { return &snap; }
void comp_mouse(int *x, int *y) { *x = mx; *y = my; }
void comp_refresh_snapshot(void)
{
    ipc_msg_t q = { .type = MSG_SYSMON_QUERY }, r;
    if (ipc_call(sysmond_p, &q, &r) == 0 && r.grant && r.grant_len == sizeof(snap)) memcpy(&snap, r.grant, sizeof(snap));
}
void comp_launch(int app) { ipc_msg_t m = { .type = MSG_APP_LAUNCH, .a = app }; ipc_send(appmgr_p, &m); }

static int ease(int t) { int u = 256 - t; return 256 - (u * u / 256) * u / 256; }

static void make_wallpaper(void)
{
    for (int y = 0; y < SH; y++) {
        int t = y * 256 / SH;
        uint32_t c = t < 150 ? mixc(0x0A0F1Cu, 0x161C33u, (uint32_t)(t * 256 / 150)) : t < 205 ? mixc(0x161C33u, 0x2E2436u, (uint32_t)((t - 150) * 256 / 55)) : mixc(0x2E2436u, 0x0C0F18u, (uint32_t)((t - 205) * 256 / 51));
        for (int x = 0; x < SW; x++) wall[y * SW + x] = c;
    }
    gfx_bind(wall, SW, SH);
    g_glow(SW * 22 / 100, SH * 30 / 100, SW * 48 / 100, 0x123C4Cu, 200);
    g_glow(SW * 86 / 100, SH * 14 / 100, SW * 40 / 100, 0x262A5Au, 210);
    g_glow(SW * 62 / 100, SH * 86 / 100, SW * 46 / 100, 0x5A3424u, 170);
    g_glow(SW * 40 / 100, SH * 74 / 100, SW * 30 / 100, 0x3A2440u, 120);
    /* faint architectural arcs centred off-screen */
    for (int k = 0; k < 4; k++) g_ring((SW + 260) * 16, (SH + 180) * 16, (520 + k * 150) * 16, 18, 0xFFFFFFu, 14 - k * 2);
    for (int i = 0; i < SW * SH; i++) {          /* dither to kill banding */
        uint32_t c = wall[i]; int n = (int)(rnd() & 3) - 1;
        int r = (int)((c >> 16) & 255) + n, g = (int)((c >> 8) & 255) + n, b = (int)(c & 255) + n;
        r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
        wall[i] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }
    gfx_bind(back, SW, SH);
}

static void raise(int a) { int k = 0; for (int i = 0; i < nz; i++) if (z[i] != a) z[k++] = z[i]; z[k++] = a; nz = k; focus = a; }
static void dock_rect(int i, int *x, int *y) { int dw = 5 * 48 + 4 * 12 + 24; *x = (SW - dw) / 2 + 12 + i * 60; *y = SH - 84 + 12; }
static void win_rect(int a, int *x, int *y, int *w, int *h)
{
    win_t *wn = &win[a]; int e = ease(wn->t);
    if (wn->mode == 1) {
        int dx, dy; dock_rect(a, &dx, &dy);
        *x = dx + (wn->x - dx) * e / 256; *y = dy + (wn->y - dy) * e / 256;
        *w = 48 + (wn->w - 48) * e / 256; *h = 48 + (wn->h - 48) * e / 256;
    } else {
        int s = 236 + 20 * e / 256;
        *w = wn->w * s / 256; *h = wn->h * s / 256; *x = wn->x + (wn->w - *w) / 2; *y = wn->y + (wn->h - *h) / 2;
    }
}

static void draw_window(int a)
{
    win_t *wn = &win[a];
    if (!wn->open || wn->t <= 0) return;
    int x, y, w, h; win_rect(a, &x, &y, &w, &h);
    int al = ease(wn->t), f = a == focus;
    g_alpha_set(al);
    g_shadow(x, y, w, h, 14, 30, 12, f ? 150 : 100);
    g_glass(x, y, w, h, 14, 0x111724u, 158, 5);
    g_clip_set(x, y, w, TITLE_H);
    g_rrect(x, y, w, h, 14, 0xFFFFFFu, 9);
    g_clip_reset();
    g_fill(x + 1, y + TITLE_H, w - 2, 1, 0xFFFFFFu, 20);
    g_mask_grad(mask_icon16[a], x + 14, y + 10, app_desc[a].accent, 0xFFFFFFu, f ? 255 : 150);
    g_clip_set(x, y, w, h);
    g_text(F_UI_SEMI, x + 38, y + 9, app_desc[a].name, f ? C_TEXT : C_DIM, 255);
    int hc = mx >= x + w - 34 && mx < x + w - 14 && my >= y + 8 && my < y + 28;
    int hm = mx >= x + w - 58 && mx < x + w - 38 && my >= y + 8 && my < y + 28;
    g_circle((x + w - 24) * 16, (y + 18) * 16, 104, hc ? C_ROSE : 0xFFFFFFu, hc ? 230 : 34);
    g_capsule((x + w - 27) * 16, (y + 15) * 16, (x + w - 21) * 16, (y + 21) * 16, 12, hc ? 0x2A0E0Au : C_DIM, 220);
    g_capsule((x + w - 21) * 16, (y + 15) * 16, (x + w - 27) * 16, (y + 21) * 16, 12, hc ? 0x2A0E0Au : C_DIM, 220);
    g_circle((x + w - 48) * 16, (y + 18) * 16, 104, hm ? C_AMBER : 0xFFFFFFu, hm ? 230 : 34);
    g_capsule((x + w - 51) * 16, (y + 18) * 16, (x + w - 45) * 16, (y + 18) * 16, 12, hm ? 0x2A1A0Au : C_DIM, 220);
    g_clip_set(x + 1, y + TITLE_H + 1, w - 2, h - TITLE_H - 2);
    app_draw(a, x, y + TITLE_H + 1, wn->w, wn->h - TITLE_H - 1, f);
    g_clip_reset();
    g_rrect_ring(x, y, w, h, 14, 0xFFFFFFu, f ? 92 : 50, 14);
    g_rrect_ring(x - 1, y - 1, w + 2, h + 2, 15, 0x000000u, 70, 90);
    g_alpha_set(256);
}

static void draw_topbar(void)
{
    g_glass(0, 0, SW, TOP_H, 0, 0x0C111Bu, 150, 4);
    g_fill(0, TOP_H - 1, SW, 1, 0xFFFFFFu, 26);
    g_mask_grad(&mask_logo18, 12, 6, C_AMBER, 0xF6D7B0u, 255);
    int x = 36 + g_text(F_UI_SEMI, 36, 7, "KestrelOS", C_TEXT, 255) + 14;
    g_text(F_UI, x, 7, focus >= 0 ? app_desc[focus].name : "Desktop", C_DIM, 255);
    char buf[48]; int h, m, s; rtc_read(&h, &m, &s);
    buf[0] = (char)('0' + h / 10); buf[1] = (char)('0' + h % 10); buf[2] = ':'; buf[3] = (char)('0' + m / 10); buf[4] = (char)('0' + m % 10); buf[5] = 0;
    int xr = SW - 14 - g_text_right(F_UI_SEMI, SW - 14, 7, buf, C_TEXT, 255) - 18;
    uint64_t up = pit_ticks() / PIT_HZ;
    kstrlcpy(buf, "up ", 48); kcatu(buf, up / 60, 48); kstrcat(buf, ":", 48); if (up % 60 < 10) kstrcat(buf, "0", 48); kcatu(buf, up % 60, 48);
    xr -= g_text_right(F_SMALL, xr, 8, buf, C_DIM, 255) + 18;
    kstrlcpy(buf, "IPC ", 48); kcatu(buf, snap.ipc_rate, 48); kstrcat(buf, "/s", 48);
    xr -= g_text_right(F_SMALL, xr, 8, buf, C_ICE, 255);
    g_circle((xr - 10) * 16, 15 * 16, 48, C_MINT, 230);
    xr -= 30;
    int bw = g_text_w(F_SMALL, "Dust Toast") + 24, bx = xr - bw;
    int hv = hov_t[5];
    g_rrect(bx, 5, bw, 20, 7, 0xFFFFFFu, 18 + hv * 30 / 256);
    g_rrect_ring(bx, 5, bw, 20, 7, 0xFFFFFFu, 60 + hv * 60 / 256, 20);
    g_text(F_SMALL, bx + 12, 8, "Dust Toast", hv > 128 ? 0xFFFFFFu : C_TEXT, 255);
    hov[5] = mx >= bx && mx < bx + bw && my < TOP_H;
}

static void draw_dock(void)
{
    int dw = 5 * 48 + 4 * 12 + 24, dh = 72, dx = (SW - dw) / 2, dy = SH - dh - 12;
    g_shadow(dx, dy, dw, dh, 22, 26, 10, 120);
    g_glass(dx, dy, dw, dh, 22, 0x0F1520u, 140, 6);
    g_rrect_ring(dx, dy, dw, dh, 22, 0xFFFFFFu, 80, 16);
    for (int i = 0; i < 5; i++) {
        int tx, ty; dock_rect(i, &tx, &ty);
        int lift = 9 * ease(hov_t[i]) / 256; ty -= lift;
        hov[i] = mx >= tx && mx < tx + 48 && my >= ty && my < ty + 56;
        if (hov_t[i]) g_glow(tx + 24, ty + 26, 46, app_desc[i].accent, hov_t[i] * 60 / 256);
        g_rrect_grad(tx, ty, 48, 48, 13, 0x2C3546u, 0x141A26u, 235);
        g_rrect_ring(tx, ty, 48, 48, 13, 0xFFFFFFu, 70 + hov_t[i] / 4, 10);
        g_mask_grad(mask_icon26[i], tx + 11, ty + 11, 0xFFFFFFu, app_desc[i].accent, 255);
        if (win[i].open) g_circle((tx + 24) * 16, (dy + dh - 6) * 16, 36, C_AMBER, 230);
        if (hov_t[i] > 140) {
            int lw = g_text_w(F_SMALL, app_desc[i].name) + 20, lx = tx + 24 - lw / 2, ly = ty - 34;
            g_glass(lx, ly, lw, 24, 8, 0x111724u, 170, 6);
            g_rrect_ring(lx, ly, lw, 24, 8, 0xFFFFFFu, 70, 20);
            g_text(F_SMALL, lx + 10, ly + 5, app_desc[i].name, C_TEXT, 255);
        }
    }
}

static int toast_x(void) { return SW - 16 - TW; }
static void draw_toast_card(toast_t *t, int x, int y, int al)
{
    g_alpha_set(al);
    g_shadow(x, y, TW, TH, 16, 22, 8, 110);
    g_glass(x, y, TW, TH, 16, 0x121826u, 150, 8);
    g_rrect_ring(x, y, TW, TH, 16, 0xFFFFFFu, 96, 18);
    uint32_t ac = t->kind ? C_MINT : C_AMBER;
    g_circle((x + 33) * 16, (y + 37) * 16, 18 * 16, ac, 40);
    g_ring((x + 33) * 16, (y + 37) * 16, 18 * 16, 16, ac, 140);
    g_mask_grad(&mask_logo18, x + 24, y + 28, 0xFFFFFFu, ac, 255);
    g_clip_set(x, y, TW - 12, TH);
    g_text(F_UI_SEMI, x + 62, y + 16, t->title, C_TEXT, 255);
    g_text(F_SMALL, x + 62, y + 39, t->body, C_DIM, 255);
    g_clip_reset();
    g_text_right(F_CAPTION, x + TW - 14, y + 17, "now", C_MUTED, 255);
    g_alpha_set(256);
}

static void start_dust(toast_t *t, int x, int y)
{
    int cols = TW / DC, rows = TH / DC;
    t->snap = sys_alloc((size_t)TW * TH * 4);
    t->p = sys_alloc((size_t)cols * rows * sizeof(part_t));
    if (!t->snap || !t->p) { t->used = 0; return; }
    t->sx = x; t->sy = y;
    for (int j = 0; j < TH; j++) for (int i = 0; i < TW; i++) {
        int px = x + i, py = y + j;
        t->snap[j * TW + i] = (px < SW && py < SH) ? back[py * SW + px] : 0;
    }
    t->np = 0;
    for (int cy = 0; cy < rows; cy++) for (int cx = 0; cx < cols; cx++) {
        int lx = cx * DC + 1, ly = cy * DC + 1;
        /* skip cells outside the rounded card */
        int ddx = lx < 16 ? 16 - lx : lx > TW - 16 ? lx - (TW - 16) : 0, ddy = ly < 16 ? 16 - ly : ly > TH - 16 ? ly - (TH - 16) : 0;
        if (ddx * ddx + ddy * ddy > 15 * 15) continue;
        part_t *p = &t->p[t->np++];
        uint32_t c = t->snap[ly * TW + lx];
        int lum = (int)(((c >> 16) & 255) + ((c >> 8) & 255) + (c & 255)) / 3;
        p->col = mixc(c, lum > 120 ? 0xFFF4E6u : 0xF2C48Eu, lum > 120 ? 60 : 110);
        p->a = (uint8_t)(lum > 120 ? 255 : 200);
        p->sx = (uint8_t)cx; p->sy = (uint8_t)cy;
        p->x = (x + lx) << 8; p->y = (y + ly) << 8;
        p->vx = (int32_t)(rnd() % 220) - 60; p->vy = -(int32_t)(rnd() % 200) + 30;
        p->delay = (uint16_t)(cx * 90 / cols + rnd() % 22 + (uint32_t)(sintab[(cy * 37) & 255] + 128) / 24);
        p->life = (uint16_t)(110 + rnd() % 80); p->age = 0; p->seed = (uint8_t)rnd();
    }
    t->state = 2;
}

static void step_dust(toast_t *t)
{
    int alive = 0;
    for (int k = 0; k < t->np; k++) {
        part_t *p = &t->p[k];
        if (p->age >= p->delay + p->life) continue;
        alive++;
        p->age++;
        if (p->age <= p->delay) continue;
        int ph = p->age - p->delay;
        int n1 = sintab[((p->y >> 8) / 5 + ph * 3 + p->seed) & 255], n2 = sintab[((p->x >> 8) / 7 + ph * 2 + p->seed * 3 + 64) & 255];
        p->vx += 7 + n1 / 14; p->vy += -5 + n2 / 14;
        p->vx = p->vx * 248 / 256; p->vy = p->vy * 248 / 256;
        p->x += p->vx; p->y += p->vy;
    }
    if (!alive) { kfree(t->snap); kfree(t->p); t->used = 0; kprintf("[compositor] toast #%d fully dissolved into dust\n", t->id); }
}

static void draw_dust(toast_t *t)
{
    for (int k = 0; k < t->np; k++) {
        part_t *p = &t->p[k];
        if (p->age <= p->delay) {    /* still part of the card: draw its original pixels */
            for (int j = 0; j < DC; j++) for (int i = 0; i < DC; i++) {
                int lx = p->sx * DC + i, ly = p->sy * DC + j, px = t->sx + lx, py = t->sy + ly;
                if (px >= 0 && px < SW && py >= 0 && py < SH) back[py * SW + px] = t->snap[ly * TW + lx];
            }
            continue;
        }
        int ph = p->age - p->delay; if (ph >= p->life) continue;
        int f = 256 - ph * 256 / p->life; int a = p->a * f / 256 * f / 256;
        int x = p->x >> 8, y = p->y >> 8;
        if (x < 1 || y < 1 || x >= SW - 2 || y >= SH - 2) continue;
        uint32_t *q = &back[y * SW + x];
        q[0] = mixc(q[0], p->col, (uint32_t)a); q[1] = mixc(q[1], p->col, (uint32_t)(a * 3 / 5));
        q[SW] = mixc(q[SW], p->col, (uint32_t)(a * 3 / 5)); q[SW + 1] = mixc(q[SW + 1], p->col, (uint32_t)(a / 3));
        if ((p->seed & 7) == 0) { q[-1] = mixc(q[-1], p->col, (uint32_t)(a / 4)); q[-SW] = mixc(q[-SW], p->col, (uint32_t)(a / 4)); }
    }
}

static void draw_toasts(void)
{
    int slot = 0;
    uint64_t now = pit_ticks();
    for (int pass = 0; pass < 6; pass++) {
        /* newest first */
        toast_t *t = 0;
        for (int i = 0; i < 6; i++) {
            toast_t *c = &toasts[i];
            if (!c->used || c->state == 2) continue;
            int rank = 0; for (int k = 0; k < 6; k++) if (toasts[k].used && toasts[k].state != 2 && toasts[k].born > c->born) rank++;
            if (rank == pass) t = c;
        }
        if (!t) continue;
        int ty = (TOP_H + 14 + slot * (TH + 10)) * 16; slot++;
        t->y16 += (ty - t->y16) / 4;
        int e = (int)(now - t->born) * 256 / 32; if (e > 256) e = 256; e = ease(e);
        int x = toast_x() + (256 - e) * 380 / 256, y = t->y16 / 16;
        draw_toast_card(t, x, y, e);
        if (t->state == 3) start_dust(t, x, y);
    }
    for (int i = 0; i < 6; i++) if (toasts[i].used && toasts[i].state == 2) draw_dust(&toasts[i]);
}

static void render(void)
{
    memcpy32(back, wall, (size_t)SW * SH);
    g_text(F_CAPTION, 18, SH - 24, "KestrelOS " KESTREL_VERSION " \x84 microkernel", 0xFFFFFFu, 46);
    for (int i = 0; i < nz; i++) draw_window(z[i]);
    draw_dock();
    draw_toasts();
    draw_topbar();
    g_cursor(mx, my);
    if (!conv) for (int y = 0; y < SH; y++) memcpy32(front + y * pitchpx, back + y * SW, (size_t)SW);
    else for (int y = 0; y < SH; y++) {      /* framebuffer is not XRGB8888 (e.g. RGBX/BGR): repack */
        uint32_t *d = front + y * pitchpx, *s = back + y * SW;
        for (int x = 0; x < SW; x++) { uint32_t v = s[x]; d[x] = (((v >> 16) & 255) << rs_) | (((v >> 8) & 255) << gs_) | ((v & 255) << bs_); }
    }
}

static void on_click(void)
{
    for (int i = 0; i < 6; i++) {
        toast_t *t = &toasts[i];
        if (!t->used || t->state != 1) continue;
        int y = t->y16 / 16;
        if (mx >= toast_x() && mx < toast_x() + TW && my >= y && my < y + TH) { ipc_msg_t m = { .type = MSG_NOTIFY_DISMISS, .a = t->id }; ipc_send(notifyd_p, &m); return; }
    }
    if (hov[5]) { ipc_msg_t m = { .type = MSG_NOTIFY_POST, .a = 260 }; kstrlcpy(m.text, "Dust Toast\x1f" "Watch me drift away into the wallpaper", IPC_TEXT); ipc_send(notifyd_p, &m); return; }
    for (int i = 0; i < 5; i++) if (hov[i]) { comp_launch(i); return; }
    for (int k = nz - 1; k >= 0; k--) {
        int a = z[k]; win_t *w = &win[a];
        if (!w->open || w->minimized || w->t < 200) continue;
        if (mx < w->x || mx >= w->x + w->w || my < w->y || my >= w->y + w->h) continue;
        raise(a);
        if (my < w->y + TITLE_H) {
            if (mx >= w->x + w->w - 34 && mx < w->x + w->w - 14) { w->target = 0; w->mode = 0; return; }
            if (mx >= w->x + w->w - 58 && mx < w->x + w->w - 38) { w->target = 0; w->mode = 1; w->minimized = 1; focus = -1; return; }
            drag = a; dox = mx - w->x; doy = my - w->y; return;
        }
        app_click(a, mx - w->x, my - w->y - TITLE_H - 1, w->w, w->h - TITLE_H - 1);
        return;
    }
    focus = -1;
}

void compositor_main(void *arg)
{
    (void)arg;
    front = fb_map();
    if (!front) panic("compositor: framebuffer capability missing");
    const fb_info_t *fi = fb_hw_info();
    SW = (int)fi->width; SH = (int)fi->height; pitchpx = (int)(fi->pitch / 4);
    mx = SW / 2; my = SH / 2;
    rs_ = fi->red_shift; gs_ = fi->green_shift; bs_ = fi->blue_shift;
    conv = !(rs_ == 16 && gs_ == 8 && bs_ == 0);
    back = sys_alloc((size_t)SW * SH * 4); wall = sys_alloc((size_t)SW * SH * 4);
    for (int i = 0; i < 256; i++) { int d = i * 360 / 256, s = 1; if (d >= 180) { d -= 180; s = -1; } sintab[i] = (int8_t)(s * 127 * 4 * d * (180 - d) / (40500 - d * (180 - d))); }
    port = ipc_port_create("compositor", CAP_COMPOSE);
    make_wallpaper();
    gfx_bind(back, SW, SH);
    kprintf("[compositor] online: %dx%d (pitch %d px, %s) Liquid Glass, double-buffered, AA fonts (%d atlases)\n", SW, SH, pitchpx, conv ? "repacked" : "XRGB8888", F_COUNT);
    appmgr_p = ipc_lookup_wait("appmgr"); notifyd_p = ipc_lookup_wait("notifyd"); sysmond_p = ipc_lookup_wait("sysmond");
    uint64_t last = pit_ticks(), last_snap = 0, frames = 0, flog = 500;
    for (;;) {
        ipc_msg_t m;
        while (ipc_poll(port, &m) == 1) {
            if (m.type == MSG_MOUSE) {
                if (m.d & 1) { mx = (int)m.a; my = (int)m.b; } else { mx += (int)m.a; my += (int)m.b; }
                mx = mx < 0 ? 0 : mx >= SW ? SW - 1 : mx; my = my < 0 ? 0 : my >= SH ? SH - 1 : my;
                int b = (int)m.c;
                if ((b & 1) && !(mbtn & 1)) on_click();
                if (!(b & 1)) drag = -1;
                if (drag >= 0) { win[drag].x = mx - dox; win[drag].y = my - doy; if (win[drag].y < TOP_H) win[drag].y = TOP_H; }
                mbtn = b;
            } else if (m.type == MSG_KEY) {
                int ch = (int)m.a;
                if (ch >= KEY_F1 && ch <= KEY_F5) comp_launch(ch - KEY_F1);
                else if (focus >= 0) app_key(focus, ch, (int)m.b);
            } else if (m.type == MSG_WIN_OPEN) {
                int a = (int)m.a; win_t *w = &win[a];
                if (!w->open) {
                    w->open = 1; w->w = app_desc[a].w; w->h = app_desc[a].h; w->t = 0; w->mode = 0;
                    /* layout was designed for 1024x768: scale the anchor, then clamp inside the work area */
                    int availh = SH - TOP_H - 96;
                    if (w->w > SW - 16) w->w = SW - 16;
                    if (w->h > availh) w->h = availh;
                    w->x = app_desc[a].x * SW / 1024; w->y = TOP_H + (app_desc[a].y - TOP_H) * (SH - TOP_H) / (768 - TOP_H);
                    if (w->x + w->w > SW - 8) w->x = SW - 8 - w->w; if (w->x < 8) w->x = 8;
                    if (w->y + w->h > SH - 96) w->y = SH - 96 - w->h; if (w->y < TOP_H + 6) w->y = TOP_H + 6;
                    app_open(a);
                }
                if (w->minimized) { w->minimized = 0; w->mode = 1; }
                w->target = 256; raise(a);
            } else if (m.type == MSG_TOAST_SHOW) {
                for (int i = 0; i < 6; i++) if (!toasts[i].used) {
                    toast_t *t = &toasts[i]; memset(t, 0, sizeof(*t));
                    t->used = 1; t->id = (int)m.a; t->kind = (int)m.b; t->state = 1; t->born = pit_ticks(); t->y16 = (TOP_H + 14) * 16;
                    int k = 0, j = 0; while (m.text[k] && m.text[k] != '\x1f' && j < 47) t->title[j++] = m.text[k++];
                    if (m.text[k]) k++;
                    j = 0; while (m.text[k] && j < 71) t->body[j++] = m.text[k++];
                    break;
                }
            } else if (m.type == MSG_TOAST_DISSOLVE) {
                for (int i = 0; i < 6; i++) if (toasts[i].used && toasts[i].id == m.a && toasts[i].state == 1) toasts[i].state = 3;
            }
        }
        uint64_t now = pit_ticks();
        int dt = (int)(now - last); if (dt > 6) dt = 6; last = now;
        if (now - last_snap >= 25) { comp_refresh_snapshot(); last_snap = now; }
        for (int s = 0; s < dt; s++) {
            for (int a = 0; a < APP_COUNT; a++) {
                win_t *w = &win[a]; if (!w->open) continue;
                if (w->t < w->target) { w->t += 14; if (w->t > 256) w->t = 256; }
                if (w->t > w->target) { w->t -= 18; if (w->t <= 0) { w->t = 0;
                    if (!w->minimized) { w->open = 0; int k = 0; for (int i = 0; i < nz; i++) if (z[i] != a) z[k++] = z[i]; nz = k; if (focus == a) focus = -1;
                        ipc_msg_t c = { .type = MSG_APP_CLOSED, .a = a }; ipc_send(appmgr_p, &c); } } }
                if (w->t == 256) w->mode = 0;
            }
            for (int i = 0; i < 6; i++) { int tg = hov[i] ? 256 : 0; hov_t[i] += (tg - hov_t[i]) / 4 + (tg > hov_t[i] ? 1 : tg < hov_t[i] ? -1 : 0); }
            for (int i = 0; i < 6; i++) if (toasts[i].used && toasts[i].state == 2) step_dust(&toasts[i]);
        }
        uint64_t t0 = pit_ticks();
        render(); frames++;
        if (now >= (uint64_t)flog) { kprintf("[compositor] %lu frames rendered, last frame %lums\n", (unsigned long)frames, (unsigned long)((pit_ticks() - t0) * 10)); flog += 1000; }
        sched_sleep(1);
    }
}

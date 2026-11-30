#include "kestrel.h"

#define MAX_WIN 4
#define MAX_BTN 8

enum { WIN_SHELL = 0, WIN_INFO = 1 };

typedef struct {
    int x, y, w, h;
    int open;
    int z;
    const char *title;
    int min_w, min_h;
} window_t;

typedef struct {
    int x, y, w, h;
    const char *label;
    uint32_t accent;
    int id;
} btn_t;

static window_t win[MAX_WIN];
static int zcount;
static int mx, my;
static int ldown, dragging, drag_wx, drag_wy, drag_id;
static int last_buttons;
static volatile int inited;
static volatile int need_redraw = 1;
static volatile int cursor_on = 1;
static btn_t buttons[MAX_BTN];
static int nbuttons;
static int hover_btn = -1;

enum { BTN_TERM = 1, BTN_INFO, BTN_REBOOT, BTN_POWER };

void gui_request_redraw(void) { need_redraw = 1; }

int mouse_x(void) { return mx; }
int mouse_y(void) { return my; }

static int top_window(void)
{
    int best = -1, z = -1;
    for (int i = 0; i < MAX_WIN; i++) {
        if (win[i].open && win[i].z > z) { z = win[i].z; best = i; }
    }
    return best;
}

void gui_open_shell(void)
{
    win[WIN_SHELL].open = 1;
    win[WIN_SHELL].z = ++zcount;
    need_redraw = 1;
}

void gui_open_sysinfo(void)
{
    win[WIN_INFO].open = 1;
    win[WIN_INFO].z = ++zcount;
    need_redraw = 1;
}

int gui_shell_focused(void)
{
    return win[WIN_SHELL].open && top_window() == WIN_SHELL;
}

void gui_tick(void)
{
    if (!inited) return;
    uint64_t t = pit_ticks();
    int c = ((t / 50) & 1) ? 1 : 0;
    if (c != cursor_on) {
        cursor_on = c;
        need_redraw = 1;
    }
    if (t % PIT_HZ == 0) need_redraw = 1;
}

/* ---- drawing helpers ---- */

static void draw_kestrel_mark(int x, int y, int scale, uint32_t color)
{
    /* Geometric diving-kestrel: swept wings + a pointed body. */
    int s = scale;
    /* Left wing */
    fb_triangle(x, y + 3 * s, x + 5 * s, y + 2 * s, x + 4 * s, y + 5 * s, color);
    /* Right wing */
    fb_triangle(x + 12 * s, y + 3 * s, x + 7 * s, y + 2 * s, x + 8 * s, y + 5 * s, color);
    /* Body / head */
    fb_triangle(x + 6 * s, y, x + 8 * s, y + 2 * s, x + 4 * s, y + 2 * s, color);
    fb_triangle(x + 5 * s, y + 2 * s, x + 7 * s, y + 2 * s, x + 6 * s, y + 9 * s, color);
    /* Beak */
    fb_triangle(x + 6 * s, y, x + 6 * s + s, y + s, x + 8 * s, y - s / 2, color);
}

static void draw_watermark(void)
{
    int w = (int)fb_width();
    int h = (int)fb_height();
    int s = 7;
    int ex = w - 16 * s - 36;
    int ey = h - 14 * s - 20;
    if (ey < TOPBAR_H + 8) ey = TOPBAR_H + 8;
    draw_kestrel_mark(ex, ey, s, 0x001A222Au);
    const char *name = "KESTREL";
    int nx = ex + 6 * s - (int)strlen(name) * 8 / 2;
    fb_text(nx, ey + 11 * s, name, 0x001E272Eu, TRANSPARENT);
}

static void draw_sysinfo_body(window_t *w)
{
    int x = w->x + 12;
    int y = w->y + TITLEBAR_H + 10;
    char vendor[13], brand[49], line[64], tmp[24];
    cpuid_vendor(vendor);
    cpuid_brand(brand);

    fb_text(x, y, KESTREL_NAME " " KESTREL_VERSION, COL_TITLE, TRANSPARENT);
    y += 18;
    fb_text(x, y, "from-scratch  x86_64", COL_ACCENT, TRANSPARENT);
    y += 22;
    fb_line_h(x, y, w->w - 24, COL_BORDER);
    y += 10;

    fb_text(x, y, "CPU", COL_TEXT_MUTED, TRANSPARENT);
    y += 16;
    fb_text(x, y, vendor, COL_TEXT, TRANSPARENT);
    y += 16;
    /* Wrap brand to the window width. */
    {
        int maxc = (w->w - 24) / 8;
        if (maxc < 8) maxc = 8;
        const char *p = brand;
        while (*p) {
            int n = 0;
            while (p[n] && n < maxc) n++;
            char chunk[64];
            if (n > 63) n = 63;
            memcpy(chunk, p, (size_t)n);
            chunk[n] = 0;
            fb_text(x, y, chunk, COL_TEXT_DIM, TRANSPARENT);
            y += 16;
            p += n;
        }
    }
    y += 6;
    fb_text(x, y, "FRAMEBUFFER", COL_TEXT_MUTED, TRANSPARENT);
    y += 16;
    if (fb_ready()) {
        int n = 0;
        utoa_dec(fb_width(), tmp, sizeof(tmp));
        while (tmp[n]) { line[n] = tmp[n]; n++; }
        line[n++] = 'x';
        utoa_dec(fb_height(), tmp, sizeof(tmp));
        int i = 0;
        while (tmp[i]) line[n++] = tmp[i++];
        line[n++] = 'x';
        line[n++] = '3';
        line[n++] = '2';
        line[n] = 0;
        fb_text(x, y, line, COL_TEXT, TRANSPARENT);
    } else {
        fb_text(x, y, "unavailable", COL_DANGER, TRANSPARENT);
    }
    y += 20;
    fb_text(x, y, "MEMORY", COL_TEXT_MUTED, TRANSPARENT);
    y += 16;
    utoa_dec(mem_total_usable() / (1024 * 1024), tmp, sizeof(tmp));
    {
        int n = 0;
        while (tmp[n]) { line[n] = tmp[n]; n++; }
        line[n++] = ' ';
        line[n++] = 'M';
        line[n++] = 'i';
        line[n++] = 'B';
        line[n++] = ' ';
        line[n++] = 'u';
        line[n++] = 's';
        line[n++] = 'a';
        line[n++] = 'b';
        line[n++] = 'l';
        line[n++] = 'e';
        line[n] = 0;
    }
    fb_text(x, y, line, COL_TEXT, TRANSPARENT);
    y += 20;
    fb_text(x, y, "UPTIME", COL_TEXT_MUTED, TRANSPARENT);
    y += 16;
    {
        uint64_t s = uptime_ms() / 1000;
        unsigned hh = (unsigned)(s / 3600);
        unsigned mm = (unsigned)((s / 60) % 60);
        unsigned ss = (unsigned)(s % 60);
        line[0] = (char)('0' + (hh / 10) % 10);
        line[1] = (char)('0' + hh % 10);
        line[2] = ':';
        line[3] = (char)('0' + mm / 10);
        line[4] = (char)('0' + mm % 10);
        line[5] = ':';
        line[6] = (char)('0' + ss / 10);
        line[7] = (char)('0' + ss % 10);
        line[8] = 0;
        fb_text(x, y, line, COL_AMBER, TRANSPARENT);
        y += 16;
        utoa_dec(pit_ticks(), tmp, sizeof(tmp));
        int n = 0;
        while (tmp[n]) { line[n] = tmp[n]; n++; }
        const char *sfx = " PIT ticks";
        int i = 0;
        while (sfx[i]) line[n++] = sfx[i++];
        line[n] = 0;
        fb_text(x, y, line, COL_TEXT_DIM, TRANSPARENT);
    }
}

/* silence unused label if any - I left a bad label. I'll not use strcat_local. */

static void draw_window(int id, int focused)
{
    window_t *w = &win[id];
    if (!w->open) return;

    /* Drop shadow */
    fb_fill(w->x + 3, w->y + 3, w->w, w->h, COL_SHADOW);

    uint32_t body = (id == WIN_SHELL) ? COL_TERM_BG : COL_PANEL;
    fb_fill(w->x, w->y, w->w, w->h, body);
    fb_rect(w->x, w->y, w->w, w->h, focused ? COL_BORDER_HI : COL_BORDER);

    /* Title bar */
    fb_fill(w->x + 1, w->y + 1, w->w - 2, TITLEBAR_H - 1,
            focused ? COL_PANEL2 : COL_PANEL);
    if (focused)
        fb_line_h(w->x + 1, w->y + TITLEBAR_H - 1, w->w - 2, COL_ACCENT);

    fb_text(w->x + 10, w->y + (TITLEBAR_H - 16) / 2, w->title,
            focused ? COL_TITLE : COL_TEXT_DIM, TRANSPARENT);

    /* Close button */
    int cx = w->x + w->w - 22;
    int cy = w->y + (TITLEBAR_H - 12) / 2;
    uint32_t xcol = focused ? COL_TEXT_DIM : COL_TEXT_MUTED;
    /* simple x */
    for (int i = 0; i < 9; i++) {
        fb_pixel(cx + i, cy + i, xcol);
        fb_pixel(cx + 8 - i, cy + i, xcol);
        fb_pixel(cx + i, cy + i + 1, xcol);
        fb_pixel(cx + 8 - i, cy + i + 1, xcol);
    }

    int bx = w->x + 1, by = w->y + TITLEBAR_H, bw = w->w - 2, bh = w->h - TITLEBAR_H - 1;
    if (id == WIN_SHELL) shell_draw(bx, by, bw, bh, focused && cursor_on);
    else if (id == WIN_INFO) draw_sysinfo_body(w);
}

static void draw_cursor(void)
{
    /* Classic 11x17 arrow, outlined. */
    static const char *rows[] = {
        "X          ",
        "XX         ",
        "X.X        ",
        "X..X       ",
        "X...X      ",
        "X....X     ",
        "X.....X    ",
        "X......X   ",
        "X.......X  ",
        "X........X ",
        "X.....XXXXX",
        "X..X..X    ",
        "X.X X..X   ",
        "XX  X..X   ",
        "X    X..X  ",
        "     X..X  ",
        "      XX   ",
    };
    int h = 17, wd = 11;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < wd; i++) {
            char c = rows[j][i];
            if (c == 'X') fb_pixel(mx + i, my + j, 0x000A0E12u);
            else if (c == '.') fb_pixel(mx + i, my + j, 0x00E8EEF2u);
        }
    }
}

static void layout_topbar_buttons(void)
{
    int w = (int)fb_width();
    nbuttons = 0;
    const struct { const char *label; int id; uint32_t acc; } spec[] = {
        { "Terminal",  BTN_TERM,   COL_ACCENT },
        { "SysInfo",   BTN_INFO,   COL_TEAL   },
        { "Reboot",    BTN_REBOOT, COL_AMBER  },
        { "Poweroff",  BTN_POWER,  COL_DANGER },
    };
    int x = w - 12;
    for (int i = 3; i >= 0; i--) {
        int bw = fb_text_width(spec[i].label) + 16;
        x -= bw;
        if (x < 300) break;
        buttons[nbuttons].x = x;
        buttons[nbuttons].y = 5;
        buttons[nbuttons].w = bw;
        buttons[nbuttons].h = 22;
        buttons[nbuttons].label = spec[i].label;
        buttons[nbuttons].id = spec[i].id;
        buttons[nbuttons].accent = spec[i].acc;
        nbuttons++;
        x -= 6;
    }
}

static int hit_button(int x, int y)
{
    for (int i = 0; i < nbuttons; i++) {
        if (x >= buttons[i].x && x < buttons[i].x + buttons[i].w &&
            y >= buttons[i].y && y < buttons[i].y + buttons[i].h)
            return i;
    }
    return -1;
}

static int point_in_win(window_t *w, int x, int y)
{
    return w->open && x >= w->x && x < w->x + w->w && y >= w->y && y < w->y + w->h;
}

static int window_at(int x, int y)
{
    int best = -1, z = -1;
    for (int i = 0; i < MAX_WIN; i++) {
        if (point_in_win(&win[i], x, y) && win[i].z > z) {
            z = win[i].z;
            best = i;
        }
    }
    return best;
}

static void draw_topbar(void)
{
    int w = (int)fb_width();
    fb_fill(0, 0, w, TOPBAR_H, COL_PANEL);
    fb_line_h(0, TOPBAR_H - 1, w, COL_BORDER);

    /* Badge */
    draw_kestrel_mark(8, 6, 1, COL_ACCENT);
    fb_text(28, (TOPBAR_H - 16) / 2, KESTREL_NAME, COL_TITLE, TRANSPARENT);

    /* Window tabs */
    int tx = 28 + fb_text_width(KESTREL_NAME) + 16;
    int focused = top_window();
    for (int i = 0; i < MAX_WIN; i++) {
        if (!win[i].open) continue;
        int tw = fb_text_width(win[i].title) + 16;
        uint32_t bg = (i == focused) ? COL_PANEL2 : COL_BTN;
        fb_fill(tx, 5, tw, 22, bg);
        if (i == focused) fb_line_h(tx, 26, tw, COL_ACCENT);
        fb_text(tx + 8, 8, win[i].title,
                i == focused ? COL_TITLE : COL_TEXT_DIM, TRANSPARENT);
        tx += tw + 4;
    }

    /* Clock (CMOS RTC, falling back to uptime) */
    int h = 0, m = 0, s = 0;
    rtc_read(&h, &m, &s);
    if (h > 23 || m > 59 || s > 59) {
        uint64_t us = uptime_ms() / 1000;
        h = (int)(us / 3600) % 24;
        m = (int)((us / 60) % 60);
        s = (int)(us % 60);
    }
    char clk[9];
    clk[0] = (char)('0' + (h / 10) % 10);
    clk[1] = (char)('0' + h % 10);
    clk[2] = ':';
    clk[3] = (char)('0' + m / 10);
    clk[4] = (char)('0' + m % 10);
    clk[5] = ':';
    clk[6] = (char)('0' + s / 10);
    clk[7] = (char)('0' + s % 10);
    clk[8] = 0;

    layout_topbar_buttons();
    /* Place the clock to the left of the first (rightmost-laid, last in array?);
       buttons were added right-to-left so the last button is the leftmost. */
    int clock_right = w - 12;
    if (nbuttons) {
        int leftmost = buttons[nbuttons - 1].x;
        clock_right = leftmost - 10;
    }
    int cw = fb_text_width(clk);
    fb_text(clock_right - cw, (TOPBAR_H - 16) / 2, clk, COL_TEXT, TRANSPARENT);

    hover_btn = hit_button(mx, my);
    for (int i = 0; i < nbuttons; i++) {
        uint32_t bg = (hover_btn == i) ? COL_BTN_HOVER : COL_BTN;
        fb_fill(buttons[i].x, buttons[i].y, buttons[i].w, buttons[i].h, bg);
        fb_line_v(buttons[i].x, buttons[i].y + 4, buttons[i].h - 8, buttons[i].accent);
        fb_text(buttons[i].x + 8, buttons[i].y + 3, buttons[i].label,
                COL_TEXT, TRANSPARENT);
    }
}

void gui_init(void)
{
    int scrw = (int)fb_width();
    int scrh = (int)fb_height();

    zcount = 0;
    dragging = 0;
    ldown = 0;
    last_buttons = 0;

    win[WIN_SHELL].x = 24;
    win[WIN_SHELL].y = TOPBAR_H + 16;
    win[WIN_SHELL].w = (scrw >= 1024) ? 680 : scrw - 320;
    win[WIN_SHELL].h = (scrh >= 768) ? 520 : scrh - TOPBAR_H - 40;
    if (win[WIN_SHELL].w < 400) win[WIN_SHELL].w = scrw - 48;
    if (win[WIN_SHELL].h < 240) win[WIN_SHELL].h = scrh - TOPBAR_H - 24;
    win[WIN_SHELL].open = 1;
    win[WIN_SHELL].z = ++zcount;
    win[WIN_SHELL].title = "Kestrel Shell";
    win[WIN_SHELL].min_w = 320;
    win[WIN_SHELL].min_h = 200;

    win[WIN_INFO].x = (scrw >= 1024) ? 720 : scrw / 2;
    win[WIN_INFO].y = TOPBAR_H + 36;
    win[WIN_INFO].w = (scrw >= 1024) ? 280 : scrw / 2 - 20;
    win[WIN_INFO].h = 380;
    if (win[WIN_INFO].x + win[WIN_INFO].w > scrw - 8)
        win[WIN_INFO].x = scrw - win[WIN_INFO].w - 8;
    win[WIN_INFO].open = 1;
    win[WIN_INFO].z = zcount - 1; /* behind the shell */
    win[WIN_INFO].title = "System Info";
    win[WIN_INFO].min_w = 220;
    win[WIN_INFO].min_h = 260;

    mx = win[WIN_INFO].x + win[WIN_INFO].w / 2;
    my = win[WIN_INFO].y + 12;

    inited = 1;
    need_redraw = 1;
    kprintf("[gui] desktop ready (%dx%d)\n", scrw, scrh);
}

void gui_handle_key(key_event_t *ev)
{
    if (gui_shell_focused()) shell_key(ev);
}

static void click_button(int id)
{
    switch (id) {
    case BTN_TERM:   gui_open_shell(); break;
    case BTN_INFO:   gui_open_sysinfo(); break;
    case BTN_REBOOT: kestrel_reboot(); break;
    case BTN_POWER:  kestrel_poweroff(); break;
    }
}

void gui_handle_mouse(mouse_event_t *ev)
{
    int scrw = (int)fb_width();
    int scrh = (int)fb_height();
    mx += ev->dx;
    my += ev->dy;
    if (mx < 0) mx = 0;
    if (my < 0) my = 0;
    if (mx >= scrw) mx = scrw - 1;
    if (my >= scrh) my = scrh - 1;

    int left = ev->buttons & 1;
    int pressed = left && !ldown;
    int released = !left && ldown;
    ldown = left;

    if (dragging && drag_id >= 0) {
        if (left) {
            win[drag_id].x = mx - drag_wx;
            win[drag_id].y = my - drag_wy;
            if (win[drag_id].x < 0) win[drag_id].x = 0;
            if (win[drag_id].y < TOPBAR_H) win[drag_id].y = TOPBAR_H;
            if (win[drag_id].x + 40 > scrw) win[drag_id].x = scrw - 40;
            if (win[drag_id].y + TITLEBAR_H > scrh) win[drag_id].y = scrh - TITLEBAR_H;
        } else {
            dragging = 0;
            drag_id = -1;
        }
        need_redraw = 1;
        return;
    }

    if (pressed) {
        int b = hit_button(mx, my);
        if (b >= 0) {
            click_button(buttons[b].id);
            need_redraw = 1;
            return;
        }
        int id = window_at(mx, my);
        if (id >= 0) {
            win[id].z = ++zcount;
            int relx = mx - win[id].x;
            int rely = my - win[id].y;
            int close_x0 = win[id].w - 26;
            int close_x1 = win[id].w - 8;
            if (rely >= 0 && rely < TITLEBAR_H && relx >= close_x0 && relx < close_x1) {
                win[id].open = 0;
                need_redraw = 1;
                return;
            }
            if (rely >= 0 && rely < TITLEBAR_H) {
                dragging = 1;
                drag_id = id;
                drag_wx = relx;
                drag_wy = rely;
            }
        }
    }
    if (released) {
        dragging = 0;
        drag_id = -1;
    }
    need_redraw = 1;
    (void)released;
}

void gui_render(void)
{
    if (!inited || !fb_ready()) return;
    if (!need_redraw) return;
    need_redraw = 0;

    fb_clear_back(COL_BG);
    draw_watermark();
    draw_topbar();

    /* Windows back-to-front */
    int order[MAX_WIN];
    int n = 0;
    for (int i = 0; i < MAX_WIN; i++) if (win[i].open) order[n++] = i;
    for (int a = 0; a < n; a++)
        for (int b = a + 1; b < n; b++)
            if (win[order[b]].z < win[order[a]].z) {
                int t = order[a]; order[a] = order[b]; order[b] = t;
            }
    int focused = top_window();
    for (int i = 0; i < n; i++)
        draw_window(order[i], order[i] == focused);

    draw_cursor();
    fb_blit();
}

#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>

#define KESTREL_NAME    "KestrelOS"
#define KESTREL_VERSION "0.1.0"

/* Palette (XRGB) */
#define COL_BG         0x000C1117u
#define COL_PANEL      0x00141A20u
#define COL_PANEL2     0x001A222Au
#define COL_BORDER     0x00243038u
#define COL_BORDER_HI  0x003A4650u
#define COL_TEXT       0x00D0D6DCu
#define COL_TEXT_DIM   0x00808A94u
#define COL_TEXT_MUTED 0x0058626Cu
#define COL_ACCENT     0x007EB8D4u
#define COL_AMBER      0x00D4A574u
#define COL_TEAL       0x005AA7A0u
#define COL_DANGER     0x00C07070u
#define COL_TITLE      0x00E8EEF2u
#define COL_TERM_BG    0x000E141Au
#define COL_CURSOR     0x007EB8D4u
#define COL_WATERMARK  0x00161D24u
#define COL_SHADOW     0x00080A0Eu
#define COL_BTN        0x001C242Cu
#define COL_BTN_HOVER  0x00262E36u
#define TRANSPARENT    0xFFFFFFFFu

#define TITLEBAR_H  26
#define TOPBAR_H    32
#define PIT_HZ      100

/* I/O */
static inline void outb(uint16_t port, uint8_t val)
{
    __asm__ volatile("outb %0, %1" :: "a"(val), "Nd"(port));
}
static inline uint8_t inb(uint16_t port)
{
    uint8_t val;
    __asm__ volatile("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}
static inline void outw(uint16_t port, uint16_t val)
{
    __asm__ volatile("outw %0, %1" :: "a"(val), "Nd"(port));
}
static inline uint16_t inw(uint16_t port)
{
    uint16_t val;
    __asm__ volatile("inw %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}
static inline void io_wait(void) { outb(0x80, 0); }
static inline void cpu_hlt(void) { __asm__ volatile("hlt"); }
static inline void cpu_cli(void) { __asm__ volatile("cli"); }
static inline void cpu_sti(void) { __asm__ volatile("sti"); }
static inline void cpu_pause(void) { __asm__ volatile("pause"); }

typedef struct {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t int_no, err;
    uint64_t rip, cs, rflags, rsp, ss;
} regs_t;

typedef struct {
    uint64_t base;
    uint64_t length;
    uint32_t type;
    uint32_t reserved;
} mmap_entry_t;

typedef struct {
    uint32_t width, height, pitch, bpp;
    uint64_t addr;
    uint8_t  red_shift, green_shift, blue_shift;
    uint8_t  red_size, green_size, blue_size;
    int      valid;
} fb_info_t;

enum {
    KEY_NONE = 0,
    KEY_ENTER = 0x100,
    KEY_BACKSPACE,
    KEY_ESC,
    KEY_TAB,
    KEY_UP,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT,
    KEY_CTRL_L,
};

typedef struct {
    int ch;          /* unicode-ish: ASCII or KEY_* */
    int shift, caps, ctrl;
} key_event_t;

typedef struct {
    int dx, dy;
    int buttons;     /* bit0 left, bit1 right, bit2 middle */
    int packed;
} mouse_event_t;

/* serial.c */
void serial_init(void);
void serial_putc(char c);
void serial_puts(const char *s);
void kprintf(const char *fmt, ...);
void kvprintf(const char *fmt, va_list ap);

/* lib.c */
void *memset(void *s, int c, size_t n);
void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
int   memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int   strcmp(const char *a, const char *b);
int   strncmp(const char *a, const char *b, size_t n);
char *strcpy(char *dst, const char *src);
char *strncpy(char *dst, const char *src, size_t n);
char *strchr(const char *s, int c);
void  itoa_dec(int64_t v, char *buf, int bufsz);
void  utoa_dec(uint64_t v, char *buf, int bufsz);
void  utoa_hex(uint64_t v, char *buf, int bufsz, int width, int upper);
int   atoi_range(const char *s, const char **end);

/* cpu.c */
void gdt_init(void);
void idt_init(void);
void pic_init(void);
void pic_eoi(uint8_t irq);
void pit_init(void);
void isr_dispatch(regs_t *r);
void panic(const char *fmt, ...);
void cpuid_vendor(char out[13]);
void cpuid_brand(char out[49]);
uint64_t pit_ticks(void);
uint64_t uptime_ms(void);
void rtc_read(int *h, int *m, int *s);

/* mm.c */
void mm_init(uint64_t magic, uint64_t mb2);
const fb_info_t *mb2_fb(void);
uint32_t mmap_count(void);
const mmap_entry_t *mmap_get(uint32_t i);
uint64_t mem_total_usable(void);
void *kmalloc(size_t n);
void  kfree(void *p);
void  heap_stats(uint64_t *used, uint64_t *free, uint64_t *total);

/* fb.c */
void fb_init(void);
int  fb_ready(void);
uint32_t fb_width(void);
uint32_t fb_height(void);
uint32_t fb_pack(uint32_t xrgb);
void fb_clear_back(uint32_t color);
void fb_pixel(int x, int y, uint32_t color);
uint32_t fb_get_back(int x, int y);
void fb_fill(int x, int y, int w, int h, uint32_t color);
void fb_rect(int x, int y, int w, int h, uint32_t color);
void fb_line_h(int x, int y, int w, uint32_t color);
void fb_line_v(int x, int y, int h, uint32_t color);
void fb_char(int x, int y, uint8_t c, uint32_t fg, uint32_t bg);
void fb_text(int x, int y, const char *s, uint32_t fg, uint32_t bg);
int  fb_text_width(const char *s);
void fb_triangle(int x1, int y1, int x2, int y2, int x3, int y3, uint32_t color);
void fb_blit(void);
void fb_panic_fill(uint32_t color);

extern const uint8_t font8x16[256][16];

/* input.c */
void kbd_init(void);
void mouse_init(void);
void kbd_irq(void);
void mouse_irq(void);
int  kbd_pop(key_event_t *ev);
int  mouse_pop(mouse_event_t *ev);

/* gui.c */
void gui_init(void);
void gui_tick(void);
void gui_handle_key(key_event_t *ev);
void gui_handle_mouse(mouse_event_t *ev);
void gui_render(void);
void gui_request_redraw(void);
void gui_open_shell(void);
void gui_open_sysinfo(void);
int  gui_shell_focused(void);
int  mouse_x(void);
int  mouse_y(void);

/* shell.c */
void shell_init(void);
void shell_draw(int x, int y, int w, int h, int cursor_on);
void shell_key(key_event_t *ev);
void shell_reset_view(void);

/* power.c */
void kestrel_reboot(void);
void kestrel_poweroff(void);

/* kmain */
void kmain(uint64_t magic, uint64_t mb2);

extern uint8_t _kernel_end[];

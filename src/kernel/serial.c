#include "kestrel.h"

#define COM1 0x3F8

void serial_init(void)
{
    outb(COM1 + 1, 0x00); /* disable IRQs */
    outb(COM1 + 3, 0x80); /* DLAB */
    outb(COM1 + 0, 0x03); /* 38400 baud divisor lo (or 0x01 = 115200) */
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03); /* 8N1 */
    outb(COM1 + 2, 0xC7); /* FIFO */
    outb(COM1 + 4, 0x0B); /* IRQs disabled, RTS/DSR */
}

static int serial_tx_ready(void)
{
    return inb(COM1 + 5) & 0x20;
}

void serial_putc(char c)
{
    if (c == '\n') serial_putc('\r');
    int spins = 0;
    while (!serial_tx_ready() && spins++ < 100000) cpu_pause();
    outb(COM1, (uint8_t)c);
}

void serial_puts(const char *s)
{
    while (*s) serial_putc(*s++);
}

static char *sn_buf; static size_t sn_len, sn_cap; static int sn_mode;
static void out_c(char c) { if (sn_mode) { if (sn_len + 1 < sn_cap) sn_buf[sn_len++] = c; } else serial_putc(c); }
static void out_s(const char *s) { while (*s) out_c(*s++); }
static void fmt_out(const char *fmt, va_list ap)
{
    while (*fmt) {
        if (*fmt != '%') {
            out_c(*fmt++);
            continue;
        }
        fmt++;
        int width = 0;
        int longf = 0;
        int upper = 0;
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        while (*fmt == 'l') { longf++; fmt++; }
        char conv = *fmt ? *fmt++ : 0;
        char buf[32];
        switch (conv) {
        case '%':
            out_c('%');
            break;
        case 'c':
            out_c((char)va_arg(ap, int));
            break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            out_s(s ? s : "(null)");
            break;
        }
        case 'd':
        case 'i': {
            int64_t v = longf ? va_arg(ap, long) : va_arg(ap, int);
            itoa_dec(v, buf, sizeof(buf));
            out_s(buf);
            break;
        }
        case 'u': {
            uint64_t v = longf ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
            utoa_dec(v, buf, sizeof(buf));
            out_s(buf);
            break;
        }
        case 'x':
        case 'X': {
            upper = (conv == 'X');
            uint64_t v = longf ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
            utoa_hex(v, buf, sizeof(buf), width, upper);
            out_s(buf);
            break;
        }
        case 'p': {
            out_s("0x");
            utoa_hex(va_arg(ap, unsigned long), buf, sizeof(buf), 16, 0);
            out_s(buf);
            break;
        }
        default:
            out_c('%');
            if (conv) out_c(conv);
            break;
        }
    }
}

void kvprintf(const char *fmt, va_list ap)
{
    fmt_out(fmt, ap);
}

void kprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fmt_out(fmt, ap);
    va_end(ap);
}

int ksnprintf(char *buf, size_t n, const char *fmt, ...)
{
    uint64_t fl; __asm__ volatile("pushfq; popq %0; cli" : "=r"(fl));
    sn_buf = buf; sn_len = 0; sn_cap = n; sn_mode = 1;
    va_list ap; va_start(ap, fmt); fmt_out(fmt, ap); va_end(ap);
    if (n) buf[sn_len < n ? sn_len : n - 1] = 0;
    sn_mode = 0;
    if (fl & 0x200) cpu_sti();
    return (int)sn_len;
}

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

static void fmt_out(const char *fmt, va_list ap)
{
    while (*fmt) {
        if (*fmt != '%') {
            serial_putc(*fmt++);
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
            serial_putc('%');
            break;
        case 'c':
            serial_putc((char)va_arg(ap, int));
            break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            serial_puts(s ? s : "(null)");
            break;
        }
        case 'd':
        case 'i': {
            int64_t v = longf ? va_arg(ap, long) : va_arg(ap, int);
            itoa_dec(v, buf, sizeof(buf));
            serial_puts(buf);
            break;
        }
        case 'u': {
            uint64_t v = longf ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
            utoa_dec(v, buf, sizeof(buf));
            serial_puts(buf);
            break;
        }
        case 'x':
        case 'X': {
            upper = (conv == 'X');
            uint64_t v = longf ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
            utoa_hex(v, buf, sizeof(buf), width, upper);
            serial_puts(buf);
            break;
        }
        case 'p': {
            serial_puts("0x");
            utoa_hex(va_arg(ap, unsigned long), buf, sizeof(buf), 16, 0);
            serial_puts(buf);
            break;
        }
        default:
            serial_putc('%');
            if (conv) serial_putc(conv);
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

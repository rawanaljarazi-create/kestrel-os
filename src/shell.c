#include "kestrel.h"

#define TERM_COLS 120
#define TERM_ROWS 200
#define HIST_MAX  16
#define INPUT_MAX 160

static char  lines[TERM_ROWS][TERM_COLS + 1];
static int   line_count;
static int   view_rows, view_cols;
static int   scroll; /* index of first visible line */

static char  input[INPUT_MAX];
static int   input_len, input_cur;

static char  hist[HIST_MAX][INPUT_MAX];
static int   hist_n, hist_cur; /* hist_cur == hist_n means "live" line */
static char  hist_live[INPUT_MAX];

static const char *prompt = "kestrel> ";

typedef struct {
    const char *name;
    const char *data;
} ramfile_t;

static const ramfile_t ramfs[] = {
    {
        "README.txt",
        "KestrelOS 0.1.0\n"
        "A from-scratch x86_64 operating system written in C.\n"
        "\n"
        "Boot: GRUB2 Multiboot2, 64-bit long mode, 4 GiB identity map.\n"
        "UI:   linear framebuffer desktop, movable windows, PS/2 mouse.\n"
        "Shell: type 'help' for the built-in command list.\n"
        "\n"
        "Install is not part of this milestone. This is a live kernel ISO.\n"
    },
    {
        "ABOUT.txt",
        "KestrelOS is named for the evening falcon: small, sharp, and\n"
        "fast. The palette is dark slate with ice-blue and amber accents.\n"
        "\n"
        "Milestone 1 (0.1.0) is a real bootable x86_64 kernel with a\n"
        "framebuffer GUI and an interactive shell — not a Linux distro.\n"
    },
    {
        "LICENSE.txt",
        "MIT License\n"
        "\n"
        "Copyright (c) 2026 KestrelOS contributors\n"
        "\n"
        "Permission is hereby granted, free of charge, to any person\n"
        "obtaining a copy of this software and associated documentation\n"
        "files (the \"Software\"), to deal in the Software without\n"
        "restriction, including without limitation the rights to use,\n"
        "copy, modify, merge, publish, distribute, sublicense, and/or\n"
        "sell copies of the Software, and to permit persons to whom the\n"
        "Software is furnished to do so, subject to the following\n"
        "conditions:\n"
        "\n"
        "The above copyright notice and this permission notice shall be\n"
        "included in all copies or substantial portions of the Software.\n"
        "\n"
        "THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND.\n"
    }
};

static void term_putc_raw(char c);

static void term_newline(void)
{
    if (line_count < TERM_ROWS) {
        line_count++;
        lines[line_count - 1][0] = 0;
    } else {
        memmove(lines[0], lines[1], (TERM_ROWS - 1) * (TERM_COLS + 1));
        lines[TERM_ROWS - 1][0] = 0;
    }
    /* Keep the view pinned to the bottom. */
    if (view_rows > 0) {
        scroll = line_count - view_rows;
        if (scroll < 0) scroll = 0;
    }
}

static void term_putc_raw(char c)
{
    if (c == '\n') {
        term_newline();
        return;
    }
    if (c == '\t') {
        int n = 4 - (int)(strlen(lines[line_count ? line_count - 1 : 0]) % 4);
        while (n--) term_putc_raw(' ');
        return;
    }
    if (c < 32) return;
    if (line_count == 0) {
        line_count = 1;
        lines[0][0] = 0;
    }
    char *row = lines[line_count - 1];
    size_t n = strlen(row);
    if ((int)n >= TERM_COLS) {
        term_newline();
        row = lines[line_count - 1];
        n = 0;
    }
    row[n] = c;
    row[n + 1] = 0;
}

static void term_puts(const char *s)
{
    while (*s) term_putc_raw(*s++);
    gui_request_redraw();
}

static void term_printf(const char *fmt, ...)
{
    /* Tiny formatter for the terminal (mirrors kprintf enough for us). */
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    const char *p = fmt;
    buf[0] = 0;
    /* Stream directly rather than building one big string. */
    (void)buf;
    while (*p) {
        if (*p != '%') { term_putc_raw(*p++); continue; }
        p++;
        int longf = 0;
        while (*p == 'l') { longf++; p++; }
        char conv = *p ? *p++ : 0;
        char tmp[32];
        switch (conv) {
        case '%': term_putc_raw('%'); break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            term_puts(s ? s : "(null)");
            break;
        }
        case 'c': term_putc_raw((char)va_arg(ap, int)); break;
        case 'd':
        case 'i': {
            int64_t v = longf ? va_arg(ap, long) : va_arg(ap, int);
            itoa_dec(v, tmp, sizeof(tmp));
            term_puts(tmp);
            break;
        }
        case 'u': {
            uint64_t v = longf ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
            utoa_dec(v, tmp, sizeof(tmp));
            term_puts(tmp);
            break;
        }
        case 'x':
        case 'X': {
            uint64_t v = longf ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
            utoa_hex(v, tmp, sizeof(tmp), 0, conv == 'X');
            term_puts(tmp);
            break;
        }
        default:
            term_putc_raw('%');
            if (conv) term_putc_raw(conv);
            break;
        }
    }
    va_end(ap);
    gui_request_redraw();
}

static const ramfile_t *find_file(const char *name)
{
    if (!name || !name[0]) return 0;
    if (name[0] == '/') name++;
    for (size_t i = 0; i < sizeof(ramfs) / sizeof(ramfs[0]); i++) {
        if (strcmp(ramfs[i].name, name) == 0) return &ramfs[i];
    }
    return 0;
}

static const char *skip_ws(const char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

static void cmd_help(const char *args)
{
    (void)args;
    term_puts("Built-in commands:\n");
    term_puts("  help              list commands\n");
    term_puts("  uname, sysinfo    kernel, CPU, framebuffer, memory, uptime\n");
    term_puts("  clear             clear the terminal\n");
    term_puts("  echo <text>       print text\n");
    term_puts("  mem               Multiboot2 memory map and heap stats\n");
    term_puts("  uptime            PIT uptime\n");
    term_puts("  ls                list ramfs files\n");
    term_puts("  cat <file>        print a ramfs file\n");
    term_puts("  calc <a op b>     integer + - * / %\n");
    term_puts("  gui, about        open the System Info window\n");
    term_puts("  reboot            reboot the machine\n");
    term_puts("  poweroff          shut down (QEMU/ACPI ports)\n");
}

static void print_sysinfo(void)
{
    char vendor[13], brand[49];
    cpuid_vendor(vendor);
    cpuid_brand(brand);
    uint64_t ms = uptime_ms();
    uint64_t s = ms / 1000;
    unsigned hh = (unsigned)(s / 3600);
    unsigned mm = (unsigned)((s / 60) % 60);
    unsigned ss = (unsigned)(s % 60);

    term_printf("%s %s x86_64\n", KESTREL_NAME, KESTREL_VERSION);
    term_printf("CPU      %s\n", vendor);
    term_printf("         %s\n", brand[0] ? brand : "(no brand string)");
    if (fb_ready())
        term_printf("Frame    %ux%u 32-bit\n", fb_width(), fb_height());
    else
        term_puts("Frame    (none)\n");
    term_printf("Memory   %lu MiB usable\n",
                (unsigned long)(mem_total_usable() / (1024 * 1024)));
    term_printf("Uptime   %u%u:%u%u:%u%u (%lu ticks @ %u Hz)\n",
                hh / 10, hh % 10, mm / 10, mm % 10, ss / 10, ss % 10,
                (unsigned long)pit_ticks(), PIT_HZ);
}

static void cmd_mem(const char *args)
{
    (void)args;
    term_printf("Multiboot2 memory map (%u entries):\n", mmap_count());
    term_puts("  BASE               LENGTH             TYPE\n");
    for (uint32_t i = 0; i < mmap_count(); i++) {
        const mmap_entry_t *e = mmap_get(i);
        const char *t = e->type == 1 ? "usable" :
                        e->type == 3 ? "ACPI"   :
                        e->type == 4 ? "reserved-nvs" :
                        e->type == 5 ? "bad" : "reserved";
        char a[24], l[24];
        utoa_hex(e->base, a, sizeof(a), 16, 0);
        utoa_hex(e->length, l, sizeof(l), 16, 0);
        term_printf("  0x%s  0x%s  %u %s\n", a, l, e->type, t);
    }
    uint64_t used, freeb, total;
    heap_stats(&used, &freeb, &total);
    term_printf("Heap     used %lu KiB  free %lu KiB  cap %lu MiB\n",
                (unsigned long)(used / 1024),
                (unsigned long)(freeb / 1024),
                (unsigned long)(total / (1024 * 1024)));
    term_printf("Usable   %lu MiB\n",
                (unsigned long)(mem_total_usable() / (1024 * 1024)));
}

static void cmd_uptime(const char *args)
{
    (void)args;
    uint64_t ms = uptime_ms();
    uint64_t s = ms / 1000;
    term_printf("up %lu seconds (%lu ticks)\n",
                (unsigned long)s, (unsigned long)pit_ticks());
}

static void cmd_ls(const char *args)
{
    (void)args;
    for (size_t i = 0; i < sizeof(ramfs) / sizeof(ramfs[0]); i++) {
        term_printf("  %s  %u bytes\n", ramfs[i].name,
                    (unsigned)strlen(ramfs[i].data));
    }
}

static void cmd_cat(const char *args)
{
    args = skip_ws(args);
    if (!*args) {
        term_puts("usage: cat <file>\n");
        return;
    }
    char name[32];
    int i = 0;
    while (args[i] && args[i] != ' ' && args[i] != '\t' && i < 31) {
        name[i] = args[i];
        i++;
    }
    name[i] = 0;
    const ramfile_t *f = find_file(name);
    if (!f) {
        term_printf("cat: %s: no such file\n", name);
        return;
    }
    term_puts(f->data);
    if (f->data[0] && f->data[strlen(f->data) - 1] != '\n')
        term_putc_raw('\n');
}

static void cmd_echo(const char *args)
{
    args = skip_ws(args);
    term_puts(args);
    term_putc_raw('\n');
}

static void cmd_clear(const char *args)
{
    (void)args;
    line_count = 0;
    scroll = 0;
    memset(lines, 0, sizeof(lines));
}

static void cmd_calc(const char *args)
{
    const char *p = skip_ws(args);
    if (!*p) {
        term_puts("usage: calc <a> <+|-|*|/|%> <b>\n");
        return;
    }
    const char *end;
    int a = atoi_range(p, &end);
    p = skip_ws(end);
    if (!*p) { term_puts("calc: missing operator\n"); return; }
    char op = *p++;
    p = skip_ws(p);
    if (!*p) { term_puts("calc: missing operand\n"); return; }
    int b = atoi_range(p, &end);
    int64_t r = 0;
    switch (op) {
    case '+': r = (int64_t)a + b; break;
    case '-': r = (int64_t)a - b; break;
    case '*': r = (int64_t)a * b; break;
    case '/':
        if (b == 0) { term_puts("calc: division by zero\n"); return; }
        r = (int64_t)a / b;
        break;
    case '%':
        if (b == 0) { term_puts("calc: division by zero\n"); return; }
        r = (int64_t)a % b;
        break;
    default:
        term_printf("calc: unknown operator '%c'\n", op);
        return;
    }
    term_printf("%d %c %d = %ld\n", a, op, b, (long)r);
}

static void run_line(const char *line)
{
    const char *p = skip_ws(line);
    if (!*p) return;
    char cmd[32];
    int i = 0;
    while (p[i] && p[i] != ' ' && p[i] != '\t' && i < 31) {
        cmd[i] = p[i];
        i++;
    }
    cmd[i] = 0;
    const char *args = skip_ws(p + i);

    if (strcmp(cmd, "help") == 0) cmd_help(args);
    else if (strcmp(cmd, "uname") == 0 || strcmp(cmd, "sysinfo") == 0) print_sysinfo();
    else if (strcmp(cmd, "clear") == 0) cmd_clear(args);
    else if (strcmp(cmd, "echo") == 0) cmd_echo(args);
    else if (strcmp(cmd, "mem") == 0) cmd_mem(args);
    else if (strcmp(cmd, "uptime") == 0) cmd_uptime(args);
    else if (strcmp(cmd, "ls") == 0) cmd_ls(args);
    else if (strcmp(cmd, "cat") == 0) cmd_cat(args);
    else if (strcmp(cmd, "calc") == 0) cmd_calc(args);
    else if (strcmp(cmd, "gui") == 0 || strcmp(cmd, "about") == 0) {
        gui_open_sysinfo();
        term_puts("Opened System Info.\n");
    }
    else if (strcmp(cmd, "reboot") == 0) kestrel_reboot();
    else if (strcmp(cmd, "poweroff") == 0 || strcmp(cmd, "shutdown") == 0) kestrel_poweroff();
    else term_printf("%s: command not found. Try 'help'.\n", cmd);
}

void shell_init(void)
{
    memset(lines, 0, sizeof(lines));
    line_count = 0;
    scroll = 0;
    input_len = input_cur = 0;
    input[0] = 0;
    hist_n = 0;
    hist_cur = 0;
    view_rows = 20;
    view_cols = 80;

    term_puts(KESTREL_NAME " " KESTREL_VERSION "  x86_64\n");
    term_puts("From-scratch kernel | framebuffer desktop | built-in shell\n");
    term_puts("Type 'help' for commands.\n\n");
}

void shell_reset_view(void)
{
    if (view_rows > 0) {
        scroll = line_count - view_rows;
        if (scroll < 0) scroll = 0;
    }
}

static void hist_push(const char *s)
{
    if (!s[0]) return;
    if (hist_n > 0 && strcmp(hist[hist_n - 1], s) == 0) {
        hist_cur = hist_n;
        return;
    }
    if (hist_n < HIST_MAX) {
        strcpy(hist[hist_n++], s);
    } else {
        memmove(hist[0], hist[1], (HIST_MAX - 1) * INPUT_MAX);
        strcpy(hist[HIST_MAX - 1], s);
    }
    hist_cur = hist_n;
}

void shell_key(key_event_t *ev)
{
    int ch = ev->ch;
    if (ch == KEY_CTRL_L) {
        cmd_clear("");
        gui_request_redraw();
        return;
    }
    if (ch == KEY_ENTER) {
        /* Echo the command line, then run it. */
        term_puts(prompt);
        term_puts(input);
        term_putc_raw('\n');
        hist_push(input);
        run_line(input);
        input_len = input_cur = 0;
        input[0] = 0;
        gui_request_redraw();
        return;
    }
    if (ch == KEY_BACKSPACE) {
        if (input_cur > 0) {
            memmove(input + input_cur - 1, input + input_cur,
                    (size_t)(input_len - input_cur + 1));
            input_cur--;
            input_len--;
        }
        gui_request_redraw();
        return;
    }
    if (ch == KEY_LEFT) {
        if (input_cur > 0) input_cur--;
        gui_request_redraw();
        return;
    }
    if (ch == KEY_RIGHT) {
        if (input_cur < input_len) input_cur++;
        gui_request_redraw();
        return;
    }
    if (ch == KEY_UP) {
        if (hist_n == 0) return;
        if (hist_cur == hist_n) strcpy(hist_live, input);
        if (hist_cur > 0) hist_cur--;
        strcpy(input, hist[hist_cur]);
        input_len = input_cur = (int)strlen(input);
        gui_request_redraw();
        return;
    }
    if (ch == KEY_DOWN) {
        if (hist_cur < hist_n) hist_cur++;
        if (hist_cur == hist_n) strcpy(input, hist_live);
        else strcpy(input, hist[hist_cur]);
        input_len = input_cur = (int)strlen(input);
        gui_request_redraw();
        return;
    }
    if (ch >= 32 && ch < 127 && input_len < INPUT_MAX - 1) {
        memmove(input + input_cur + 1, input + input_cur,
                (size_t)(input_len - input_cur + 1));
        input[input_cur] = (char)ch;
        input_cur++;
        input_len++;
        input[input_len] = 0;
        gui_request_redraw();
    }
}

void shell_draw(int x, int y, int w, int h, int cursor_on)
{
    int pad = 8;
    int tx = x + pad;
    int ty = y + pad;
    int tw = w - pad * 2;
    int th = h - pad * 2;
    if (tw < 16 || th < 16) return;

    fb_fill(x, y, w, h, COL_TERM_BG);

    view_cols = tw / 8;
    view_rows = th / 16;
    if (view_cols > TERM_COLS) view_cols = TERM_COLS;
    if (view_rows < 1) view_rows = 1;

    /* Keep the prompt on the last visible row when the buffer overflows,
       otherwise let it sit naturally under the last output line. */
    int body_rows = view_rows - 1;
    if (body_rows < 1) body_rows = 1;
    if (line_count > body_rows)
        scroll = line_count - body_rows;
    else
        scroll = 0;

    int shown = 0;
    for (int i = 0; i < body_rows; i++) {
        int li = scroll + i;
        if (li < 0 || li >= line_count) continue;
        const char *s = lines[li];
        int col = 0;
        while (s[col] && col < view_cols) {
            fb_char(tx + col * 8, ty + shown * 16, (uint8_t)s[col],
                    COL_TEXT, TRANSPARENT);
            col++;
        }
        shown++;
    }

    int py = ty + shown * 16;
    if (py + 16 > ty + th) py = ty + (view_rows - 1) * 16;
    fb_text(tx, py, prompt, COL_ACCENT, TRANSPARENT);
    int px = tx + fb_text_width(prompt);
    for (int i = 0; i < input_len && i < view_cols - (int)strlen(prompt); i++) {
        fb_char(px + i * 8, py, (uint8_t)input[i], COL_TEXT, TRANSPARENT);
    }
    if (cursor_on) {
        int cx = px + input_cur * 8;
        fb_fill(cx, py, 7, 14, COL_CURSOR);
        if (input_cur < input_len)
            fb_char(cx, py, (uint8_t)input[input_cur], COL_TERM_BG, TRANSPARENT);
    }
}

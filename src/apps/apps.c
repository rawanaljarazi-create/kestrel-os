/* Built-in apps: compositor-hosted clients that reach services over IPC */
#include "apps.h"

const app_desc_t app_desc[APP_COUNT] = {
    { "Terminal", 36, 56, 600, 400, 0xE8A86Au },
    { "Kernel & IPC Monitor", 486, 140, 512, 484, 0x8CCFE6u },
    { "Notes", 120, 120, 420, 340, 0x86DDB0u },
    { "Calculator", 640, 96, 292, 452, 0xE58A7Au },  /* 0.3.0: +32px so the 0 . = row has 18px bottom padding */
    { "About KestrelOS", 300, 150, 440, 372, 0xC9CEDBu },
};
const char *app_name(int a) { return a >= 0 && a < APP_COUNT ? app_desc[a].name : "?"; }
static int port_of(const char *n) { return ipc_lookup(n); }

/* ---------------- Terminal ---------------- */
#define TL 200
#define TCOLS 66
static char tl[TL][TCOLS + 1]; static uint32_t tcol[TL]; static int tn;
static char tin[64]; static int inl;
static void tput(uint32_t c, const char *s)
{
    while (1) {
        int n = 0; while (s[n] && s[n] != '\n' && n < TCOLS) n++;
        char *d = tl[tn % TL]; memcpy(d, s, (size_t)n); d[n] = 0; tcol[tn % TL] = c; tn++;
        s += n; if (*s == '\n') s++; else if (!*s) break;
        if (!*s) break;
    }
}
static void pad(char *b, const char *s, int w) { int l = (int)strlen(b); kstrcat(b, s, 128); int k = (int)strlen(b) - l; while (k++ < w) kstrcat(b, " ", 128); }
static void padu(char *b, uint64_t v, int w) { char t[24]; utoa_dec(v, t, 24); pad(b, t, w); }
static const char *st_name(int s) { return s == T_READY ? "ready" : s == T_SLEEP ? "sleep" : s == T_BLOCKED ? "ipc-wait" : s == T_DEAD ? "dead" : "?"; }
static void caps_str(uint32_t c, char *o, int n)
{
    o[0] = 0;
    if (c == 0xFFFFFFFFu) { kstrlcpy(o, "ALL", n); return; }
    for (int i = 1; i < CAP_COUNT; i++) if (c & (1u << i)) { char ab[3] = { cap_names[i][0], cap_names[i][1], 0 }; if (o[0]) kstrcat(o, " ", n); kstrcat(o, ab, n); }
}
static void term_exec(char *cmd)
{
    char line[128];
    kstrlcpy(line, "kestrel ~ $ ", 128); kstrcat(line, cmd, 128); tput(0x1, line);
    while (*cmd == ' ') cmd++;
    if (!*cmd) return;
    const sysmon_snapshot_t *s = comp_snapshot();
    if (!strcmp(cmd, "help")) {
        tput(C_DIM, "help uname services|ps ipc caps notify <msg> dust apps");
        tput(C_DIM, "hw pci usb acpi open <app> mem uptime ls cat <file>");
        tput(C_DIM, "echo clear reboot poweroff");
    } else if (!strcmp(cmd, "uname")) tput(C_TEXT, "KestrelOS " KESTREL_VERSION " Microkernel x86_64");
    else if (!strcmp(cmd, "uname -a")) { const hw_snapshot_t *h = comp_hw(); ksnprintf(line, 128, "KestrelOS kestrel " KESTREL_VERSION "-microkernel x86_64 %s multiboot2 %ux%ux32", h->uefi ? "uefi" : "bios", h->fb.width, h->fb.height); tput(C_TEXT, line); }
    else if (!strcmp(cmd, "hw") || !strcmp(cmd, "sysinfo")) {
        const hw_snapshot_t *h = comp_hw();
        ksnprintf(line, 128, "boot      %s (%s)", h->uefi ? "UEFI" : "legacy BIOS", h->loader); tput(C_AMBER, line);
        ksnprintf(line, 128, "cpu       %s", h->cpu); tput(C_TEXT, line);
        ksnprintf(line, 128, "memory    %lu MiB usable", (unsigned long)(h->ram >> 20)); tput(C_TEXT, line);
        ksnprintf(line, 128, "display   %ux%ux32 pitch %u @0x%lx %s", h->fb.width, h->fb.height, h->fb.pitch, (unsigned long)h->fb.addr, h->fb.red_shift == 16 ? "XRGB" : "BGRX"); tput(C_TEXT, line);
        ksnprintf(line, 128, "acpi      %s rev %d %s  %d cpu  S5 %s", h->acpi.ok ? "yes" : "no", h->acpi.rev, h->acpi.oem, h->acpi.ncpu, h->acpi.s5_ok ? "ok" : "-"); tput(C_TEXT, line);
        ksnprintf(line, 128, "pci       %d devices", h->npci); tput(C_TEXT, line);
        ksnprintf(line, 128, "usb       %s", h->xhci); tput(C_TEXT, line);
        int nk = 0, nt = 0, nm = 0; for (int i = 0; i < h->nusb; i++) { nk += h->usb[i].kind == USB_KBD; nt += h->usb[i].kind == USB_TABLET; nm += h->usb[i].kind == USB_MOUSE; }
        ksnprintf(line, 128, "input     usb kbd %d tablet %d mouse %d  ps/2 %s", nk, nt, nm, h->ps2 ? "yes" : "absent"); tput(C_MINT, line);
    } else if (!strcmp(cmd, "pci")) {
        const hw_snapshot_t *h = comp_hw();
        tput(C_AMBER, "BDF      VEN:DEV    CLASS              VENDOR");
        for (int i = 0; i < h->npci; i++) {
            const pci_dev_t *d = &h->pci[i];
            ksnprintf(line, 128, "%2x:%2x.%x  %4x:%4x  ", d->bus, d->dev, d->fn, d->vendor, d->device);
            pad(line, pci_class_name(d->cls, d->sub, d->prog), 19); kstrcat(line, pci_vendor_name(d->vendor), 128);
            tput(d->cls == 0x0C && d->sub == 3 ? C_MINT : C_TEXT, line);
        }
    } else if (!strcmp(cmd, "usb")) {
        const hw_snapshot_t *h = comp_hw();
        tput(C_ICE, h->xhci);
        if (!h->nusb) tput(C_DIM, "no USB HID devices");
        for (int i = 0; i < h->nusb; i++) {
            const usb_dev_info_t *u = &h->usb[i];
            ksnprintf(line, 128, "port %d slot %d  %4x:%4x  %s  %lu reports", u->port, u->slot, u->vid, u->pid,
                u->kind == USB_KBD ? "HID keyboard" : u->kind == USB_TABLET ? "HID tablet (abs)" : "HID mouse", (unsigned long)u->reports);
            tput(C_TEXT, line);
        }
    } else if (!strcmp(cmd, "acpi")) {
        const hw_snapshot_t *h = comp_hw(); const acpi_info_t *x = &h->acpi;
        if (!x->ok) tput(C_ROSE, "acpi: no RSDP (legacy power paths)");
        else {
            ksnprintf(line, 128, "RSDP rev %d OEM %s", x->rev, x->oem); tput(C_TEXT, line);
            ksnprintf(line, 128, "tables %s", x->tables); tput(C_TEXT, line);
            ksnprintf(line, 128, "PM1a_CNT 0x%x  SLP_TYPa %u  reset %s 0x%lx=0x%x", x->pm1a_cnt, x->slp_typa, x->reset_ok ? "yes" : "no", (unsigned long)x->reset_addr, x->reset_val); tput(C_TEXT, line);
            ksnprintf(line, 128, "LAPIC 0x%lx  IOAPIC 0x%lx  %d cpu", (unsigned long)x->lapic, (unsigned long)x->ioapic, x->ncpu); tput(C_TEXT, line);
        }
    }
    else if (!strcmp(cmd, "services") || !strcmp(cmd, "ps")) {
        comp_refresh_snapshot();
        tput(C_AMBER, "PID NAME        STATE     SENT   RECV   CAPS");
        for (int i = 0; i < s->ntasks; i++) {
            const task_info_t *t = &s->t[i]; char c[64];
            line[0] = 0; padu(line, (uint64_t)t->id, 4); pad(line, t->name, 12); pad(line, st_name(t->state), 10);
            padu(line, t->sent, 7); padu(line, t->recvd, 7); caps_str(t->caps, c, 64); kstrcat(line, c, 128);
            tput(C_TEXT, line);
        }
    } else if (!strcmp(cmd, "ipc")) {
        comp_refresh_snapshot();
        tput(C_AMBER, "PORT NAME          OWNER        MSGS    QUEUED");
        for (int i = 0; i < s->nports; i++) {
            const port_info_t *p = &s->p[i];
            if (strchr(p->name, '.')) continue;
            line[0] = 0; padu(line, (uint64_t)i, 5); pad(line, p->name, 14);
            const char *on = "?"; for (int k = 0; k < s->ntasks; k++) if (s->t[k].id == p->owner) on = s->t[k].name;
            pad(line, on, 13); padu(line, p->msgs, 8); padu(line, (uint64_t)p->depth, 4); tput(C_TEXT, line);
        }
        kstrlcpy(line, "total ", 128); kcatu(line, s->ipc_total, 128); kstrcat(line, " msgs  rate ", 128); kcatu(line, s->ipc_rate, 128);
        kstrcat(line, "/s  denied ", 128); kcatu(line, s->ipc_denied, 128); tput(C_ICE, line);
    } else if (!strcmp(cmd, "caps")) {
        for (int i = 0; i < s->ntasks; i++) { char c[80]; line[0] = 0; pad(line, s->t[i].name, 12); caps_str(s->t[i].caps, c, 80); kstrcat(line, c, 128); tput(C_TEXT, line); }
    } else if (!strncmp(cmd, "notify", 6)) {
        const char *msg = cmd[6] ? cmd + 7 : "Hello from the terminal";
        ipc_msg_t m = { .type = MSG_NOTIFY_POST, .a = 420 };
        kstrlcpy(m.text, "Terminal\x1f", IPC_TEXT); kstrcat(m.text, msg, IPC_TEXT);
        int r = ipc_send(port_of("notifyd"), &m);
        tput(r == 0 ? C_MINT : C_ROSE, r == 0 ? "-> notifyd: MSG_NOTIFY_POST delivered over IPC" : "notifyd refused the message");
    } else if (!strcmp(cmd, "dust")) {
        ipc_msg_t m = { .type = MSG_NOTIFY_DISMISS_ALL }; ipc_send(port_of("notifyd"), &m); tput(C_MINT, "-> notifyd: dissolving all toasts");
    } else if (!strcmp(cmd, "apps")) {
        ipc_msg_t m = { .type = MSG_APP_LIST }, r; if (ipc_call(port_of("appmgr"), &m, &r) == 0) tput(C_TEXT, r.text); else tput(C_ROSE, "appmgr timeout");
    } else if (!strncmp(cmd, "open ", 5)) {
        int f = -1; for (int i = 0; i < APP_COUNT; i++) if (!strncmp(app_desc[i].name, cmd + 5, 3) || (cmd[5] | 32) == (app_desc[i].name[0] | 32)) { f = i; break; }
        if (f >= 0) { comp_launch(f); tput(C_MINT, "-> appmgr: MSG_APP_LAUNCH"); } else tput(C_ROSE, "no such app");
    } else if (!strcmp(cmd, "mem")) {
        kstrlcpy(line, "RAM ", 128); kcatu(line, s->ram_total >> 20, 128); kstrcat(line, " MiB   heap used ", 128); kcatu(line, s->heap_used >> 10, 128);
        kstrcat(line, " KiB of ", 128); kcatu(line, s->heap_total >> 20, 128); kstrcat(line, " MiB", 128); tput(C_TEXT, line);
    } else if (!strcmp(cmd, "uptime")) { kstrlcpy(line, "up ", 128); kcatu(line, s->uptime_ms / 1000, 128); kstrcat(line, "s", 128); tput(C_TEXT, line); }
    else if (!strcmp(cmd, "ls")) { ipc_msg_t m = { .type = MSG_VFS_LIST }, r; if (ipc_call(port_of("vfsd"), &m, &r) == 0) tput(C_TEXT, r.text); }
    else if (!strncmp(cmd, "cat ", 4)) {
        static char buf[1024]; ipc_msg_t m = { .type = MSG_VFS_READ, .grant = buf, .grant_len = sizeof(buf) }, r;
        kstrlcpy(m.text, cmd + 4, IPC_TEXT);
        if (ipc_call(port_of("vfsd"), &m, &r) == 0 && r.a >= 0) tput(C_TEXT, buf); else tput(C_ROSE, "vfsd: no such file");
    } else if (!strncmp(cmd, "echo ", 5)) tput(C_TEXT, cmd + 5);
    else if (!strcmp(cmd, "clear")) tn = 0;
    else if (!strcmp(cmd, "reboot") || !strcmp(cmd, "poweroff")) { ipc_msg_t m = { .type = MSG_POWER, .a = cmd[0] == 'p' }; ipc_send(port_of("appmgr"), &m); }
    else { kstrlcpy(line, cmd, 128); kstrcat(line, ": command not found", 128); tput(C_ROSE, line); }
}

/* ---------------- Notes ---------------- */
static char notes[2048]; static int nlen, notes_loaded;
static void notes_save(void) { ipc_msg_t m = { .type = MSG_VFS_WRITE, .grant = notes, .grant_len = (uint64_t)nlen }, r; kstrlcpy(m.text, "notes.txt", IPC_TEXT); ipc_call(port_of("vfsd"), &m, &r); }

/* ---------------- Calculator (fixed point 1e6) ---------------- */
#define FX 1000000LL
static int64_t acc, curv; static int op, entering, frac_digits; static char cexpr[48];
static const char *ckeys[20] = { "C", "\x83", "%", "\x80", "7", "8", "9", "\x81", "4", "5", "6", "\x82", "1", "2", "3", "+", "0", "", ".", "=" };
static int flash = -1; static uint64_t flash_t;
static void fmt_fx(int64_t v, char *o)
{
    char t[32]; int neg = v < 0; if (neg) v = -v;
    o[0] = 0; if (neg) kstrcat(o, "\x82", 32);
    utoa_dec((uint64_t)(v / FX), t, 32); kstrcat(o, t, 32);
    int64_t f = v % FX; if (f) { kstrcat(o, ".", 32); char d[8]; int k = 0; int64_t div = FX / 10; while (f && k < 6) { d[k++] = (char)('0' + f / div); f %= div; div /= 10; } d[k] = 0; kstrcat(o, d, 32); }
}
static int64_t apply(int64_t a, int64_t b, int o) { return o == 1 ? a + b : o == 2 ? a - b : o == 3 ? a / FX * b + (a % FX) * b / FX : o == 4 ? (b ? a * 1000 / (b / 1000 ? b / 1000 : 1) : 0) : b; }
static void calc_key(int k)
{
    flash = k; flash_t = pit_ticks();
    const char *s = ckeys[k];
    if (k == 16 || (s[0] >= '1' && s[0] <= '9')) {
        int d = k == 16 ? 0 : s[0] - '0';
        if (!entering) { curv = 0; frac_digits = 0; entering = 1; }
        if (frac_digits) { if (frac_digits < 7) { int64_t p = FX; for (int i = 0; i < frac_digits; i++) p /= 10; curv += d * p; frac_digits++; } }
        else if (curv < 1000000000000LL) curv = curv * 10 + d * FX;
    } else if (k == 18) { if (!entering) { curv = 0; entering = 1; } if (!frac_digits) frac_digits = 1; }
    else if (k == 0) { acc = curv = 0; op = 0; entering = 0; frac_digits = 0; cexpr[0] = 0; }
    else if (k == 1) curv = -curv;
    else if (k == 2) curv /= 100;
    else {
        int nop = k == 15 ? 1 : k == 11 ? 2 : k == 7 ? 3 : k == 3 ? 4 : 0;
        if (op && entering) curv = apply(acc, curv, op);
        char t[32]; fmt_fx(curv, t);
        if (nop) { kstrlcpy(cexpr, t, 48); kstrcat(cexpr, " ", 48); kstrcat(cexpr, ckeys[k], 48); acc = curv; op = nop; }
        else { kstrlcpy(cexpr, "= ", 48); kstrcat(cexpr, t, 48); op = 0; }
        entering = 0; frac_digits = 0;
    }
}

void app_open(int a)
{
    if (a == APP_TERMINAL && tn == 0) { tput(C_AMBER, "KestrelOS " KESTREL_VERSION " Microkernel \x84 Terminal"); tput(C_DIM, "type 'help' \x84 every command below is an IPC round-trip"); }
    if (a == APP_NOTES && !notes_loaded) {
        ipc_msg_t m = { .type = MSG_VFS_READ, .grant = notes, .grant_len = sizeof(notes) }, r; kstrlcpy(m.text, "notes.txt", IPC_TEXT);
        if (ipc_call(port_of("vfsd"), &m, &r) == 0 && r.a >= 0) nlen = (int)r.a; notes_loaded = 1;
    }
}

void app_key(int a, int ch, int mods)
{
    (void)mods;
    if (a == APP_TERMINAL) {
        if (ch == KEY_ENTER) { tin[inl] = 0; term_exec(tin); inl = 0; }
        else if (ch == KEY_BACKSPACE) { if (inl) inl--; }
        else if (ch >= 32 && ch < 127 && inl < 60) tin[inl++] = (char)ch;
    } else if (a == APP_NOTES) {
        if (ch == KEY_BACKSPACE) { if (nlen) nlen--; }
        else if (ch == KEY_ENTER) { if (nlen < 2000) notes[nlen++] = '\n'; }
        else if (ch >= 32 && ch < 127 && nlen < 2000) notes[nlen++] = (char)ch;
        else return;
        notes[nlen] = 0; notes_save();
    } else if (a == APP_CALC) {
        const char *map = "C~%/789*456-123+0_.=";
        if (ch == KEY_ENTER) ch = '='; if (ch == KEY_BACKSPACE || ch == KEY_ESC) ch = 'C'; if (ch == 'c') ch = 'C';
        for (int k = 0; k < 20; k++) if (map[k] == ch) calc_key(k);
    }
}

static void calc_geom(int k, int w, int *bx, int *by, int *bw, int *bh)
{
    int r = k / 4, c = k % 4, gw = (w - 32 - 30) / 4;
    *bw = gw; *bh = 50; *bx = 16 + c * (gw + 10); *by = 112 + r * 58;
    if (k == 16) *bw = gw * 2 + 10;
}
void app_click(int a, int lx, int ly, int w, int h)
{
    (void)h;
    if (a == APP_CALC) for (int k = 0; k < 20; k++) {
        if (k == 17) continue; int bx, by, bw, bh; calc_geom(k, w, &bx, &by, &bw, &bh);
        if (lx >= bx && lx < bx + bw && ly >= by && ly < by + bh) calc_key(k);
    }
}

static void card(int x, int y, int w, int h) { g_rrect(x, y, w, h, 10, 0xFFFFFFu, 12); g_rrect_ring(x, y, w, h, 10, 0xFFFFFFu, 40, 10); }
static void fmt_k(uint64_t v, char *o) { o[0] = 0; if (v >= 10000) { kcatu(o, v / 1000, 24); kstrcat(o, "k", 24); } else kcatu(o, v, 24); }

static uint64_t prev_run[MAX_TASKS], prev_tick; static int cpu_pct[MAX_TASKS]; static int bar_s[MAX_PORTS];
void app_draw(int a, int x, int y, int w, int h, int focused)
{
    const sysmon_snapshot_t *s = comp_snapshot();
    if (a == APP_TERMINAL) {
        g_fill(x, y, w, h, 0x070A10u, 120);
        int lh = 18, rows = (h - 20) / lh, total = tn + 1, start = total - rows; if (start < 0) start = 0; if (start < tn - TL + 1) start = tn - TL + 1;
        int yy = y + 10;
        for (int i = start; i < total; i++, yy += lh) {
            if (i < tn) {
                const char *l = tl[i % TL];
                if (tcol[i % TL] == 1) { int o = g_text(F_MONO, x + 14, yy, "kestrel", C_AMBER, 255); o += g_text(F_MONO, x + 14 + o, yy, " ~ $ ", C_MUTED, 255); g_text(F_MONO, x + 14 + o, yy, l + 12, C_TEXT, 255); }
                else g_text(F_MONO, x + 14, yy, l, tcol[i % TL], 255);
            } else {
                int o = g_text(F_MONO, x + 14, yy, "kestrel", C_AMBER, 255); o += g_text(F_MONO, x + 14 + o, yy, " ~ $ ", C_MUTED, 255);
                tin[inl] = 0; o += g_text(F_MONO, x + 14 + o, yy, tin, C_TEXT, 255);
                if (focused && (pit_ticks() / 50) % 2 == 0) g_fill(x + 15 + o, yy + 1, 2, 15, C_AMBER, 230);
            }
        }
    } else if (a == APP_MONITOR) {
        uint64_t dt = s->ticks - prev_tick;
        if (dt >= 25) { for (int i = 0; i < s->ntasks; i++) { int id = s->t[i].id; cpu_pct[id] = (int)((s->t[i].run_ticks - prev_run[id]) * 100 / dt); prev_run[id] = s->t[i].run_ticks; } prev_tick = s->ticks; }
        char v[24]; const char *lab[4] = { "UPTIME", "IPC MSGS", "CTX SWITCHES", "HEAP IN USE" };
        int cw = (w - 28 - 24) / 4;
        for (int i = 0; i < 4; i++) {
            int cx = x + 14 + i * (cw + 8), cy = y + 12; card(cx, cy, cw, 62);
            g_text(F_CAPTION, cx + 10, cy + 8, lab[i], C_MUTED, 255);
            v[0] = 0;
            if (i == 0) { uint64_t u = s->uptime_ms / 1000; kcatu(v, u / 60, 24); kstrcat(v, ":", 24); if (u % 60 < 10) kstrcat(v, "0", 24); kcatu(v, u % 60, 24); }
            else if (i == 1) fmt_k(s->ipc_total, v); else if (i == 2) fmt_k(s->switches, v);
            else { kcatu(v, s->heap_used / 1024, 24); kstrcat(v, "K", 24); }
            g_text(F_LARGE, cx + 10, cy + 25, v, i == 1 ? C_ICE : C_TEXT, 255);
            if (i == 1) { char r[24] = "+"; kcatu(r, s->ipc_rate, 24); kstrcat(r, "/s", 24); g_text_right(F_CAPTION, cx + cw - 8, cy + 8, r, C_MINT, 255); }
        }
        int ty = y + 88;
        g_text(F_CAPTION, x + 16, ty, "TASKS", C_MUTED, 255); g_text(F_CAPTION, x + 150, ty, "CAPABILITIES", C_MUTED, 255);
        g_text_right(F_CAPTION, x + w - 110, ty, "CPU", C_MUTED, 255); g_text_right(F_CAPTION, x + w - 16, ty, "SENT / RECV", C_MUTED, 255);
        ty += 18;
        for (int i = 0; i < s->ntasks; i++, ty += 22) {
            const task_info_t *t = &s->t[i];
            uint32_t sc = t->state == T_DEAD ? C_ROSE : t->state == T_READY ? C_AMBER : C_MINT;
            if (i & 1) g_fill(x + 10, ty - 3, w - 20, 22, 0xFFFFFFu, 6);
            g_circle((x + 20) * 16, (ty + 8) * 16, 48, sc, 255);
            g_text(F_UI_SEMI, x + 30, ty, t->name, C_TEXT, 255);
            int bx = x + 150;
            if (t->caps == 0xFFFFFFFFu) { g_rrect(bx, ty + 1, 34, 16, 5, C_AMBER, 50); g_text(F_CAPTION, bx + 7, ty + 2, "ALL", C_AMBER, 255); }
            else for (int c = 1; c < CAP_COUNT && bx < x + w - 190; c++) if (t->caps & (1u << c)) {
                char ab[4] = { cap_names[c][0], cap_names[c][1], 0, 0 };
                g_rrect(bx, ty + 1, 24, 16, 5, C_ICE, 34); g_text_center(F_CAPTION, bx + 12, ty + 2, ab, C_ICE, 255); bx += 27;
            }
            int p = cpu_pct[t->id] > 100 ? 100 : cpu_pct[t->id];
            g_rrect(x + w - 168, ty + 6, 54, 5, 2, 0xFFFFFFu, 24); if (p) g_rrect(x + w - 168, ty + 6, 2 + p * 52 / 100, 5, 2, t->id ? C_ICE : C_MUTED, 230);
            char sr[32] = ""; fmt_k(t->sent, v); kstrcat(sr, v, 32); kstrcat(sr, " / ", 32); fmt_k(t->recvd, v); kstrcat(sr, v, 32);
            g_text_right(F_SMALL, x + w - 16, ty + 1, sr, C_DIM, 255);
        }
        ty += 8; g_text(F_CAPTION, x + 16, ty, "IPC PORTS \x84 MESSAGES", C_MUTED, 255); ty += 18;
        uint64_t mx = 1; for (int i = 0; i < s->nports; i++) if (!strchr(s->p[i].name, '.') && s->p[i].msgs > mx) mx = s->p[i].msgs;
        for (int i = 0; i < s->nports; i++) {
            const port_info_t *p = &s->p[i]; if (strchr(p->name, '.')) continue;
            int tgt = (int)(p->msgs * (uint64_t)(w - 200) / mx); bar_s[i] += (tgt - bar_s[i]) / 3 + (tgt > bar_s[i]);
            g_text(F_SMALL, x + 16, ty, p->name, C_TEXT, 255);
            g_rrect(x + 110, ty + 4, w - 200, 8, 4, 0xFFFFFFu, 16);
            g_rrect_grad(x + 110, ty + 4, bar_s[i] + 8, 8, 4, C_ICE, C_AMBER, 220);
            fmt_k(p->msgs, v); g_text_right(F_SMALL, x + w - 16, ty, v, C_DIM, 255);
            ty += 19;
        }
    } else if (a == APP_NOTES) {
        g_text(F_CAPTION, x + 16, y + 12, "NOTES.TXT \x84 STORED IN VFSD OVER IPC", C_MUTED, 255);
        int yy = y + 34, xx = x + 16;
        char word[64];
        const char *p = notes;
        while (*p && yy < y + h - 20) {
            if (*p == '\n') { yy += 21; xx = x + 16; p++; continue; }
            int n = 0; while (p[n] && p[n] != '\n' && p[n] != ' ' && n < 62) { word[n] = p[n]; n++; } if (p[n] == ' ') { word[n] = ' '; n++; } word[n] = 0;
            int ww = g_text_w(F_UI, word); if (xx + ww > x + w - 16) { yy += 21; xx = x + 16; }
            xx += g_text(F_UI, xx, yy, word, C_TEXT, 255); p += n;
        }
        if (focused && (pit_ticks() / 50) % 2 == 0) g_fill(xx + 1, yy + 1, 2, 17, C_MINT, 230);
    } else if (a == APP_CALC) {
        char t[32]; fmt_fx(curv, t);
        g_text_right(F_SMALL, x + w - 20, y + 16, cexpr, C_DIM, 255);
        g_text_right(F_DISPLAY, x + w - 18, y + 36, t, C_TEXT, 255);
        int mxp, myp; comp_mouse(&mxp, &myp);
        for (int k = 0; k < 20; k++) {
            if (k == 17) continue; int bx, by, bw, bh; calc_geom(k, w, &bx, &by, &bw, &bh); bx += x; by += y;
            int hv = mxp >= bx && mxp < bx + bw && myp >= by && myp < by + bh, fl = flash == k && pit_ticks() - flash_t < 12;
            int opk = (k % 4 == 3 && k != 19) , eq = k == 19;
            if (eq) g_rrect_grad(bx, by, bw, bh, 12, 0xF2BE86u, 0xD98E52u, fl ? 180 : 255);
            else g_rrect(bx, by, bw, bh, 12, opk ? C_AMBER : 0xFFFFFFu, (opk ? 46 : 16) + (hv ? 22 : 0) + (fl ? 40 : 0));
            g_rrect_ring(bx, by, bw, bh, 12, 0xFFFFFFu, 50, 8);
            g_text_center(F_TITLE, bx + bw / 2, by + 14, ckeys[k], eq ? 0x22140Au : opk ? 0xF6CFA2u : C_TEXT, 255);
        }
    } else if (a == APP_ABOUT) {
        int cx = x + w / 2;
        g_mask(&mask_logo_glow64, cx - 32, y + 16, C_AMBER, 120);
        g_mask_grad(&mask_logo64, cx - 32, y + 16, 0xF6D7B0u, C_AMBER, 255);
        g_text_center(F_LARGE, cx, y + 90, "KestrelOS", C_TEXT, 255);
        g_text_center(F_UI, cx, y + 122, "Version " KESTREL_VERSION " \x84 Modern Hardware Edition", C_DIM, 255);
        g_fill(x + 40, y + 150, w - 80, 1, 0xFFFFFFu, 24);
        char up[48] = ""; kcatu(up, s->uptime_ms / 1000, 48); kstrcat(up, " s \x84 ", 48); kcatu(up, s->ipc_total, 48); kstrcat(up, " IPC messages", 48);
        char mem[48] = ""; kcatu(mem, s->ram_total >> 20, 48); kstrcat(mem, " MiB RAM \x84 heap ", 48); kcatu(mem, s->heap_used >> 10, 48); kstrcat(mem, " KiB", 48);
        static hw_snapshot_t hcache; static int hc;
        if (!hc) { hcache = *comp_hw(); hc = 1; }
        char plat[64]; ksnprintf(plat, 64, "%s \x84 %ux%u \x84 %d PCI \x84 %d USB HID", hcache.uefi ? "UEFI" : "BIOS", hcache.fb.width, hcache.fb.height, hcache.npci, hcache.nusb);
        const char *k[6] = { "Kernel", "IPC", "Services", "Platform", "Uptime", "Memory" };
        const char *v[6] = { "Kestrel microkernel \x84 x86_64 \x84 Multiboot2", "typed ports \x84 capability-checked \x84 grants", "inputd \x84 usbd \x84 compositor \x84 notifyd \x84 vfsd \x84 \x85", plat, up, mem };
        for (int i = 0; i < 6; i++) { g_text_right(F_SMALL, x + 108, y + 164 + i * 22, k[i], C_MUTED, 255); g_text(F_SMALL, x + 120, y + 164 + i * 22, v[i], C_TEXT, 255); }
    }
}

/* KestrelOS 0.3.0 - ACPI: RSDP (mb2 tag 14/15) -> RSDT/XSDT -> FADT/DSDT(_S5)/MADT; APIC quiesce */
#include "kestrel.h"

static acpi_info_t ai;
const acpi_info_t *acpi_info(void) { return &ai; }
typedef struct { char sig[4]; uint32_t len; uint8_t rev, csum; char oem[6], oemt[8]; uint32_t oemrev, cid, crev; } __attribute__((packed)) sdt_t;

static int csum_ok(const void *p, uint32_t n) { uint8_t s = 0; for (uint32_t i = 0; i < n; i++) s += ((const uint8_t *)p)[i]; return s == 0; }
static const sdt_t *map_sdt(uint64_t a)
{
    if (!a) return 0;
    if (mm_map_mmio(a, 4096)) return 0;
    const sdt_t *t = (const sdt_t *)(uintptr_t)a;
    if (t->len < sizeof(sdt_t) || t->len > (16u << 20)) return 0;
    if (mm_map_mmio(a, t->len)) return 0;
    return t;
}
static int pkg_byte(const uint8_t *p, uint8_t *out)
{
    if (*p == 0x0A) { *out = p[1]; return 2; }
    if (*p == 0x00 || *p == 0x01) { *out = *p; return 1; }
    if (*p == 0xFF) { *out = 0xFF; return 1; }
    *out = 0; return 1;
}
static void parse_s5(const sdt_t *dsdt)
{
    const uint8_t *d = (const uint8_t *)dsdt; uint32_t n = dsdt->len;
    for (uint32_t i = sizeof(sdt_t); i + 8 < n; i++) {
        if (memcmp(d + i, "_S5_", 4)) continue;
        if (!(d[i - 1] == 0x08 || (d[i - 2] == 0x08 && d[i - 1] == '\\'))) continue;
        const uint8_t *p = d + i + 4;
        if (*p != 0x12) continue;
        p++;
        p += ((*p & 0xC0) >> 6) + 1;   /* PkgLength */
        p++;                            /* NumElements */
        p += pkg_byte(p, &ai.slp_typa);
        pkg_byte(p, &ai.slp_typb);
        ai.s5_ok = 1;
        return;
    }
}
static void parse_fadt(const sdt_t *f)
{
    const uint8_t *b = (const uint8_t *)f;
    ai.smi_cmd = (uint16_t)*(const uint32_t *)(b + 48);
    ai.acpi_enable = b[52];
    ai.pm1a_cnt = (uint16_t)*(const uint32_t *)(b + 64);
    ai.pm1b_cnt = (uint16_t)*(const uint32_t *)(b + 68);
    if (f->len >= 111) ai.boot_arch = *(const uint16_t *)(b + 109);
    if (f->len >= 129) {
        uint32_t flags = *(const uint32_t *)(b + 112);
        if (flags & (1u << 10)) { ai.reset_ok = 1; ai.reset_space = b[116]; ai.reset_addr = *(const uint64_t *)(b + 120); ai.reset_val = b[128]; }
    }
    uint64_t dsdt = *(const uint32_t *)(b + 40);
    if (f->len >= 148 && *(const uint64_t *)(b + 140)) dsdt = *(const uint64_t *)(b + 140);
    const sdt_t *d = map_sdt(dsdt);
    if (d && !memcmp(d->sig, "DSDT", 4)) parse_s5(d);
}
static void parse_madt(const sdt_t *m)
{
    const uint8_t *b = (const uint8_t *)m;
    ai.lapic = *(const uint32_t *)(b + 36);
    for (uint32_t o = 44; o + 2 <= m->len; ) {
        uint8_t t = b[o], l = b[o + 1]; if (l < 2) break;
        if (t == 0 && (b[o + 4] & 1)) ai.ncpu++;
        else if (t == 9 && (*(const uint32_t *)(b + o + 8) & 1)) ai.ncpu++;
        else if (t == 1) { if (!ai.ioapic) ai.ioapic = *(const uint32_t *)(b + o + 4); ai.nioapic++; }
        else if (t == 5) ai.lapic = *(const uint64_t *)(b + o + 4);
        o += l;
    }
}
void acpi_init(void)
{
    const bootinfo_t *bi = boot_info();
    memset(&ai, 0, sizeof(ai));
    ai.lapic = 0xFEE00000; ai.ioapic = 0xFEC00000;
    if (!bi->have_rsdp || memcmp(bi->rsdp, "RSD PTR ", 8)) { kprintf("[acpi] no RSDP from the bootloader: using legacy power paths\n"); return; }
    const uint8_t *r = bi->rsdp;
    ai.rev = r[15]; memcpy(ai.oem, r + 9, 6); ai.oem[6] = 0;
    uint64_t root = *(const uint32_t *)(r + 16); int xs = 0;
    if (ai.rev >= 2 && *(const uint64_t *)(r + 24)) { root = *(const uint64_t *)(r + 24); xs = 1; }
    const sdt_t *rt = map_sdt(root);
    if (!rt || !csum_ok(rt, rt->len)) { kprintf("[acpi] bad %s at 0x%lx\n", xs ? "XSDT" : "RSDT", (unsigned long)root); return; }
    int n = (int)((rt->len - sizeof(sdt_t)) / (xs ? 8 : 4));
    ai.tables[0] = 0;
    for (int i = 0; i < n; i++) {
        const uint8_t *e = (const uint8_t *)rt + sizeof(sdt_t) + i * (xs ? 8 : 4);
        uint64_t a = xs ? *(const uint64_t *)e : *(const uint32_t *)e;
        const sdt_t *t = map_sdt(a); if (!t) continue;
        char sg[6] = { t->sig[0], t->sig[1], t->sig[2], t->sig[3], ' ', 0 };
        kstrcat(ai.tables, sg, sizeof(ai.tables));
        if (!memcmp(t->sig, "FACP", 4)) parse_fadt(t);
        else if (!memcmp(t->sig, "APIC", 4)) parse_madt(t);
    }
    ai.ok = 1;
    kprintf("[acpi] RSDP rev %d OEM '%s' %s @0x%lx tables: %s\n", ai.rev, ai.oem, xs ? "XSDT" : "RSDT", (unsigned long)root, ai.tables);
    kprintf("[acpi] FADT PM1a_CNT=0x%x PM1b_CNT=0x%x _S5 %s SLP_TYPa=%u reset-reg %s(space %u addr 0x%lx val 0x%x) boot_arch=0x%x\n",
            ai.pm1a_cnt, ai.pm1b_cnt, ai.s5_ok ? "found" : "missing", ai.slp_typa, ai.reset_ok ? "yes" : "no",
            ai.reset_space, (unsigned long)ai.reset_addr, ai.reset_val, ai.boot_arch);
    kprintf("[acpi] MADT: %d CPU(s), LAPIC 0x%lx, %d IOAPIC(s) first @0x%lx\n", ai.ncpu, (unsigned long)ai.lapic, ai.nioapic, (unsigned long)ai.ioapic);
}

/* ---- APIC: firmware (esp. UEFI) may leave LAPIC/IOAPIC live; put the system into
   PIC virtual-wire mode so the 8259 + PIT path is the only interrupt source ---- */
static int lapic_on, x2;
static void lapic_w(uint32_t reg, uint32_t v) { if (x2) wrmsr(0x800 + (reg >> 4), v); else mmio_w32(ai.lapic + reg, v); }
static uint32_t lapic_r(uint32_t reg) { return x2 ? (uint32_t)rdmsr(0x800 + (reg >> 4)) : mmio_r32(ai.lapic + reg); }
void lapic_eoi(void) { if (lapic_on) lapic_w(0xB0, 0); }
void apic_quiesce(void)
{
    uint32_t a, b, cc, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(cc), "=d"(d) : "a"(1), "c"(0));
    if (!(d & (1u << 9))) { kprintf("[apic] no local APIC: pure 8259 mode\n"); return; }
    uint64_t base = rdmsr(0x1B);
    if (!(base & (1u << 11))) { kprintf("[apic] LAPIC globally disabled by firmware: pure 8259 mode\n"); return; }
    x2 = (base & (1u << 10)) != 0; ai.x2apic = x2;
    if (!x2) { ai.lapic = base & ~0xFFFull; mm_map_mmio(ai.lapic, 4096); }
    lapic_on = 1;
    lapic_w(0x80, 0);                 /* TPR: accept all */
    lapic_w(0x320, 0x10000);          /* LVT timer: masked */
    lapic_w(0x340, 0x10000);          /* perf counter masked */
    lapic_w(0x370, 0x10000);          /* LVT error masked */
    lapic_w(0x350, 0x700);            /* LINT0: ExtINT (8259 virtual wire) */
    lapic_w(0x360, 0x400);            /* LINT1: NMI */
    lapic_w(0xF0, lapic_r(0xF0) | 0x1FF); /* enable, spurious vector 0xFF */
    int masked = 0;
    if (ai.ioapic) {
        mm_map_mmio(ai.ioapic, 4096);
        mmio_w32(ai.ioapic, 1);
        int nred = (int)((mmio_r32(ai.ioapic + 0x10) >> 16) & 0xFF) + 1;
        if (nred > 0 && nred <= 240) for (int i = 0; i < nred; i++) {
            mmio_w32(ai.ioapic, 0x10 + 2 * i); uint32_t lo = mmio_r32(ai.ioapic + 0x10);
            mmio_w32(ai.ioapic, 0x10 + 2 * i); mmio_w32(ai.ioapic + 0x10, lo | 0x10000); masked++;
        }
    }
    kprintf("[apic] %s LAPIC @0x%lx -> virtual-wire (LINT0 ExtINT, timer masked); IOAPIC %d pins masked; 8259+PIT drive IRQs\n",
            x2 ? "x2APIC" : "xAPIC", (unsigned long)ai.lapic, masked);
}

int acpi_poweroff(void)
{
    if (!ai.ok || !ai.pm1a_cnt) return -1;
    if (ai.smi_cmd && ai.acpi_enable && !(inw(ai.pm1a_cnt) & 1)) {
        outb(ai.smi_cmd, ai.acpi_enable);
        for (int i = 0; i < 300000 && !(inw(ai.pm1a_cnt) & 1); i++) (void)inb(0x80);
    }
    kprintf("[acpi] S5 soft-off: PM1a_CNT 0x%x <- SLP_TYP %u | SLP_EN\n", ai.pm1a_cnt, ai.slp_typa);
    outw(ai.pm1a_cnt, (uint16_t)((inw(ai.pm1a_cnt) & 0x0203) | ((ai.slp_typa & 7) << 10) | (1 << 13)));
    if (ai.pm1b_cnt) outw(ai.pm1b_cnt, (uint16_t)(((ai.slp_typb & 7) << 10) | (1 << 13)));
    for (int i = 0; i < 1000000; i++) (void)inb(0x80);
    return -1;
}
int acpi_reboot(void)
{
    if (!ai.ok || !ai.reset_ok) return -1;
    kprintf("[acpi] FADT reset register: space %u addr 0x%lx <- 0x%x\n", ai.reset_space, (unsigned long)ai.reset_addr, ai.reset_val);
    if (ai.reset_space == 1) outb((uint16_t)ai.reset_addr, ai.reset_val);
    else if (ai.reset_space == 0) { mm_map_mmio(ai.reset_addr, 1); mmio_w8(ai.reset_addr, ai.reset_val); }
    else if (ai.reset_space == 2) { /* PCI config: bus 0, dev/fn/offset in address */
        int dev = (int)((ai.reset_addr >> 32) & 0xFFFF), fn = (int)((ai.reset_addr >> 16) & 0xFFFF), off = (int)(ai.reset_addr & 0xFFFF);
        uint32_t v = pci_read32(0, dev, fn, off & ~3); v &= ~(0xFFu << ((off & 3) * 8)); v |= (uint32_t)ai.reset_val << ((off & 3) * 8);
        pci_write32(0, dev, fn, off & ~3, v);
    }
    for (int i = 0; i < 1000000; i++) (void)inb(0x80);
    return -1;
}

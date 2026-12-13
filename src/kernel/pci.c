/* KestrelOS 0.3.0 - PCI bus scanner (config mechanism #1, works on i440FX, Q35 and real chipsets) */
#include "kestrel.h"

static pci_dev_t devs[PCI_MAX];
static int ndev;
uint32_t pci_read32(int b, int d, int f, int off)
{
    outd(0xCF8, 0x80000000u | ((uint32_t)b << 16) | ((uint32_t)d << 11) | ((uint32_t)f << 8) | (uint32_t)(off & 0xFC));
    return ind(0xCFC);
}
void pci_write32(int b, int d, int f, int off, uint32_t v)
{
    outd(0xCF8, 0x80000000u | ((uint32_t)b << 16) | ((uint32_t)d << 11) | ((uint32_t)f << 8) | (uint32_t)(off & 0xFC));
    outd(0xCFC, v);
}
int pci_count(void) { return ndev; }
const pci_dev_t *pci_get(int i) { return i >= 0 && i < ndev ? &devs[i] : 0; }

const char *pci_class_name(int c, int s, int p)
{
    switch (c) {
    case 0x01: return s == 0x01 ? "IDE controller" : s == 0x06 ? "SATA (AHCI)" : s == 0x08 ? "NVMe SSD" : s == 0x00 ? "SCSI storage" : "Storage";
    case 0x02: return "Ethernet";
    case 0x03: return s == 0x00 ? "VGA display" : "Display";
    case 0x04: return s == 0x03 ? "HD Audio" : "Multimedia";
    case 0x05: return "Memory ctrl";
    case 0x06: return s == 0x00 ? "Host bridge" : s == 0x01 ? "ISA/LPC bridge" : s == 0x04 ? "PCI bridge" : "Bridge";
    case 0x07: return "Serial/comm";
    case 0x08: return "System periph";
    case 0x09: return "Input ctrl";
    case 0x0C: if (s == 0x03) return p == 0x30 ? "USB xHCI" : p == 0x20 ? "USB EHCI" : p == 0x10 ? "USB OHCI" : "USB UHCI";
               return s == 0x05 ? "SMBus" : "Serial bus";
    case 0x0D: return "Wireless";
    case 0x00: return s == 0x01 ? "VGA (legacy)" : "Unclassified";
    case 0xFF: return "Misc";
    }
    return "Device";
}
const char *pci_vendor_name(int v)
{
    switch (v) {
    case 0x8086: return "Intel"; case 0x1022: return "AMD"; case 0x1002: return "AMD/ATI"; case 0x10DE: return "NVIDIA";
    case 0x1234: return "QEMU/Bochs"; case 0x1B36: return "Red Hat/QEMU"; case 0x1AF4: return "VirtIO"; case 0x15AD: return "VMware";
    case 0x80EE: return "VirtualBox"; case 0x10EC: return "Realtek"; case 0x14E4: return "Broadcom"; case 0x144D: return "Samsung";
    case 0x1912: return "Renesas"; case 0x1B21: return "ASMedia"; case 0x106B: return "Apple"; case 0x168C: return "Qualcomm";
    }
    return "?";
}

static void probe(int b, int d, int f)
{
    uint32_t id = pci_read32(b, d, f, 0);
    if ((id & 0xFFFF) == 0xFFFF || ndev >= PCI_MAX) return;
    pci_dev_t *p = &devs[ndev++];
    memset(p, 0, sizeof(*p));
    p->bus = (uint8_t)b; p->dev = (uint8_t)d; p->fn = (uint8_t)f;
    p->vendor = (uint16_t)id; p->device = (uint16_t)(id >> 16);
    uint32_t cr = pci_read32(b, d, f, 8);
    p->cls = (uint8_t)(cr >> 24); p->sub = (uint8_t)(cr >> 16); p->prog = (uint8_t)(cr >> 8); p->rev = (uint8_t)cr;
    p->irq = (uint8_t)pci_read32(b, d, f, 0x3C);
    uint8_t ht = (uint8_t)((pci_read32(b, d, f, 0x0C) >> 16) & 0x7F);
    if (ht != 0) return;
    /* size BARs with decoding disabled; leave the display adapter (live framebuffer) unsized */
    int sizing = p->cls != 0x03;
    uint32_t cmd = pci_read32(b, d, f, 4);
    if (sizing) pci_write32(b, d, f, 4, cmd & ~3u);
    for (int i = 0; i < 6; i++) {
        int off = 0x10 + i * 4;
        uint32_t lo = pci_read32(b, d, f, off);
        if (lo & 1) { p->bar[i] = lo & ~3u; if (sizing) { pci_write32(b, d, f, off, 0xFFFFFFFF); uint32_t m = pci_read32(b, d, f, off) & ~3u; pci_write32(b, d, f, off, lo); p->barsz[i] = m ? (uint16_t)(~m + 1) : 0; } continue; }
        int is64 = ((lo >> 1) & 3) == 2;
        uint64_t base = lo & ~0xFull; uint32_t hi = 0;
        if (is64 && i < 5) { hi = pci_read32(b, d, f, off + 4); base |= (uint64_t)hi << 32; }
        p->bar[i] = base;
        if (sizing) {
            pci_write32(b, d, f, off, 0xFFFFFFFF);
            uint64_t m = pci_read32(b, d, f, off) & ~0xFull;
            pci_write32(b, d, f, off, lo);
            if (is64 && i < 5) { pci_write32(b, d, f, off + 4, 0xFFFFFFFF); m |= (uint64_t)pci_read32(b, d, f, off + 4) << 32; pci_write32(b, d, f, off + 4, hi); }
            else m |= 0xFFFFFFFF00000000ull;
            p->barsz[i] = m ? (~m + 1) : 0;
        }
        if (is64 && i < 5) i++;
    }
    if (sizing) pci_write32(b, d, f, 4, cmd);
}

void pci_init(void)
{
    ndev = 0;
    for (int b = 0; b < 256; b++) for (int d = 0; d < 32; d++) {
        uint32_t id = pci_read32(b, d, 0, 0);
        if ((id & 0xFFFF) == 0xFFFF) continue;
        probe(b, d, 0);
        if ((pci_read32(b, d, 0, 0x0C) >> 16) & 0x80) for (int f = 1; f < 8; f++) probe(b, d, f);
    }
    kprintf("[pci] %d device(s) on the bus:\n", ndev);
    for (int i = 0; i < ndev; i++) {
        pci_dev_t *p = &devs[i];
        kprintf("[pci]   %x:%2x.%x  %4x:%4x  class %2x.%2x.%2x  %s (%s)", p->bus, p->dev, p->fn, p->vendor, p->device, p->cls, p->sub, p->prog,
                pci_class_name(p->cls, p->sub, p->prog), pci_vendor_name(p->vendor));
        for (int k = 0; k < 6; k++) if (p->bar[k]) kprintf("  BAR%d=0x%lx", k, (unsigned long)p->bar[k]);
        kprintf("\n");
    }
}

/* KestrelOS 0.3.0 - xHCI (USB 3.x) host controller driver + USB HID enumeration.
   Runs inside the 'usbd' service task (polled event ring, no IRQ/MSI needed).
   Supports boot-protocol keyboards (usb-kbd), boot mice (usb-mouse) and report-protocol
   absolute pointers parsed from the HID report descriptor (usb-tablet, touch panels). */
#include "kestrel.h"

#define TRB_NORMAL 1
#define TRB_SETUP 2
#define TRB_DATA 3
#define TRB_STATUS 4
#define TRB_LINK 6
#define TRB_ENABLE_SLOT 9
#define TRB_ADDRESS_DEV 11
#define TRB_CONFIG_EP 12
#define TRB_EVAL_CTX 13
#define TRB_RESET_EP 14
#define TRB_SET_DEQ 16
#define EV_TRANSFER 32
#define EV_CMD 33
#define EV_PORT 34

typedef struct { volatile uint32_t d[4]; } trb_t;
typedef struct { trb_t *t; int n, enq, cyc; } ring_t;

static uint64_t cap, op, rt, db;
static int max_slots, max_ports, csz, ok;
static char status[64] = "not found";
static uint64_t *dcbaa;
static ring_t cmdr;
static trb_t *evr; static int ev_deq, ev_cyc = 1, ev_n = 256;
static uint8_t port_major[256];
static volatile int cmd_done, cmd_cc, cmd_slot;
static volatile int ctl_done, ctl_cc, ctl_slot;
static volatile uint32_t port_changed[8];

typedef struct {
    int used, slot, port, speed, kind, iface, dci, mps;
    uint16_t vid, pid;
    ring_t tr;
    uint8_t *buf[8]; int buf_of[32];
    hid_layout_t lay;
    uint64_t reports;
} hid_t;
static hid_t hid[USB_MAX_HID];
typedef struct { int used, port, speed; ring_t ep0; uint8_t *in, *out, *cbuf; } slot_t;
static slot_t slots[33];

#define URING 128
static usb_report_t uring[URING];
static volatile unsigned ur, uw;

const char *xhci_status(void) { return status; }

static void ring_init(ring_t *r, int n)
{
    r->t = kmalloc_aligned((size_t)n * 16, 4096); r->n = n; r->enq = 0; r->cyc = 1;
    trb_t *l = &r->t[n - 1];
    l->d[0] = (uint32_t)(uintptr_t)r->t; l->d[1] = (uint32_t)((uint64_t)(uintptr_t)r->t >> 32); l->d[2] = 0;
    l->d[3] = (TRB_LINK << 10) | 2;   /* toggle cycle */
}
static uint64_t ring_push(ring_t *r, uint32_t d0, uint32_t d1, uint32_t d2, uint32_t d3)
{
    trb_t *t = &r->t[r->enq];
    t->d[0] = d0; t->d[1] = d1; t->d[2] = d2; mb();
    t->d[3] = (d3 & ~1u) | (uint32_t)r->cyc; mb();
    uint64_t at = (uint64_t)(uintptr_t)t;
    if (++r->enq == r->n - 1) {
        trb_t *l = &r->t[r->n - 1];
        l->d[3] = (TRB_LINK << 10) | 2 | (uint32_t)r->cyc; mb();
        r->cyc ^= 1; r->enq = 0;
    }
    return at;
}
static void doorbell(int i, uint32_t v) { mb(); mmio_w32(db + 4u * (uint32_t)i, v); }
static uint32_t *ctx(uint8_t *base, int idx) { return (uint32_t *)(base + (size_t)idx * (size_t)csz); }

static void push_report(int dev, const uint8_t *d, int len)
{
    unsigned n = (uw + 1) % URING; if (n == ur) return;
    usb_report_t *r = &uring[uw];
    r->dev = (uint8_t)dev; r->kind = (uint8_t)hid[dev].kind; r->len = (uint8_t)(len > 28 ? 28 : len);
    memcpy(r->data, d, r->len); uw = n;
}

static void poll_events(void)
{
    if (!ok) return;
    int any = 0;
    for (;;) {
        trb_t *e = &evr[ev_deq];
        uint32_t d3 = e->d[3];
        if ((int)(d3 & 1) != ev_cyc) break;
        any = 1;
        int type = (int)((d3 >> 10) & 0x3F), cc = (int)(e->d[2] >> 24), slot = (int)(d3 >> 24);
        if (type == EV_CMD) { cmd_cc = cc; cmd_slot = slot; cmd_done = 1; }
        else if (type == EV_PORT) { int p = (int)(e->d[0] >> 24); if (p > 0 && p < 256) port_changed[p / 32] |= 1u << (p % 32); }
        else if (type == EV_TRANSFER) {
            int epid = (int)((d3 >> 16) & 0x1F);
            if (epid == 1) { ctl_cc = cc; ctl_slot = slot; ctl_done = 1; }
            else for (int i = 0; i < USB_MAX_HID; i++) {
                hid_t *h = &hid[i];
                if (!h->used || h->slot != slot || h->dci != epid) continue;
                uint64_t p = (uint64_t)e->d[0] | ((uint64_t)e->d[1] << 32);
                int idx = (int)((p - (uint64_t)(uintptr_t)h->tr.t) / 16);
                if (idx < 0 || idx >= 32) break;
                int b = h->buf_of[idx];
                if (cc == 1 || cc == 13) {
                    int len = h->mps - (int)(e->d[2] & 0xFFFFFF);
                    if (len > 0) { push_report(i, h->buf[b], len); h->reports++; }
                }
                if (cc == 1 || cc == 13) {
                    uint64_t at = ring_push(&h->tr, (uint32_t)(uintptr_t)h->buf[b], 0, (uint32_t)h->mps, (TRB_NORMAL << 10) | (1 << 5) | (1 << 2));
                    h->buf_of[(at - (uint64_t)(uintptr_t)h->tr.t) / 16] = b;
                    doorbell(slot, (uint32_t)h->dci);
                } else if (h->reports < 1000000) { kprintf("[usbd] slot %d ep %d transfer error cc=%d\n", slot, epid, cc); h->reports = 1000000; }
                break;
            }
        }
        if (++ev_deq == ev_n) { ev_deq = 0; ev_cyc ^= 1; }
    }
    if (any) mmio_w64(rt + 0x20 + 0x18, (uint64_t)(uintptr_t)&evr[ev_deq] | 8);
}

static int wait_flag(volatile int *f, int ms)
{
    uint64_t dl = pit_ticks() + (uint64_t)(ms / 10 + 2);
    for (;;) {
        poll_events();
        if (*f) return 0;
        if (pit_ticks() > dl) return -1;
        sched_yield();
    }
}
static void msleep(int ms) { uint64_t dl = pit_ticks() + (uint64_t)(ms / 10 + 1); while (pit_ticks() < dl) { poll_events(); sched_yield(); } }

static int command(uint32_t d0, uint32_t d1, uint32_t d2, uint32_t d3)
{
    cmd_done = 0;
    ring_push(&cmdr, d0, d1, d2, d3);
    doorbell(0, 0);
    if (wait_flag(&cmd_done, 500)) { kprintf("[usbd] command type %u timed out\n", (d3 >> 10) & 0x3F); return -1; }
    return cmd_cc;
}

static int control(int slot, uint8_t rt_, uint8_t req, uint16_t val, uint16_t idx, uint16_t len, void *out)
{
    slot_t *s = &slots[slot];
    int in = (rt_ & 0x80) != 0;
    uint32_t trt = len ? (in ? 3u : 2u) : 0u;
    ring_push(&s->ep0, (uint32_t)rt_ | ((uint32_t)req << 8) | ((uint32_t)val << 16), (uint32_t)idx | ((uint32_t)len << 16), 8,
              (TRB_SETUP << 10) | (1 << 6) | (trt << 16));
    if (len) ring_push(&s->ep0, (uint32_t)(uintptr_t)s->cbuf, 0, len, (TRB_DATA << 10) | (in ? (1u << 16) : 0));
    ring_push(&s->ep0, 0, 0, 0, (TRB_STATUS << 10) | (1 << 5) | ((len && in) ? 0 : (1u << 16)));
    ctl_done = 0;
    doorbell(slot, 1);
    if (wait_flag(&ctl_done, 500)) return -1;
    if (ctl_cc != 1 && ctl_cc != 13) {
        if (ctl_cc == 6) {   /* STALL: reset EP0 and move its dequeue pointer past the failed TD */
            command(0, 0, 0, (TRB_RESET_EP << 10) | ((uint32_t)slot << 24) | (1u << 16));
            uint64_t dq = (uint64_t)(uintptr_t)&s->ep0.t[s->ep0.enq] | (uint64_t)s->ep0.cyc;
            command((uint32_t)dq, (uint32_t)(dq >> 32), 0, (TRB_SET_DEQ << 10) | ((uint32_t)slot << 24) | (1u << 16));
        }
        return -1;
    }
    if (in && len && out) memcpy(out, s->cbuf, len);
    return 0;
}

/* ---- HID report descriptor parser: finds buttons / X / Y / wheel of a pointer ---- */
static void hid_parse(const uint8_t *d, int n, hid_layout_t *L)
{
    memset(L, 0, sizeof(*L));
    uint32_t page = 0, rsize = 0, rcount = 0, rid = 0; int32_t lmin = 0, lmax = 0;
    uint32_t usages[16]; int nu = 0; uint32_t umin = 0, umax = 0; int have_range = 0;
    uint32_t bitpos[16] = {0};
    int got_x = 0;
    for (int i = 0; i < n; ) {
        uint8_t pfx = d[i];
        if (pfx == 0xFE) { i += 3 + (i + 1 < n ? d[i + 1] : 0); continue; }
        int sz = pfx & 3; if (sz == 3) sz = 4;
        int type = (pfx >> 2) & 3, tag = pfx >> 4;
        uint32_t v = 0; int32_t sv = 0;
        for (int k = 0; k < sz && i + 1 + k < n; k++) v |= (uint32_t)d[i + 1 + k] << (8 * k);
        sv = sz == 1 ? (int8_t)v : sz == 2 ? (int16_t)v : (int32_t)v;
        i += 1 + sz;
        if (type == 1) {           /* global */
            if (tag == 0) page = v; else if (tag == 1) lmin = sv; else if (tag == 2) lmax = (sv < lmin) ? (int32_t)v : sv;
            else if (tag == 7) rsize = v; else if (tag == 9) rcount = v; else if (tag == 8) rid = v;
        } else if (type == 2) {    /* local */
            uint32_t u = sz == 4 ? v : (page << 16) | v;
            if (tag == 0 && nu < 16) usages[nu++] = u; else if (tag == 1) { umin = u; have_range = 1; } else if (tag == 2) umax = u;
        } else if (type == 0) {    /* main */
            if (tag == 8) {        /* Input */
                uint32_t *bp = &bitpos[rid & 15];
                int constant = v & 1, rel = (v & 4) != 0;
                if (!constant) for (uint32_t f = 0; f < rcount; f++) {
                    uint32_t u = (int)f < nu ? usages[f] : nu ? usages[nu - 1] : have_range ? umin + f : 0;
                    if (have_range && !nu) { if (umax && u > umax) u = umax; }
                    uint32_t off = *bp + f * rsize;
                    if ((u >> 16) == 9 && !L->btn_cnt) { L->btn_off = (uint16_t)off; L->btn_cnt = (uint16_t)(rcount - f > 8 ? 8 : rcount - f); }
                    else if (u == 0x10030 && !got_x) { L->x_off = (uint16_t)off; L->x_size = (uint16_t)rsize; L->x_min = lmin; L->x_max = lmax; L->absolute = !rel; L->report_id = (uint8_t)rid; got_x = 1; }
                    else if (u == 0x10031 && !L->y_size) { L->y_off = (uint16_t)off; L->y_size = (uint16_t)rsize; L->y_min = lmin; L->y_max = lmax; }
                    else if (u == 0x10038 && !L->w_size) { L->w_off = (uint16_t)off; L->w_size = (uint16_t)rsize; }
                }
                *bp += rsize * rcount;
            }
            nu = 0; have_range = 0; umin = umax = 0;
        }
    }
    L->valid = got_x && L->y_size;
}

static const char *kind_name(int k) { return k == USB_KBD ? "keyboard" : k == USB_MOUSE ? "mouse" : k == USB_TABLET ? "tablet" : "device"; }

static void config_ep(int slot, hid_t **hs, int nh)
{
    slot_t *s = &slots[slot];
    memset(s->in, 0, (size_t)csz * 33);
    uint32_t *icc = ctx(s->in, 0), *sc = ctx(s->in, 1);
    int maxdci = 1;
    icc[1] = 1;
    for (int k = 0; k < nh; k++) { icc[1] |= 1u << hs[k]->dci; if (hs[k]->dci > maxdci) maxdci = hs[k]->dci; }
    memcpy(sc, ctx(s->out, 0), (size_t)csz);
    sc[0] = (sc[0] & ~(0x1Fu << 27)) | ((uint32_t)maxdci << 27);
    sc[3] = 0;
    for (int k = 0; k < nh; k++) {
        hid_t *h = hs[k];
        uint32_t *ep = ctx(s->in, 1 + h->dci);
        int iv = h->iface >> 8; /* bInterval stashed in upper bits */
        int e;
        if (s->speed == 1 || s->speed == 2) { int t = iv * 8; e = 3; while ((1 << (e + 1)) <= t && e < 10) e++; }
        else { e = iv ? iv - 1 : 0; if (e > 15) e = 15; }
        ring_init(&h->tr, 32);
        ep[0] = (uint32_t)e << 16;
        ep[1] = (3u << 1) | (7u << 3) | ((uint32_t)h->mps << 16);
        ep[2] = (uint32_t)(uintptr_t)h->tr.t | 1; ep[3] = 0;
        ep[4] = (uint32_t)h->mps | ((uint32_t)h->mps << 16);
    }
    int cc = command((uint32_t)(uintptr_t)s->in, 0, 0, (TRB_CONFIG_EP << 10) | ((uint32_t)slot << 24));
    if (cc != 1) { kprintf("[usbd] slot %d configure-endpoint failed cc=%d\n", slot, cc); for (int k = 0; k < nh; k++) hs[k]->used = 0; return; }
    for (int k = 0; k < nh; k++) {
        hid_t *h = hs[k];
        h->iface &= 0xFF;
        for (int b = 0; b < 8; b++) {
            h->buf[b] = kmalloc_aligned(64, 64);
            uint64_t at = ring_push(&h->tr, (uint32_t)(uintptr_t)h->buf[b], 0, (uint32_t)h->mps, (TRB_NORMAL << 10) | (1 << 5) | (1 << 2));
            h->buf_of[(at - (uint64_t)(uintptr_t)h->tr.t) / 16] = b;
        }
        doorbell(slot, (uint32_t)h->dci);
        kprintf("[usbd] port %d slot %d: %4x:%4x HID %s ready (iface %d, EP%d IN, %d-byte reports%s)\n", h->port, slot, h->vid, h->pid,
                kind_name(h->kind), h->iface, h->dci / 2, h->mps, h->kind == USB_TABLET ? ", absolute X/Y" : "");
    }
}

static void enumerate(int port)
{
    uint64_t pr = op + 0x400 + 0x10 * (uint64_t)(port - 1);
    uint32_t sc = mmio_r32(pr);
    if (!(sc & 1)) return;
    if (!(sc & 2)) {      /* not enabled: USB2 port needs a reset (USB3 links train automatically) */
        mmio_w32(pr, (sc & 0x0E00C3E0u) | (1u << 4));
        uint64_t dl = pit_ticks() + 50;
        while (!(mmio_r32(pr) & (1u << 21)) && pit_ticks() < dl) { poll_events(); sched_yield(); }
        sc = mmio_r32(pr);
        mmio_w32(pr, (sc & 0x0E00C3E0u) | (1u << 21) | (1u << 17));
        msleep(20);
        sc = mmio_r32(pr);
        if (!(sc & 2)) { kprintf("[usbd] port %d: reset failed (portsc 0x%x)\n", port, sc); return; }
    }
    int speed = (int)((sc >> 10) & 0xF);
    int mps0 = speed == 4 || speed >= 5 ? 512 : speed == 3 ? 64 : 8;
    int cc = command(0, 0, 0, TRB_ENABLE_SLOT << 10);
    if (cc != 1 || cmd_slot <= 0 || cmd_slot > 32) { kprintf("[usbd] port %d: enable-slot failed cc=%d\n", port, cc); return; }
    int slot = cmd_slot;
    slot_t *s = &slots[slot];
    memset(s, 0, sizeof(*s));
    s->used = 1; s->port = port; s->speed = speed;
    s->in = kmalloc_aligned((size_t)csz * 33, 4096); s->out = kmalloc_aligned((size_t)csz * 32, 4096); s->cbuf = kmalloc_aligned(1024, 64);
    ring_init(&s->ep0, 64);
    dcbaa[slot] = (uint64_t)(uintptr_t)s->out;
    uint32_t *icc = ctx(s->in, 0), *slc = ctx(s->in, 1), *ep0 = ctx(s->in, 2);
    icc[1] = 3;
    slc[0] = ((uint32_t)speed << 20) | (1u << 27);
    slc[1] = (uint32_t)port << 16;
    ep0[1] = (3u << 1) | (4u << 3) | ((uint32_t)mps0 << 16);
    ep0[2] = (uint32_t)(uintptr_t)s->ep0.t | 1; ep0[3] = 0; ep0[4] = 8;
    cc = command((uint32_t)(uintptr_t)s->in, 0, 0, (TRB_ADDRESS_DEV << 10) | ((uint32_t)slot << 24));
    if (cc != 1) { kprintf("[usbd] port %d: address-device failed cc=%d\n", port, cc); return; }
    uint8_t dd[18];
    if (control(slot, 0x80, 6, 0x0100, 0, 8, dd)) { kprintf("[usbd] port %d: GET_DESCRIPTOR(device) failed\n", port); return; }
    int real = speed >= 4 ? (1 << dd[7]) : dd[7];
    if (real && real != mps0) {
        memset(s->in, 0, (size_t)csz * 3);
        icc[1] = 2; ep0[1] = (3u << 1) | (4u << 3) | ((uint32_t)real << 16); ep0[2] = (uint32_t)(uintptr_t)s->ep0.t | 1; ep0[4] = 8;
        command((uint32_t)(uintptr_t)s->in, 0, 0, (TRB_EVAL_CTX << 10) | ((uint32_t)slot << 24));
    }
    if (control(slot, 0x80, 6, 0x0100, 0, 18, dd)) return;
    uint16_t vid = (uint16_t)(dd[8] | dd[9] << 8), pid = (uint16_t)(dd[10] | dd[11] << 8);
    uint8_t cfg[512];
    if (control(slot, 0x80, 6, 0x0200, 0, 9, cfg)) return;
    int tl = cfg[2] | cfg[3] << 8; if (tl > 512) tl = 512;
    if (control(slot, 0x80, 6, 0x0200, 0, (uint16_t)tl, cfg)) return;
    static const char *spd[] = { "?", "full", "low", "high", "super", "super+" };
    kprintf("[usbd] port %d (USB%d): %s-speed device %4x:%4x class %x, slot %d, EP0 mps %d\n", port, port_major[port] ? port_major[port] : 2,
            spd[speed < 6 ? speed : 0], vid, pid, dd[4], slot, real ? real : mps0);
    if (control(slot, 0x00, 9, cfg[5], 0, 0, 0)) { kprintf("[usbd] port %d: SET_CONFIGURATION failed\n", port); return; }
    hid_t *hs[3]; int nh = 0;
    int ic = -1, isub = 0, iproto = 0, inum = 0, rlen = 0;
    for (int o = 0; o + 2 <= tl && nh < 3; ) {
        int l = cfg[o], t = cfg[o + 1]; if (l < 2) break;
        if (t == 4) { inum = cfg[o + 2]; ic = cfg[o + 5]; isub = cfg[o + 6]; iproto = cfg[o + 7]; rlen = 0; }
        else if (t == 0x21 && l >= 9) rlen = cfg[o + 7] | cfg[o + 8] << 8;
        else if (t == 5 && ic == 3 && (cfg[o + 2] & 0x80) && (cfg[o + 3] & 3) == 3) {
            int slotfree = -1; for (int i = 0; i < USB_MAX_HID; i++) if (!hid[i].used) { slotfree = i; break; }
            if (slotfree < 0) break;
            hid_t *h = &hid[slotfree]; memset(h, 0, sizeof(*h));
            h->slot = slot; h->port = port; h->speed = speed; h->vid = vid; h->pid = pid;
            h->dci = (cfg[o + 2] & 0xF) * 2 + 1;
            h->mps = (cfg[o + 4] | cfg[o + 5] << 8) & 0x7FF; if (h->mps > 64) h->mps = 64; if (h->mps < 1) h->mps = 8;
            h->iface = inum | (cfg[o + 6] << 8);
            if (isub == 1 && iproto == 1) { h->kind = USB_KBD; control(slot, 0x21, 0x0B, 0, (uint16_t)inum, 0, 0); control(slot, 0x21, 0x0A, 0, (uint16_t)inum, 0, 0); }
            else if (isub == 1 && iproto == 2) { h->kind = USB_MOUSE; control(slot, 0x21, 0x0B, 0, (uint16_t)inum, 0, 0); }
            else {
                uint8_t rd[512]; if (rlen > 512) rlen = 512;
                if (rlen && !control(slot, 0x81, 6, 0x2200, (uint16_t)inum, (uint16_t)rlen, rd)) {
                    hid_parse(rd, rlen, &h->lay);
                    if (h->lay.valid) {
                        h->kind = h->lay.absolute ? USB_TABLET : USB_MOUSE;
                        kprintf("[usbd] HID report descriptor (%d bytes): id %d buttons@%d x%d X@%d/%d [%d..%d] Y@%d/%d [%d..%d] wheel@%d %s\n", rlen,
                                h->lay.report_id, h->lay.btn_off, h->lay.btn_cnt, h->lay.x_off, h->lay.x_size, h->lay.x_min, h->lay.x_max,
                                h->lay.y_off, h->lay.y_size, h->lay.y_min, h->lay.y_max, h->lay.w_off, h->lay.absolute ? "ABSOLUTE" : "relative");
                    }
                }
                control(slot, 0x21, 0x0A, 0, (uint16_t)inum, 0, 0);
            }
            if (h->kind) { h->used = 1; hs[nh++] = h; }
        }
        o += l;
    }
    if (!nh) { kprintf("[usbd] port %d: %4x:%4x has no supported HID interface (hubs/storage not supported yet)\n", port, vid, pid); return; }
    config_ep(slot, hs, nh);
}

static int xhci_init(const pci_dev_t *p)
{
    uint64_t bar = p->bar[0];
    uint64_t sz = p->barsz[0] ? p->barsz[0] : 0x10000;
    if (!bar) return -1;
    uint32_t cmd = pci_read32(p->bus, p->dev, p->fn, 4);
    pci_write32(p->bus, p->dev, p->fn, 4, cmd | 0x6);      /* memory space + bus master */
    if (mm_map_mmio(bar, sz)) { kprintf("[usbd] cannot map xHCI BAR 0x%lx\n", (unsigned long)bar); return -1; }
    cap = bar;
    uint32_t caplen = mmio_r8(cap), hcs1 = mmio_r32(cap + 4), hcs2 = mmio_r32(cap + 8), hcc1 = mmio_r32(cap + 0x10);
    op = cap + caplen; db = cap + (mmio_r32(cap + 0x14) & ~3u); rt = cap + (mmio_r32(cap + 0x18) & ~0x1Fu);
    max_slots = (int)(hcs1 & 0xFF); max_ports = (int)(hcs1 >> 24); csz = (hcc1 & 4) ? 64 : 32;
    if (max_slots > 32) max_slots = 32;
    /* extended capabilities: BIOS->OS handoff + supported-protocol port map */
    uint32_t xo = (hcc1 >> 16) * 4;
    for (int guard = 0; xo && guard < 64; guard++) {
        uint64_t a = cap + xo; uint32_t v = mmio_r32(a);
        if ((v & 0xFF) == 1) {
            mmio_w8(a + 3, 1);
            uint64_t dl = pit_ticks() + 100;
            while ((mmio_r32(a) & (1u << 16)) && pit_ticks() < dl) sched_yield();
            if (mmio_r32(a) & (1u << 16)) { kprintf("[usbd] BIOS did not release xHCI - forcing\n"); mmio_w8(a + 2, 0); }
            mmio_w32(a + 4, (mmio_r32(a + 4) & 0xE0000000u) & ~0x0000E01Fu);
            kprintf("[usbd] xHCI legacy handoff: OS owns the controller (SMI disabled)\n");
        } else if ((v & 0xFF) == 2) {
            int major = (int)(v >> 24); uint32_t d2 = mmio_r32(a + 8); int off = (int)(d2 & 0xFF), cnt = (int)((d2 >> 8) & 0xFF);
            for (int i = 0; i < cnt && off + i < 256; i++) port_major[off + i] = (uint8_t)major;
        }
        uint32_t nx = (v >> 8) & 0xFF; xo = nx ? xo + nx * 4 : 0;
    }
    mmio_w32(op, mmio_r32(op) & ~1u);
    uint64_t dl = pit_ticks() + 50;
    while (!(mmio_r32(op + 4) & 1) && pit_ticks() < dl) sched_yield();
    mmio_w32(op, 2);
    dl = pit_ticks() + 100;
    while (((mmio_r32(op) & 2) || (mmio_r32(op + 4) & (1u << 11))) && pit_ticks() < dl) sched_yield();
    if (mmio_r32(op + 4) & (1u << 11)) { kprintf("[usbd] xHCI reset timed out\n"); return -1; }
    mmio_w32(op + 0x38, (uint32_t)max_slots);
    dcbaa = kmalloc_aligned(256 * 8, 4096);
    int nsp = (int)(((hcs2 >> 21) & 0x1F) << 5 | ((hcs2 >> 27) & 0x1F));
    if (nsp) {
        uint64_t *sp = kmalloc_aligned((size_t)nsp * 8, 4096);
        for (int i = 0; i < nsp; i++) sp[i] = (uint64_t)(uintptr_t)kmalloc_aligned(4096, 4096);
        dcbaa[0] = (uint64_t)(uintptr_t)sp;
    }
    mmio_w64(op + 0x30, (uint64_t)(uintptr_t)dcbaa);
    ring_init(&cmdr, 64);
    mmio_w64(op + 0x18, (uint64_t)(uintptr_t)cmdr.t | 1);
    evr = kmalloc_aligned((size_t)ev_n * 16, 4096);
    uint64_t *erst = kmalloc_aligned(64, 64);
    erst[0] = (uint64_t)(uintptr_t)evr; erst[1] = (uint64_t)ev_n;
    uint64_t ir = rt + 0x20;
    mmio_w32(ir + 0, 0);                    /* IMAN: interrupts off, we poll */
    mmio_w32(ir + 8, 1);
    mmio_w64(ir + 0x18, (uint64_t)(uintptr_t)evr);
    mmio_w64(ir + 0x10, (uint64_t)(uintptr_t)erst);
    ev_deq = 0; ev_cyc = 1; ok = 1;
    mmio_w32(op, 1);                        /* Run */
    dl = pit_ticks() + 50;
    while ((mmio_r32(op + 4) & 1) && pit_ticks() < dl) sched_yield();
    for (int i = 1; i <= max_ports; i++) { uint64_t pr = op + 0x400 + 0x10 * (uint64_t)(i - 1); uint32_t sc = mmio_r32(pr); if (!(sc & (1u << 9))) mmio_w32(pr, (sc & 0x0E00C3E0u) | (1u << 9)); }
    ksnprintf(status, sizeof(status), "xHCI %x:%x.%x %d ports %d slots %s", p->bus, p->dev, p->fn, max_ports, max_slots, (hcc1 & 1) ? "AC64" : "AC32");
    kprintf("[usbd] %s, BAR0 0x%lx (%lu KiB), ctx %d bytes, %d scratchpads - running\n", status, (unsigned long)bar, (unsigned long)(sz >> 10), csz, nsp);
    return 0;
}

int sys_usb_drain(usb_report_t *out, int max)
{
    if (!cap_check(CAP_INPUT_HW, "usb_drain")) return -1;
    int n = 0;
    while (ur != uw && n < max) { out[n++] = uring[ur]; ur = (ur + 1) % URING; }
    return n;
}
const hid_layout_t *sys_hid_layout(int dev)
{
    if (!cap_check(CAP_INPUT_HW, "hid_layout")) return 0;
    return dev >= 0 && dev < USB_MAX_HID ? &hid[dev].lay : 0;
}
int sys_usb_list(usb_dev_info_t *out, int max)
{
    if (!cap_check(CAP_SYSINFO, "usb_list")) return -1;
    int n = 0;
    for (int i = 0; i < USB_MAX_HID && n < max; i++) if (hid[i].used) {
        usb_dev_info_t *o = &out[n++];
        o->used = 1; o->port = (uint8_t)hid[i].port; o->slot = (uint8_t)hid[i].slot; o->speed = (uint8_t)hid[i].speed; o->kind = (uint8_t)hid[i].kind;
        o->iface = (uint8_t)hid[i].iface; o->vid = hid[i].vid; o->pid = hid[i].pid; o->reports = hid[i].reports;
    }
    return n;
}

void usbd_main(void *arg)
{
    (void)arg;
    const pci_dev_t *x = 0; int nx = 0;
    for (int i = 0; i < pci_count(); i++) { const pci_dev_t *p = pci_get(i); if (p->cls == 0x0C && p->sub == 0x03 && p->prog == 0x30) { if (!x) x = p; nx++; } }
    if (!x) { kprintf("[usbd] online: no xHCI controller on PCI - USB input disabled (PS/2 fallback)\n"); for (;;) sched_sleep(1000); }
    kprintf("[usbd] online: %d xHCI controller(s); driving %x:%x.%x\n", nx, x->bus, x->dev, x->fn);
    if (xhci_init(x)) { kstrlcpy(status, "xHCI init failed", sizeof(status)); for (;;) sched_sleep(1000); }
    msleep(60);
    for (int p = 1; p <= max_ports; p++) enumerate(p);
    for (int i = 0; i < 8; i++) port_changed[i] = 0;
    int n = 0; for (int i = 0; i < USB_MAX_HID; i++) n += hid[i].used;
    kprintf("[usbd] enumeration done: %d HID interface(s) live\n", n);
    for (;;) {
        poll_events();
        for (int p = 1; p <= max_ports; p++) {
            if (!(port_changed[p / 32] & (1u << (p % 32)))) continue;
            port_changed[p / 32] &= ~(1u << (p % 32));
            uint64_t pr = op + 0x400 + 0x10 * (uint64_t)(p - 1);
            uint32_t sc = mmio_r32(pr);
            mmio_w32(pr, (sc & 0x0E00C3E0u) | (sc & 0x00FE0000u));      /* ack change bits */
            int known = 0; for (int i = 0; i < USB_MAX_HID; i++) if (hid[i].used && hid[i].port == p) known = 1;
            if ((sc & 1) && !known) { kprintf("[usbd] hot-plug on port %d\n", p); enumerate(p); }
            else if (!(sc & 1) && known) { for (int i = 0; i < USB_MAX_HID; i++) if (hid[i].used && hid[i].port == p) hid[i].used = 0; kprintf("[usbd] port %d unplugged\n", p); }
        }
        sched_sleep(1);
    }
}

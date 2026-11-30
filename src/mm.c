#include "kestrel.h"

#define MMAP_MAX 64
#define MB2_MAGIC 0x36D76289u

/* Multiboot2 tag types */
#define MB2_TAG_END   0
#define MB2_TAG_MMAP  6
#define MB2_TAG_FB    8

struct mb2_tag {
    uint32_t type;
    uint32_t size;
} __attribute__((packed));

struct mb2_mmap_entry {
    uint64_t base;
    uint64_t length;
    uint32_t type;
    uint32_t reserved;
} __attribute__((packed));

struct mb2_tag_mmap {
    uint32_t type;
    uint32_t size;
    uint32_t entry_size;
    uint32_t entry_version;
    struct mb2_mmap_entry entries[];
} __attribute__((packed));

struct mb2_tag_fb {
    uint32_t type;
    uint32_t size;
    uint64_t addr;
    uint32_t pitch;
    uint32_t width;
    uint32_t height;
    uint8_t  bpp;
    uint8_t  fb_type;
    uint16_t reserved;
    uint8_t  red_pos, red_size;
    uint8_t  green_pos, green_size;
    uint8_t  blue_pos, blue_size;
} __attribute__((packed));

static fb_info_t fb;
static mmap_entry_t mmap[MMAP_MAX];
static uint32_t mmap_n;
static uint64_t usable_total;

typedef struct free_block {
    size_t size;
    struct free_block *next;
} free_block_t;

static uint8_t *heap_base;
static uint8_t *heap_bump;
static uint8_t *heap_limit;
static free_block_t *free_list;
static uint64_t heap_used;

const fb_info_t *mb2_fb(void) { return &fb; }
uint32_t mmap_count(void) { return mmap_n; }
const mmap_entry_t *mmap_get(uint32_t i) { return i < mmap_n ? &mmap[i] : 0; }
uint64_t mem_total_usable(void) { return usable_total; }

static void *align_up_ptr(void *p, size_t a)
{
    uintptr_t v = (uintptr_t)p;
    v = (v + (a - 1)) & ~(a - 1);
    return (void *)v;
}

void mm_init(uint64_t magic, uint64_t mb2)
{
    memset(&fb, 0, sizeof(fb));
    mmap_n = 0;
    usable_total = 0;
    free_list = 0;
    heap_used = 0;

    if ((uint32_t)magic != MB2_MAGIC) {
        kprintf("[mm] bad multiboot2 magic 0x%x\n", (unsigned)magic);
        return;
    }

    /* mb2 info: first 8 bytes are total_size, reserved */
    uint8_t *p = (uint8_t *)(uintptr_t)mb2;
    uint32_t total = *(uint32_t *)p;
    uint8_t *end = p + total;
    p += 8;

    while (p + sizeof(struct mb2_tag) <= end) {
        struct mb2_tag *tag = (struct mb2_tag *)p;
        if (tag->type == MB2_TAG_END) break;
        if (tag->size < 8) break;

        if (tag->type == MB2_TAG_MMAP) {
            struct mb2_tag_mmap *m = (struct mb2_tag_mmap *)tag;
            uint8_t *e = (uint8_t *)m->entries;
            uint8_t *mend = p + tag->size;
            while (e + m->entry_size <= mend && mmap_n < MMAP_MAX) {
                struct mb2_mmap_entry *ent = (struct mb2_mmap_entry *)e;
                mmap[mmap_n].base = ent->base;
                mmap[mmap_n].length = ent->length;
                mmap[mmap_n].type = ent->type;
                mmap[mmap_n].reserved = ent->reserved;
                if (ent->type == 1) usable_total += ent->length;
                mmap_n++;
                e += m->entry_size;
            }
        } else if (tag->type == MB2_TAG_FB) {
            struct mb2_tag_fb *f = (struct mb2_tag_fb *)tag;
            fb.addr = f->addr;
            fb.pitch = f->pitch;
            fb.width = f->width;
            fb.height = f->height;
            fb.bpp = f->bpp;
            if (f->fb_type == 1 && f->bpp == 32) {
                fb.red_shift = f->red_pos;
                fb.red_size = f->red_size;
                fb.green_shift = f->green_pos;
                fb.green_size = f->green_size;
                fb.blue_shift = f->blue_pos;
                fb.blue_size = f->blue_size;
                fb.valid = 1;
            } else if (f->bpp == 32) {
                /* Assume XRGB 8:8:8 */
                fb.red_shift = 16; fb.red_size = 8;
                fb.green_shift = 8; fb.green_size = 8;
                fb.blue_shift = 0; fb.blue_size = 8;
                fb.valid = 1;
            }
            kprintf("[mm] framebuffer %ux%ux%u pitch=%u addr=0x%lx type=%u\n",
                    f->width, f->height, f->bpp, f->pitch,
                    (unsigned long)f->addr, f->fb_type);
            kprintf("[mm] color shifts R%u:%u G%u:%u B%u:%u\n",
                    f->red_pos, f->red_size, f->green_pos, f->green_size,
                    f->blue_pos, f->blue_size);
        }

        p += (tag->size + 7) & ~7u;
    }

    /* Heap: start after the kernel image, inside the largest usable region
       that contains _kernel_end. */
    uintptr_t kend = ((uintptr_t)_kernel_end + 0xFFF) & ~((uintptr_t)0xFFF);
    uint64_t best_end = 0;
    for (uint32_t i = 0; i < mmap_n; i++) {
        if (mmap[i].type != 1) continue;
        uint64_t a = mmap[i].base;
        uint64_t b = mmap[i].base + mmap[i].length;
        if (kend >= a && kend < b) {
            best_end = b;
            break;
        }
    }
    if (best_end < kend + 0x200000) {
        /* Fallback: 16 MiB after the kernel, still identity-mapped. */
        best_end = kend + 16ull * 1024 * 1024;
    }
    /* Cap the heap so we stay inside the 4 GiB identity map, and leave a
       little headroom below 4 GiB. */
    if (best_end > 0xC0000000ull) best_end = 0xC0000000ull;

    heap_base  = (uint8_t *)kend;
    heap_bump  = heap_base;
    heap_limit = (uint8_t *)(uintptr_t)best_end;
    kprintf("[mm] usable RAM %lu MiB, heap %p .. %p (%lu MiB)\n",
            (unsigned long)(usable_total / (1024 * 1024)),
            heap_base, heap_limit,
            (unsigned long)((best_end - kend) / (1024 * 1024)));
}

void *kmalloc(size_t n)
{
    if (n == 0) n = 1;
    n = (n + 15) & ~(size_t)15;

    /* Prefer a freelist block. */
    free_block_t **pp = &free_list;
    while (*pp) {
        if ((*pp)->size >= n) {
            free_block_t *b = *pp;
            *pp = b->next;
            heap_used += n;
            return (void *)b;
        }
        pp = &(*pp)->next;
    }

    uint8_t *p = (uint8_t *)align_up_ptr(heap_bump, 16);
    if (p + n + sizeof(size_t) > heap_limit) return 0;
    /* Store the requested size just before the payload? Keep it simple:
       we store size in a header so kfree knows how much to reclaim. */
    size_t *hdr = (size_t *)p;
    *hdr = n;
    p += 16;
    heap_bump = p + n;
    heap_used += n;
    return p;
}

void kfree(void *p)
{
    if (!p) return;
    size_t *hdr = (size_t *)((uint8_t *)p - 16);
    size_t n = *hdr;
    free_block_t *b = (free_block_t *)p;
    /* We only return the payload region to the freelist (the header stays
       reserved in front of p, which is also the start of the block). */
    b->size = n;
    b->next = free_list;
    free_list = b;
    if (heap_used >= n) heap_used -= n;
}

void heap_stats(uint64_t *used, uint64_t *freeb, uint64_t *total)
{
    uint64_t cap = (uint64_t)(heap_limit - heap_base);
    uint64_t freelist = 0;
    for (free_block_t *b = free_list; b; b = b->next) freelist += b->size;
    uint64_t bump_left = (uint64_t)(heap_limit - heap_bump);
    if (used) *used = heap_used;
    if (freeb) *freeb = bump_left + freelist;
    if (total) *total = cap;
}

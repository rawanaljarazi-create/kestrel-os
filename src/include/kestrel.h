#pragma once
/* KestrelOS 0.2.0 - microkernel core API */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>

#define KESTREL_NAME    "KestrelOS"
#define KESTREL_VERSION "0.2.0"
#define KESTREL_EDITION "Microkernel"
#define PIT_HZ 100

static inline void outb(uint16_t p, uint8_t v) { __asm__ volatile("outb %0, %1" :: "a"(v), "Nd"(p)); }
static inline uint8_t inb(uint16_t p) { uint8_t v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static inline void outw(uint16_t p, uint16_t v) { __asm__ volatile("outw %0, %1" :: "a"(v), "Nd"(p)); }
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
typedef struct { uint64_t base, length; uint32_t type, reserved; } mmap_entry_t;
typedef struct {
    uint32_t width, height, pitch, bpp;
    uint64_t addr;
    uint8_t red_shift, green_shift, blue_shift, red_size, green_size, blue_size;
    int valid;
} fb_info_t;

/* ---- capabilities (per-task bitmask, verified by the kernel) ---- */
#define CAP_IPC      (1u << 0)  /* may use the IPC bus at all          */
#define CAP_FB       (1u << 1)  /* may map the linear framebuffer      */
#define CAP_INPUT_HW (1u << 2)  /* may drain PS/2 IRQ rings            */
#define CAP_NOTIFY   (1u << 3)  /* may post to notifyd                 */
#define CAP_VFS      (1u << 4)  /* may talk to vfsd                    */
#define CAP_APPS     (1u << 5)  /* may talk to appmgr                  */
#define CAP_SYSINFO  (1u << 6)  /* may read kernel task/port tables    */
#define CAP_POWER    (1u << 7)  /* may reboot / power off              */
#define CAP_COMPOSE  (1u << 8)  /* may send to the compositor          */
#define CAP_SYSMON   (1u << 9)  /* may query sysmond                   */
#define CAP_COUNT 10
extern const char *const cap_names[CAP_COUNT];

/* ---- scheduler ---- */
#define MAX_TASKS 16
enum { T_FREE = 0, T_READY, T_SLEEP, T_BLOCKED, T_DEAD };
typedef void (*task_fn)(void *);
typedef struct task {
    int id, state;
    char name[16];
    uint64_t rsp;
    uint8_t *stack;
    size_t stack_size;
    uint32_t caps;
    uint64_t wake_tick;
    int wait_port, timed_out;
    int reply_port;
    task_fn entry;
    void *arg;
    volatile uint64_t run_ticks;
    uint64_t switches, sent, recvd, denied;
} task_t;

void sched_init(void);
int  task_spawn(const char *name, task_fn fn, void *arg, uint32_t caps, size_t stack);
void sched_yield(void);
void sched_sleep(uint32_t ticks);
void sched_idle_loop(void) __attribute__((noreturn));
void sched_tick(void);
task_t *task_current(void);
task_t *task_by_id(int id);
const char *task_name(int id);
uint64_t sched_switches(void);
int  cap_check(uint32_t cap, const char *what);

typedef struct { char name[16]; int id, state; uint32_t caps; uint64_t run_ticks, sent, recvd, denied, stack; } task_info_t;
int sys_task_snapshot(task_info_t *out, int max);   /* CAP_SYSINFO */

/* ---- IPC message bus ---- */
#define IPC_TEXT 112
typedef struct {
    uint32_t type;
    int32_t src;          /* kernel-stamped sender task id */
    int32_t reply_port;
    int32_t _r;
    int64_t a, b, c, d;
    const void *grant;    /* memory grant (HongMeng-style shared buffer) */
    uint64_t grant_len;
    char text[IPC_TEXT];
} ipc_msg_t;
#define MAX_PORTS 24
typedef struct { char name[16]; int owner; uint32_t send_cap; uint64_t msgs, dropped; int depth; } port_info_t;
void ipc_init(void);
int  ipc_port_create(const char *name, uint32_t send_cap);
int  ipc_lookup(const char *name);
int  ipc_lookup_wait(const char *name);
int  ipc_send(int port, ipc_msg_t *m);
int  ipc_recv(int port, ipc_msg_t *out);
int  ipc_recv_timeout(int port, ipc_msg_t *out, int ticks); /* 0 = poll */
int  ipc_poll(int port, ipc_msg_t *out);
int  ipc_call(int port, ipc_msg_t *m, ipc_msg_t *reply);
int  ipc_reply(const ipc_msg_t *req, ipc_msg_t *reply);
uint64_t ipc_total(void);
uint64_t ipc_denied_total(void);
int  sys_port_snapshot(port_info_t *out, int max);  /* CAP_SYSINFO */

/* ---- hardware brokered by the kernel ---- */
void fb_hw_init(void);
int  fb_hw_ready(void);
const fb_info_t *fb_hw_info(void);
uint32_t *fb_map(void);                     /* CAP_FB */
void ps2_init(void);
void ps2_irq(void);
int  sys_input_drain(uint16_t *out, int max); /* CAP_INPUT_HW; byte | aux<<8 */
int  sys_power(int how);                    /* CAP_POWER; 0 reboot, 1 poweroff */
void *sys_alloc(size_t n);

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
void  kstrlcpy(char *d, const char *s, size_t n);
void  kstrcat(char *d, const char *s, size_t n);
void  kcatu(char *d, uint64_t v, size_t n);
void  memcpy32(uint32_t *d, const uint32_t *s, size_t n);
/* cpu.c */
void gdt_init(void);
void idt_init(void);
void pic_init(void);
void pic_eoi(uint8_t irq);
void pit_init(void);
void isr_dispatch(regs_t *r);
void panic(const char *fmt, ...);
uint64_t pit_ticks(void);
uint64_t uptime_ms(void);
void rtc_read(int *h, int *m, int *s);
void cpuid_brand(char out[49]);
/* mm.c */
void mm_init(uint64_t magic, uint64_t mb2);
const fb_info_t *mb2_fb(void);
uint64_t mem_total_usable(void);
void *kmalloc(size_t n);
void  kfree(void *p);
void  heap_stats(uint64_t *used, uint64_t *freeb, uint64_t *total);
/* power.c */
void kestrel_reboot(void);
void kestrel_poweroff(void);
void kmain(uint64_t magic, uint64_t mb2);
extern uint8_t _kernel_end[];

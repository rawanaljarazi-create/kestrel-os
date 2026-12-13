/* KestrelOS microkernel: cooperative scheduler with isolated task contexts */
#include "kestrel.h"

extern void ctx_switch(uint64_t *old_rsp, uint64_t new_rsp);
static task_t tasks[MAX_TASKS];
static task_t *cur;
static uint64_t nswitch;
const char *const cap_names[CAP_COUNT] = { "IPC", "FB", "INPUT", "NOTIFY", "VFS", "APPS", "SYSINFO", "POWER", "COMPOSE", "SYSMON" };

void sched_init(void)
{
    memset(tasks, 0, sizeof(tasks));
    tasks[0].id = 0;
    tasks[0].state = T_READY;
    kstrlcpy(tasks[0].name, "kernel", 16);
    tasks[0].caps = 0xFFFFFFFFu;
    tasks[0].reply_port = -1;
    cur = &tasks[0];
    kprintf("[ukernel] scheduler online (task 0 'kernel' = idle)\n");
}

task_t *task_current(void) { return cur; }
task_t *task_by_id(int id) { return (id >= 0 && id < MAX_TASKS && tasks[id].state != T_FREE) ? &tasks[id] : 0; }
const char *task_name(int id) { task_t *t = task_by_id(id); return t ? t->name : "?"; }
uint64_t sched_switches(void) { return nswitch; }
void sched_tick(void) { if (cur) cur->run_ticks++; }

static void task_trampoline(void)
{
    cpu_sti();
    cur->entry(cur->arg);
    kprintf("[sched] task %d '%s' exited\n", cur->id, cur->name);
    cur->state = T_DEAD;
    for (;;) sched_yield();
}

int task_spawn(const char *name, task_fn fn, void *arg, uint32_t caps, size_t stack)
{
    int id = -1;
    for (int i = 1; i < MAX_TASKS; i++) if (tasks[i].state == T_FREE) { id = i; break; }
    if (id < 0) return -1;
    task_t *t = &tasks[id];
    memset(t, 0, sizeof(*t));
    t->id = id;
    kstrlcpy(t->name, name, 16);
    t->caps = caps;
    t->entry = fn;
    t->arg = arg;
    t->stack_size = stack;
    t->stack = kmalloc(stack);
    if (!t->stack) panic("task_spawn: out of memory");
    uint64_t *sp = (uint64_t *)(((uintptr_t)t->stack + stack) & ~(uintptr_t)15);
    *--sp = 0;
    *--sp = (uint64_t)(uintptr_t)task_trampoline;
    for (int i = 0; i < 6; i++) *--sp = 0;
    t->rsp = (uint64_t)(uintptr_t)sp;
    t->state = T_READY;
    /* private reply endpoint, created on the task's behalf */
    task_t *save = cur; cur = t;
    char rn[16]; kstrlcpy(rn, name, 12); kstrcat(rn, ".r", 16);
    t->reply_port = ipc_port_create(rn, 0);
    cur = save;
    char cbuf[96] = "";
    for (int c = 0; c < CAP_COUNT; c++) if (caps & (1u << c)) { if (cbuf[0]) kstrcat(cbuf, "|", 96); kstrcat(cbuf, cap_names[c], 96); }
    kprintf("[sched] spawn task %d %s  stack=%luK caps=0x%x [%s]\n", id, name, (unsigned long)(stack / 1024), caps, cbuf);
    return id;
}

void sched_yield(void)
{
    uint64_t now = pit_ticks();
    for (int i = 1; i < MAX_TASKS; i++) {
        task_t *t = &tasks[i];
        if ((t->state == T_SLEEP || t->state == T_BLOCKED) && t->wake_tick && now >= t->wake_tick) {
            t->state = T_READY; t->wake_tick = 0; t->timed_out = 1;
        }
    }
    task_t *prev = cur, *next = 0;
    for (int i = 1; i <= MAX_TASKS; i++) {
        task_t *t = &tasks[(prev->id + i) % MAX_TASKS];
        if (t->id != 0 && t->state == T_READY) { next = t; break; }
    }
    if (!next) next = &tasks[0];
    if (next == prev) return;
    cur = next;
    nswitch++;
    next->switches++;
    ctx_switch(&prev->rsp, next->rsp);
}

void sched_sleep(uint32_t ticks)
{
    cur->state = T_SLEEP;
    cur->wake_tick = pit_ticks() + (ticks ? ticks : 1);
    sched_yield();
}

void sched_idle_loop(void)
{
    for (;;) {
        sched_yield();
        __asm__ volatile("sti; hlt");
    }
}

int cap_check(uint32_t cap, const char *what)
{
    if (cur->caps & cap) return 1;
    cur->denied++;
    const char *cn = "?";
    for (int c = 0; c < CAP_COUNT; c++) if (cap == (1u << c)) cn = cap_names[c];
    kprintf("[cap] DENIED: task '%s' -> %s (missing CAP_%s)\n", cur->name, what, cn);
    return 0;
}

int sys_task_snapshot(task_info_t *out, int max)
{
    if (!cap_check(CAP_SYSINFO, "task_snapshot")) return -1;
    int n = 0;
    for (int i = 0; i < MAX_TASKS && n < max; i++) {
        task_t *t = &tasks[i];
        if (t->state == T_FREE) continue;
        kstrlcpy(out[n].name, t->name, 16);
        out[n].id = t->id; out[n].state = t->state; out[n].caps = t->caps;
        out[n].run_ticks = t->run_ticks; out[n].sent = t->sent; out[n].recvd = t->recvd;
        out[n].denied = t->denied; out[n].stack = t->stack_size;
        n++;
    }
    return n;
}

void *sys_alloc(size_t n) { return kmalloc(n); }
int sys_power(int how)
{
    if (!cap_check(CAP_POWER, how ? "poweroff" : "reboot")) return -1;
    if (how) kestrel_poweroff(); else kestrel_reboot();
    return 0;
}

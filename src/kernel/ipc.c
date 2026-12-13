/* KestrelOS microkernel: typed IPC message bus with capability-checked ports */
#include "kestrel.h"

#define PORT_Q 64
typedef struct {
    int used; char name[16]; int owner; uint32_t send_cap;
    ipc_msg_t q[PORT_Q]; int r, w; uint64_t msgs, dropped;
} port_t;
static port_t ports[MAX_PORTS];
static uint64_t total, denied_total;

void ipc_init(void) { memset(ports, 0, sizeof(ports)); kprintf("[ukernel] IPC bus online (%d ports x %d slots, %lu-byte messages)\n", MAX_PORTS, PORT_Q, (unsigned long)sizeof(ipc_msg_t)); }
uint64_t ipc_total(void) { return total; }
uint64_t ipc_denied_total(void) { return denied_total; }

int ipc_port_create(const char *name, uint32_t send_cap)
{
    for (int i = 0; i < MAX_PORTS; i++) if (!ports[i].used) {
        port_t *p = &ports[i];
        memset(p, 0, sizeof(*p));
        p->used = 1; kstrlcpy(p->name, name, 16); p->owner = task_current()->id; p->send_cap = send_cap;
        if (!strchr(name, '.')) kprintf("[ipc] port %d '%s' registered by %s (send requires 0x%x)\n", i, name, task_current()->name, send_cap);
        return i;
    }
    return -1;
}

int ipc_lookup(const char *name)
{
    for (int i = 0; i < MAX_PORTS; i++) if (ports[i].used && !strcmp(ports[i].name, name)) return i;
    return -1;
}

int ipc_lookup_wait(const char *name)
{
    int p;
    while ((p = ipc_lookup(name)) < 0) sched_sleep(1);
    return p;
}

int ipc_send(int port, ipc_msg_t *m)
{
    task_t *t = task_current();
    if (port < 0 || port >= MAX_PORTS || !ports[port].used) return -3;
    port_t *p = &ports[port];
    if (!(t->caps & CAP_IPC) || (p->send_cap && !(t->caps & p->send_cap))) {
        t->denied++; denied_total++;
        kprintf("[cap] DENIED: '%s' -> ipc_send('%s') needs 0x%x, holds 0x%x\n", t->name, p->name, p->send_cap, t->caps);
        return -2;
    }
    int nw = (p->w + 1) % PORT_Q;
    if (nw == p->r) { p->dropped++; return -1; }
    m->src = t->id;
    p->q[p->w] = *m;
    p->w = nw;
    p->msgs++; t->sent++; total++;
    task_t *o = task_by_id(p->owner);
    if (o && o->state == T_BLOCKED && o->wait_port == port) { o->state = T_READY; o->wake_tick = 0; o->timed_out = 0; }
    return 0;
}

static int pop(port_t *p, ipc_msg_t *out)
{
    if (p->r == p->w) return 0;
    *out = p->q[p->r];
    p->r = (p->r + 1) % PORT_Q;
    task_current()->recvd++;
    return 1;
}

int ipc_recv_timeout(int port, ipc_msg_t *out, int ticks)
{
    task_t *t = task_current();
    if (port < 0 || port >= MAX_PORTS || ports[port].owner != t->id) {
        kprintf("[cap] DENIED: '%s' tried to receive on a port it does not own\n", t->name);
        return -2;
    }
    port_t *p = &ports[port];
    uint64_t deadline = ticks > 0 ? pit_ticks() + (uint64_t)ticks : 0;
    for (;;) {
        if (pop(p, out)) return 1;
        if (ticks == 0) return 0;
        if (deadline && pit_ticks() >= deadline) return 0;
        t->state = T_BLOCKED; t->wait_port = port; t->wake_tick = deadline; t->timed_out = 0;
        sched_yield();
    }
}

int ipc_recv(int port, ipc_msg_t *out) { return ipc_recv_timeout(port, out, -1); }
int ipc_poll(int port, ipc_msg_t *out) { return ipc_recv_timeout(port, out, 0); }

int ipc_call(int port, ipc_msg_t *m, ipc_msg_t *reply)
{
    task_t *t = task_current();
    ipc_msg_t junk;
    while (ipc_poll(t->reply_port, &junk) == 1) {}
    m->reply_port = t->reply_port;
    int r = ipc_send(port, m);
    if (r < 0) return r;
    return ipc_recv_timeout(t->reply_port, reply, 200) == 1 ? 0 : -4;
}

int ipc_reply(const ipc_msg_t *req, ipc_msg_t *reply)
{
    if (req->reply_port < 0) return -1;
    reply->type = req->type;
    return ipc_send(req->reply_port, reply);
}

int sys_port_snapshot(port_info_t *out, int max)
{
    if (!cap_check(CAP_SYSINFO, "port_snapshot")) return -1;
    int n = 0;
    for (int i = 0; i < MAX_PORTS && n < max; i++) {
        port_t *p = &ports[i];
        if (!p->used) continue;
        kstrlcpy(out[n].name, p->name, 16);
        out[n].owner = p->owner; out[n].send_cap = p->send_cap; out[n].msgs = p->msgs; out[n].dropped = p->dropped;
        out[n].depth = (p->w - p->r + PORT_Q) % PORT_Q;
        n++;
    }
    return n;
}

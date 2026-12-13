/* notifyd, vfsd, appmgr, sysmond: isolated services that speak only IPC */
#include "ipc_proto.h"
#include "apps.h"

typedef struct { int used, id; uint64_t born, ttl; char title[40]; } ntoast_t;
static void nd_dissolve(int comp, ntoast_t *t, const char *why)
{
    ipc_msg_t m = { .type = MSG_TOAST_DISSOLVE, .a = t->id };
    ipc_send(comp, &m);
    kprintf("[notifyd] toast #%d '%s' %s -> dissolving into dust\n", t->id, t->title, why);
    t->used = 0;
}
void notifyd_main(void *arg)
{
    (void)arg;
    int port = ipc_port_create("notifyd", CAP_NOTIFY);
    int comp = ipc_lookup_wait("compositor");
    static ntoast_t ts[8];
    int next = 1;
    kprintf("[notifyd] online: toast lifecycle manager\n");
    for (;;) {
        ipc_msg_t m;
        if (ipc_recv_timeout(port, &m, 5) == 1) {
            if (m.type == MSG_NOTIFY_POST) {
                int live = 0, oldest = -1;
                for (int i = 0; i < 8; i++) if (ts[i].used) { live++; if (oldest < 0 || ts[i].born < ts[oldest].born) oldest = i; }
                if (live >= 3 && oldest >= 0) nd_dissolve(comp, &ts[oldest], "evicted");
                ntoast_t *t = 0;
                for (int i = 0; i < 8; i++) if (!ts[i].used) { t = &ts[i]; break; }
                if (!t) continue;
                t->used = 1; t->id = next++; t->born = pit_ticks(); t->ttl = m.a > 0 ? (uint64_t)m.a : 500;
                int k = 0; while (m.text[k] && m.text[k] != '\x1f' && k < 39) { t->title[k] = m.text[k]; k++; } t->title[k] = 0;
                ipc_msg_t s = m; s.type = MSG_TOAST_SHOW; s.a = t->id;
                ipc_send(comp, &s);
                kprintf("[notifyd] toast #%d '%s' posted by %s (ttl %lums)\n", t->id, t->title, task_name(m.src), (unsigned long)(t->ttl * 10));
            } else if (m.type == MSG_NOTIFY_DISMISS) {
                for (int i = 0; i < 8; i++) if (ts[i].used && ts[i].id == m.a) nd_dissolve(comp, &ts[i], "dismissed");
            } else if (m.type == MSG_NOTIFY_DISMISS_ALL) {
                for (int i = 0; i < 8; i++) if (ts[i].used) nd_dissolve(comp, &ts[i], "dismissed");
            }
        }
        uint64_t now = pit_ticks();
        for (int i = 0; i < 8; i++) if (ts[i].used && now - ts[i].born >= ts[i].ttl) nd_dissolve(comp, &ts[i], "expired");
    }
}

typedef struct { int used; char name[32]; char data[2048]; int len; } vfile_t;
static vfile_t files[8];
static vfile_t *vf_find(const char *n, int create)
{
    for (int i = 0; i < 8; i++) if (files[i].used && !strcmp(files[i].name, n)) return &files[i];
    if (!create) return 0;
    for (int i = 0; i < 8; i++) if (!files[i].used) { files[i].used = 1; kstrlcpy(files[i].name, n, 32); files[i].len = 0; return &files[i]; }
    return 0;
}
static void vf_put(const char *n, const char *s) { vfile_t *f = vf_find(n, 1); kstrlcpy(f->data, s, 2048); f->len = (int)strlen(f->data); }
void vfsd_main(void *arg)
{
    (void)arg;
    int port = ipc_port_create("vfsd", CAP_VFS);
    vf_put("readme.txt", "KestrelOS " KESTREL_VERSION " - a HongMeng-inspired microkernel.\nEvery service talks over typed, capability-checked IPC.");
    vf_put("notes.txt", "Notes live in vfsd and travel over IPC.\n\n- dust toasts: done\n- liquid glass: done\n");
    kprintf("[vfsd] online: in-memory store (readme.txt, notes.txt)\n");
    kprintf("[vfsd] capability self-test: requesting the framebuffer without CAP_FB...\n");
    if (!fb_map()) kprintf("[vfsd] self-test passed: kernel refused fb_map\n");
    for (;;) {
        ipc_msg_t m, r;
        if (ipc_recv(port, &m) != 1) continue;
        memset(&r, 0, sizeof(r));
        if (m.type == MSG_VFS_WRITE) {
            vfile_t *f = vf_find(m.text, 1);
            if (f) { int n = m.grant_len < 2047 ? (int)m.grant_len : 2047; memcpy(f->data, m.grant, (size_t)n); f->data[n] = 0; f->len = n; r.a = n; }
        } else if (m.type == MSG_VFS_READ) {
            vfile_t *f = vf_find(m.text, 0);
            r.a = -1;
            if (f && m.grant) { int n = f->len < (int)m.grant_len - 1 ? f->len : (int)m.grant_len - 1; memcpy((void *)m.grant, f->data, (size_t)n); ((char *)m.grant)[n] = 0; r.a = n; }
        } else if (m.type == MSG_VFS_LIST) {
            for (int i = 0; i < 8; i++) if (files[i].used) {
                kstrcat(r.text, files[i].name, IPC_TEXT); kstrcat(r.text, " (", IPC_TEXT);
                kcatu(r.text, (uint64_t)files[i].len, IPC_TEXT); kstrcat(r.text, "B)  ", IPC_TEXT);
            }
        }
        ipc_reply(&m, &r);
    }
}

void appmgr_main(void *arg)
{
    (void)arg;
    int port = ipc_port_create("appmgr", CAP_APPS);
    int comp = ipc_lookup_wait("compositor");
    int nd = ipc_lookup_wait("notifyd");
    int running[APP_COUNT] = {0};
    kprintf("[appmgr] online: %d built-in apps registered\n", APP_COUNT);
    sched_sleep(90);
    ipc_msg_t w = { .type = MSG_NOTIFY_POST, .a = 520, .b = 0 };
    kstrlcpy(w.text, "Welcome to KestrelOS " KESTREL_VERSION "\x1fMicrokernel online \x84 7 services over IPC", IPC_TEXT);
    ipc_send(nd, &w);
    for (;;) {
        ipc_msg_t m, r;
        if (ipc_recv(port, &m) != 1) continue;
        memset(&r, 0, sizeof(r));
        if (m.type == MSG_APP_LAUNCH && m.a >= 0 && m.a < APP_COUNT) {
            if (!running[m.a]) kprintf("[appmgr] launch %s (requested by %s)\n", app_name((int)m.a), task_name(m.src));
            running[m.a] = 1;
            ipc_msg_t o = { .type = MSG_WIN_OPEN, .a = m.a };
            ipc_send(comp, &o);
        } else if (m.type == MSG_APP_CLOSED && m.a >= 0 && m.a < APP_COUNT) {
            running[m.a] = 0;
            kprintf("[appmgr] %s closed\n", app_name((int)m.a));
        } else if (m.type == MSG_APP_LIST) {
            for (int i = 0; i < APP_COUNT; i++) { kstrcat(r.text, app_name(i), IPC_TEXT); kstrcat(r.text, running[i] ? "*  " : "  ", IPC_TEXT); }
            ipc_reply(&m, &r);
        } else if (m.type == MSG_POWER) {
            sys_power((int)m.a);
        }
    }
}

static sysmon_snapshot_t snap;
static hw_snapshot_t hws;
static void sm_refresh(uint64_t *last_total, uint64_t *last_tick)
{
    snap.ntasks = sys_task_snapshot(snap.t, MAX_TASKS);
    snap.nports = sys_port_snapshot(snap.p, MAX_PORTS);
    uint64_t now = pit_ticks();
    snap.ticks = now; snap.uptime_ms = uptime_ms();
    snap.ipc_total = ipc_total(); snap.ipc_denied = ipc_denied_total(); snap.switches = sched_switches();
    if (now - *last_tick >= 50) { snap.ipc_rate = (snap.ipc_total - *last_total) * PIT_HZ / (now - *last_tick); *last_total = snap.ipc_total; *last_tick = now; }
    heap_stats(&snap.heap_used, 0, &snap.heap_total);
    snap.ram_total = mem_total_usable();
    snap.idle_ticks = snap.t[0].run_ticks;
}
void sysmond_main(void *arg)
{
    (void)arg;
    int port = ipc_port_create("sysmond", CAP_SYSMON);
    uint64_t lt = 0, ltick = 0, next_log = 1000, last = 0;
    int health_done = 0;
    kprintf("[sysmond] online: task/capability/IPC/memory metrics\n");
    for (;;) {
        ipc_msg_t m;
        int got = ipc_recv_timeout(port, &m, 25);
        uint64_t now = pit_ticks();
        if (now - last >= 10 || got == 1) { sm_refresh(&lt, &ltick); last = now; }
        if (got == 1 && m.type == MSG_SYSMON_QUERY) {
            ipc_msg_t r; memset(&r, 0, sizeof(r));
            r.grant = &snap; r.grant_len = sizeof(snap);
            ipc_reply(&m, &r);
        } else if (got == 1 && m.type == MSG_SYSMON_HW) {
            ipc_msg_t r; memset(&r, 0, sizeof(r));
            if (sys_hw_snapshot(&hws) == 0) { r.grant = &hws; r.grant_len = sizeof(hws); }
            ipc_reply(&m, &r);
        }
        if (!health_done && now > 260) {
            const char *svc[7] = { "inputd", "compositor", "notifyd", "vfsd", "appmgr", "usbd", "sysmond" };
            int up = 0;
            for (int i = 0; i < 7; i++) {
                int ok = 0;
                for (int k = 0; k < snap.ntasks; k++) if (!strcmp(snap.t[k].name, svc[i]) && snap.t[k].state != T_DEAD) ok = 1;
                up += ok;
            }
            kprintf("[sysmond] health check: %d/7 services up, %lu IPC msgs, %lu denied\n", up, (unsigned long)snap.ipc_total, (unsigned long)snap.ipc_denied);
            int nd = ipc_lookup("notifyd");
            ipc_msg_t n = { .type = MSG_NOTIFY_POST, .a = 1400, .b = 1 };
            kstrlcpy(n.text, up == 7 ? "All services healthy\x1finputd \x84 usbd \x84 compositor \x84 notifyd \x84 vfsd" : "Service degraded\x1fsee serial log", IPC_TEXT);
            ipc_send(nd, &n);
            health_done = 1;
        }
        if (now >= next_log) {
            kprintf("[sysmond] t=%lus ipc=%lu msgs (%lu/s) switches=%lu heap=%luK\n", (unsigned long)(now / PIT_HZ),
                (unsigned long)snap.ipc_total, (unsigned long)snap.ipc_rate, (unsigned long)snap.switches, (unsigned long)(snap.heap_used / 1024));
            next_log = now + 1000;
        }
    }
}

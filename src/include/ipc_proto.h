#pragma once
#include "kestrel.h"
enum {
    MSG_KEY = 1, MSG_MOUSE,
    MSG_NOTIFY_POST = 10, MSG_NOTIFY_DISMISS, MSG_NOTIFY_DISMISS_ALL,
    MSG_TOAST_SHOW = 20, MSG_TOAST_DISSOLVE,
    MSG_VFS_WRITE = 30, MSG_VFS_READ, MSG_VFS_LIST,
    MSG_APP_LAUNCH = 40, MSG_APP_CLOSED, MSG_APP_LIST, MSG_POWER,
    MSG_WIN_OPEN = 50,
    MSG_SYSMON_QUERY = 60, MSG_SYSMON_HW,
};
enum { KEY_ENTER = 0x100, KEY_BACKSPACE, KEY_ESC, KEY_TAB, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5 };
#define MOD_SHIFT 1
#define MOD_CTRL 2
typedef struct {
    int ntasks, nports;
    task_info_t t[MAX_TASKS];
    port_info_t p[MAX_PORTS];
    uint64_t uptime_ms, ipc_total, ipc_rate, ipc_denied, switches, heap_used, heap_total, ram_total, idle_ticks, ticks;
} sysmon_snapshot_t;
const hw_snapshot_t *comp_hw(void);
void inputd_main(void *), compositor_main(void *), notifyd_main(void *), vfsd_main(void *), appmgr_main(void *), sysmond_main(void *);

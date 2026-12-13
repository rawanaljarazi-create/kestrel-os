#pragma once
#include "ipc_proto.h"
#include "gfx.h"
enum { APP_TERMINAL, APP_MONITOR, APP_NOTES, APP_CALC, APP_ABOUT, APP_COUNT };
typedef struct { const char *name; int x, y, w, h; uint32_t accent; } app_desc_t;
extern const app_desc_t app_desc[APP_COUNT];
const char *app_name(int app);
void app_open(int app);
void app_draw(int app, int x, int y, int w, int h, int focused);
void app_key(int app, int ch, int mods);
void app_click(int app, int lx, int ly, int w, int h);
const sysmon_snapshot_t *comp_snapshot(void);
void comp_refresh_snapshot(void);
void comp_launch(int app);
void comp_mouse(int *x, int *y);
#define C_TEXT 0xE6EAF0u
#define C_DIM 0x98A2B3u
#define C_MUTED 0x6B7486u
#define C_AMBER 0xE8A86Au
#define C_ICE 0x8CCFE6u
#define C_MINT 0x86DDB0u
#define C_ROSE 0xE58A7Au

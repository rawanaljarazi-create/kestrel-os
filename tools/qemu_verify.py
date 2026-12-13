#!/usr/bin/env python3
# KestrelOS 0.3.0 headless QEMU verification (QMP-driven).
#   uefi  : OVMF + q35 (i8042=off) + qemu-xhci + usb-kbd + usb-tablet, -vga std  -> keyboard/tablet via USB only
#   virtio: OVMF + q35 + xhci + virtio-vga (GOP) boot check
#   bios  : SeaBIOS + i440FX + PS/2 keyboard/mouse regression
import socket, json, time, subprocess, os, sys, re, shutil
VER = '0.3.0'; R = 'releases'; ISO = R + '/kestrelos-%s-x86_64.iso' % VER
mode = sys.argv[1] if len(sys.argv) > 1 else 'uefi'
SOCK = '/tmp/kestrel-qmp-%s.sock' % mode
LOG = R + '/kestrel-%s-%s-serial.log' % (VER, mode)
SHOTS = '/tmp/kshots-' + mode
shutil.rmtree(SHOTS, ignore_errors=True); os.makedirs(SHOTS)
try: os.unlink(SOCK)
except FileNotFoundError: pass
base = ['qemu-system-x86_64', '-m', '512M', '-cdrom', ISO, '-display', 'none', '-rtc', 'base=localtime',
        '-serial', 'file:' + LOG, '-qmp', 'unix:' + SOCK + ',server,nowait', '-no-reboot']
if mode in ('uefi', 'virtio'):
    shutil.copy('/usr/share/OVMF/OVMF_VARS_4M.fd', '/tmp/kestrel_vars_%s.fd' % mode + '')
    base += ['-machine', 'q35' + (',i8042=off' if mode == 'uefi' else ''),
             '-drive', 'if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd',
             '-drive', 'if=pflash,format=raw,file=/tmp/kestrel_vars_%s.fd' % mode + '',
             '-device', 'qemu-xhci,id=xhci', '-device', 'usb-kbd', '-device', 'usb-tablet']
    base += ['-vga', 'std'] if mode == 'uefi' else ['-vga', 'none', '-device', 'virtio-vga']
else:
    base += ['-machine', 'pc', '-vga', 'std']
q = subprocess.Popen(base)
for _ in range(100):
    if os.path.exists(SOCK): break
    time.sleep(0.1)
s = socket.socket(socket.AF_UNIX); s.connect(SOCK); f = s.makefile('rw')
def rd():
    while True:
        m = json.loads(f.readline())
        if 'event' not in m: return m
def cmd(c, **a):
    f.write(json.dumps({'execute': c, 'arguments': a} if a else {'execute': c}) + '\n'); f.flush(); return rd()
f.readline(); cmd('qmp_capabilities')
def log(): return open(LOG, errors='replace').read()
def wait_log(pat, t=40):
    t0 = time.time()
    while time.time() - t0 < t:
        if re.search(pat, log()): return True
        time.sleep(0.2)
    return False
n = [0]
def shot(tag):
    p = '%s/%s_%02d.ppm' % (SHOTS, tag, n[0]); n[0] += 1; cmd('screendump', filename=p); return p
def key(k): cmd('send-key', keys=[{'type': 'qcode', 'data': x} for x in k]); time.sleep(0.12)
QC = {' ': 'spc', '-': 'minus', '.': 'dot', '/': 'slash'}
def typ(t, enter=True):
    for ch in t:
        if ch == '+': key(['shift', 'equal'])
        elif ch == '=': key(['equal'])
        elif ch.isupper(): key(['shift', ch.lower()])
        else: key([QC.get(ch, ch)])
    if enter: key(['ret'])
ok = wait_log(r'compositor\] online: (\d+)x(\d+)', 60)
m = re.search(r'compositor\] online: (\d+)x(\d+)', log())
if not m: print('NO COMPOSITOR'); print(log()[-3000:]); q.kill(); sys.exit(1)
SW, SH = int(m.group(1)), int(m.group(2)); print('screen', SW, SH)
TOP = 30
def move(x, y):
    cmd('input-send-event', events=[{'type': 'abs', 'data': {'axis': 'x', 'value': int(x * 32767 / (SW - 1))}},
                                     {'type': 'abs', 'data': {'axis': 'y', 'value': int(y * 32767 / (SH - 1))}}]); time.sleep(0.15)
def click(x, y):
    move(x, y)
    cmd('input-send-event', events=[{'type': 'btn', 'data': {'down': True, 'button': 'left'}}]); time.sleep(0.12)
    cmd('input-send-event', events=[{'type': 'btn', 'data': {'down': False, 'button': 'left'}}]); time.sleep(0.25)
def dock(i): return ((SW - 312) // 2 + 12 + i * 60 + 24, SH - 84 + 12 + 24)
def calc_btn(k):
    wx = 640 * SW // 1024; w = 292; h = 452
    wy = TOP + (96 - TOP) * (SH - TOP) // (768 - TOP)
    if wx + w > SW - 8: wx = SW - 8 - w
    if wy + h > SH - 96: wy = SH - 96 - h
    if wy < TOP + 6: wy = TOP + 6
    r, c = k // 4, k % 4; gw = (w - 62) // 4
    bw = gw * 2 + 10 if k == 16 else gw
    return (wx + 16 + c * (gw + 10) + bw // 2, wy + 37 + 112 + r * 58 + 25)
res = {}
if mode in ('uefi', 'bios'):
    time.sleep(15)                      # let welcome + health toasts dissolve
    if mode == 'uefi':
        click(*dock(3)); time.sleep(1.2)            # tablet click on the Calculator dock icon
        for k in (4, 15, 5, 19): click(*calc_btn(k))  # 7 + 8 =
    else:
        key(['f4']); time.sleep(1.2); typ('7+8=', enter=False)
    key(['f1']); time.sleep(1.2)                     # keyboard: open Terminal
    typ('pci'); time.sleep(0.4); typ('hw'); time.sleep(0.6)
    move(SW // 2 - 40, SH // 2 + 60); time.sleep(1.0)
    desk = shot('desk')
    typ('notify Tap me and I turn to dust'); time.sleep(1.4)
    if mode == 'uefi': click(SW - 16 - 336 // 2, TOP + 14 + 30)   # tablet click on the toast -> dissolve
    else: typ('dust')
    for i in range(14): shot('dust'); time.sleep(0.15)
    typ('poweroff')
    try: q.wait(timeout=15); res['poweroff'] = 'qemu exited (rc %s)' % q.returncode
    except subprocess.TimeoutExpired: res['poweroff'] = 'TIMEOUT'; cmd('quit')
else:
    time.sleep(8); shot('desk'); cmd('quit')
q.wait(timeout=10)
L = log()
res['panics'] = len(re.findall(r'PANIC|panic\]|exception', L))
print(json.dumps(res))
print('shots', sorted(os.listdir(SHOTS)))

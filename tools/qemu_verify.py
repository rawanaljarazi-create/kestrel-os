#!/usr/bin/env python3
# Headless QEMU verification: boots the ISO, drives keyboard via QMP, captures screendumps.
import socket, json, time, subprocess, os, sys
R='releases'; ISO=R+'/kestrelos-0.2.0-x86_64.iso'; SOCK='/tmp/kestrel-qmp.sock'
for f in (SOCK,): 
    try: os.unlink(f)
    except FileNotFoundError: pass
os.makedirs('/tmp/kshots', exist_ok=True)
q=subprocess.Popen(['qemu-system-x86_64','-m','512M','-cdrom',ISO,'-boot','d','-vga','std','-display','none','-rtc','base=localtime',
    '-serial','file:'+R+'/kestrel-0.2.0-serial.log','-qmp','unix:'+SOCK+',server,nowait','-no-reboot'])
for _ in range(100):
    if os.path.exists(SOCK): break
    time.sleep(0.1)
s=socket.socket(socket.AF_UNIX); s.connect(SOCK); f=s.makefile('rw')
def rd():
    while True:
        m=json.loads(f.readline())
        if 'event' not in m: return m
def cmd(c,**a):
    f.write(json.dumps({'execute':c,'arguments':a} if a else {'execute':c})+'\n'); f.flush(); return rd()
f.readline(); cmd('qmp_capabilities')
n=[0]
def shot(tag):
    p='/tmp/kshots/%s_%02d.ppm'%(tag,n[0]); n[0]+=1; cmd('screendump',filename=p); return p
def key(k): cmd('send-key',keys=[{'type':'qcode','data':x} for x in k]); time.sleep(0.12)
def typ(t):
    for ch in t:
        if ch==' ': key(['spc'])
        elif ch=='-': key(['minus'])
        elif ch.isupper(): key(['shift',ch.lower()])
        else: key([ch])
    key(['ret'])
t0=time.time()
mode=sys.argv[1] if len(sys.argv)>1 else 'all'
# phase 1: wait for welcome toast to expire and dissolve; burst screenshots
while time.time()-t0<float(os.environ.get('DUSTWAIT','4.6')): time.sleep(0.1)
for i in range(34): shot('dust'); time.sleep(0.2)
# phase 2: open terminal + monitor, run commands
key(['f1']); time.sleep(1.5)
typ('services'); time.sleep(1.0)
typ('notify Kernel says hi over IPC'); time.sleep(0.5)
key(['f2']); time.sleep(3.0)
for i in range(3): shot('desk'); time.sleep(0.8)
typ('dust'); time.sleep(0.6)
for i in range(8): shot('dust2'); time.sleep(0.3)
time.sleep(1)
cmd('quit')
q.wait(timeout=10)
print('done', time.time()-t0)

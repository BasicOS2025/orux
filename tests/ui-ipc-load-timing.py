#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Real BasicOS input -> IPC -> renderer -> Wayland framebuffer fixture."""
import argparse,os,subprocess,pathlib,socket,select,time,json,threading,socketserver
from PIL import Image
a=argparse.ArgumentParser(description=__doc__)
a.add_argument('iso',type=pathlib.Path);a.add_argument('disk',type=pathlib.Path);a.add_argument('label')
a.add_argument('--output',type=pathlib.Path,default=pathlib.Path('.'))
a.add_argument('--qemu',default='qemu-system-x86_64')
a.add_argument('--bios-dir',type=pathlib.Path)
a.add_argument('--ram',default='2048');a.add_argument('--timeout',type=int,default=600)
args=a.parse_args()
assert args.label and pathlib.Path(args.label).name==args.label and args.label not in ('.','..')
out=args.output.resolve()/args.label;out.mkdir(parents=True,exist_ok=False)
env=os.environ.copy()
traffic_gate=threading.Event();stop_traffic=threading.Event();hostcounts=[];lock=threading.Lock()
class Handler(socketserver.BaseRequestHandler):
 def handle(self):
  self.request.settimeout(180);count=0
  try:
   traffic_gate.wait(180)
   while self.request.recv(1)==b'R':
    if stop_traffic.is_set():
     self.request.sendall(bytes([255])+bytes(4095));break
    self.request.sendall(bytes((i*17+9)&255 for i in range(4096)));count+=1
  except OSError as e: print('HOST_ERROR',type(e).__name__,flush=True)
  finally:
   with lock:hostcounts.append(count)
class Server(socketserver.ThreadingTCPServer):
 allow_reuse_address=True
 daemon_threads=True
server=Server(('127.0.0.1',38185),Handler);threading.Thread(target=server.serve_forever,daemon=True).start()
cmd=[args.qemu]+(['-L',str(args.bios_dir.resolve())] if args.bios_dir else [])+['-machine','q35','-accel','tcg,thread=multi','-m',args.ram,'-smp','2','-display','none','-serial','stdio','-qmp','tcp:127.0.0.1:38301,server=on,wait=off','-netdev','user,id=net0','-device','pcnet,netdev=net0,romfile=','-no-reboot','-snapshot','-boot','d','-cdrom',str(args.iso.resolve()),'-drive','if=none,id=sys,format=raw,file='+str(args.disk.resolve()),'-device','ide-hd,drive=sys,bus=ide.0','-device','piix3-usb-uhci','-device','usb-tablet','-device','virtio-rng-pci,disable-modern=on']
p=subprocess.Popen(cmd,env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
started=time.monotonic();print('QEMU_START',started,flush=True)
q=socket.socket(socket.AF_INET);q.settimeout(15)
for _ in range(120):
 try:q.connect(('127.0.0.1',38301));break
 except OSError:
  if p.poll() is not None:raise RuntimeError('QEMU failed')
  time.sleep(.1)
s=q.makefile('rwb')
def qmp(name,**kwargs):
 s.write(json.dumps(dict(execute=name,arguments=kwargs)).encode()+b'\r\n');s.flush()
 while True:
  raw=s.readline()
  if not raw:raise EOFError('QMP closed')
  x=json.loads(raw)
  if 'error' in x:raise RuntimeError(x)
  if 'return' in x:return x['return']
def shot(name):
 path=out/(name+'.ppm');qmp('screendump',filename=str(path));return Image.open(path).convert('RGB')
def pix(im,color):
 from PIL import ImageChops
 r,g,b=im.split(); masks=[band.point(lambda k:255 if k==target else 0) for band,target in zip((r,g,b),color)]
 mask=ImageChops.multiply(ImageChops.multiply(masks[0],masks[1]),masks[2]);return mask.histogram()[255],mask.getbbox()
def mouse(key,down):qmp('input-send-event',events=[{'type':'btn','data':{'button':key,'down':down}}])
def key(n):qmp('human-monitor-command',**{'command-line':'sendkey '+n})
sent=ready=clicked=green=finished=False;clicked_time=0;last_shot=0;last_data=0;logs=b'';net_active=0
try:
 if not s.readline():raise RuntimeError('QMP greeting')
 qmp('qmp_capabilities')
 with (out/'serial.log').open('wb') as log:
  while time.monotonic()-started<args.timeout and p.poll() is None:
   if select.select([p.stdout],[],[],.15)[0]:
    d=os.read(p.stdout.fileno(),65536)
    if not d:break
    log.write(d);log.flush();logs+=d
   if not sent and b'orxan$ ' in logs:
    p.stdin.write(b'run /apps/ui-ipc.elf\r');p.stdin.flush();sent=True
    print('SHELL_RUN',time.monotonic()-started,flush=True)
   if not ready and b'UI_IPC_READY' in logs:
    ready=True;print('READY',time.monotonic()-started,flush=True)
   if ready and not clicked:
    if not traffic_gate.is_set():
     im=shot('red');n,bbox=pix(im,(255,0,0))
     if n>10000 and bbox:
      traffic_gate.set();print('RED_PIXELS',n,bbox,flush=True)
    if traffic_gate.is_set() and logs.count(b'UI_IPC_NET_ACTIVE')==3:
     im=shot('before-key');n,bbox=pix(im,(255,0,0))
     if n>10000 and bbox:
      x=(bbox[0]+bbox[2])//2;y=(bbox[1]+bbox[3])//2
      qmp('input-send-event',events=[{'type':'abs','data':{'axis':'x','value':round(x*32767/(im.width-1))}},{'type':'abs','data':{'axis':'y','value':round(y*32767/(im.height-1))}}])
      mouse('left',True);time.sleep(.15);mouse('left',False)
      clicked_time=time.monotonic();key('a');clicked=True
      print('KEY',clicked_time-started,flush=True)
   if clicked and not green and time.monotonic()-last_shot>=.25:
    im=shot('last');last_shot=time.monotonic();n,_=pix(im,(0,255,0))
    if n>10000:
     green=True;stop_traffic.set();im.save(out/'green.png')
     print('GREEN_PIXELS',n,'key_to_green',time.monotonic()-clicked_time,flush=True)
   if b'UI_IPC_GREEN' in logs and not green:
    # Frame color is the success gate; keep server active until visible.
    pass
   if green and not finished and b'UI_IPC_FIXTURE_OK' in logs and b'orxan$ ' in logs.split(b'UI_IPC_FIXTURE_OK',1)[-1]:
    finished=True;p.stdin.write(b'ramzip test\r');p.stdin.flush()
   if finished and b'RAMZIP_OK' in logs:break
   if time.monotonic()-last_data>10:
    print('TICK',round(time.monotonic()-started,1),'sent',sent,'ready',ready,'net',logs.count(b'UI_IPC_NET_ACTIVE'),'clicked',clicked,'green',green,flush=True);last_data=time.monotonic()
finally:
 stop_traffic.set();traffic_gate.set()
 try:qmp('quit')
 except Exception:p.terminate()
 try:p.wait(timeout=5)
 except subprocess.TimeoutExpired:p.kill();p.wait()
 server.shutdown()
 result=bool(green and finished and b'RAMZIP_OK' in logs and b'Exit code: 0' in logs and len(hostcounts)==3 and all(hostcounts) and logs.count(b'UI_IPC_NET_DONE')==3)
 print('HOST_COUNTS',hostcounts,'QEMU_END',p.returncode,'RESULT',result,flush=True)
if not result:raise SystemExit(1)

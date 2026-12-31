#!/usr/bin/env python3
# Disposable emulated SVGA II test; no NIC or host GPU passthrough.
import argparse,json,os,pathlib,select,socket,subprocess,time,re
from PIL import Image,ImageChops
p=argparse.ArgumentParser();p.add_argument('iso');p.add_argument('--disk',required=True);p.add_argument('--qemu',default='qemu-system-x86_64');p.add_argument('--firmware-dir');p.add_argument('--output',required=True);p.add_argument('--mode',choices=('present','copy','absent','boot'),default='present');p.add_argument('--label',default='test');a=p.parse_args()
out=pathlib.Path(a.output).resolve()/a.label;out.mkdir(exist_ok=True,parents=True);listener=socket.socket();listener.bind(('127.0.0.1',0));port=listener.getsockname()[1];listener.close()
cmd=[a.qemu]+(['-L',a.firmware_dir] if a.firmware_dir else [])+['-machine','q35,accel=tcg','-m','1536','-smp','2','-vga','std' if a.mode=='absent' else 'vmware','-display','none','-serial','stdio','-monitor','none','-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off','-nic','none','-no-reboot','-snapshot','-boot','d','-cdrom',str(pathlib.Path(a.iso).resolve()),'-drive',f'if=none,id=sys,format=raw,file={pathlib.Path(a.disk).resolve()}','-device','ide-hd,drive=sys,bus=ide.0']
pr=subprocess.Popen(cmd,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,bufsize=0);buf=bytearray();start=time.monotonic();sock=None;next_id=0
with (out/'serial.log').open('wb') as log:
 def pump(seconds=.15):
  if select.select([pr.stdout],[],[],seconds)[0]:
   chunk=os.read(pr.stdout.fileno(),65536)
   if chunk:buf.extend(chunk);log.write(chunk);log.flush()
 def wait(marker,since=0,timeout=45):
  end=time.monotonic()+timeout
  while marker not in buf[since:] and time.monotonic()<end and pr.poll() is None:pump()
  if marker not in buf[since:]:raise RuntimeError(f'missing {marker!r}; serial tail {bytes(buf[-2000:])!r}')
 def wait_verify(since,timeout=45):
  end=time.monotonic()+timeout
  while time.monotonic()<end and pr.poll() is None:
   m=re.search(rb'SVGA2D_FRAME_VERIFY_(OK|NO_OFFLOAD) fill=(\d+) copy=(\d+) cpu=(\d+) pixels=(\d+)\r?\n',buf[since:])
   if m:return m
   pump(.1)
  raise RuntimeError(f'verification not completed: {bytes(buf[-2000:])!r}')
 def send(s,marker=None,timeout=45):
  n=len(buf);pr.stdin.write((s+'\r').encode());pr.stdin.flush()
  if marker:wait(marker,n,timeout)
  wait(b'orxan$ ',n,timeout);pump(.25);return n
 def qmp(command,arguments=None):
  global next_id
  next_id+=1; ident=next_id;q={'execute':command,'id':ident}
  if arguments:q['arguments']=arguments
  qfile.write(json.dumps(q).encode()+b'\n');qfile.flush()
  while True:
   obj=json.loads(qfile.readline())
   if obj.get('id')==ident:
    if 'error' in obj:raise RuntimeError(str(obj))
    return obj.get('return')
 def snap(name):
  time.sleep(.3);pump(.1);qmp('stop');path=out/(name+'.ppm');qmp('screendump',{'filename':str(path)});qmp('cont');return path
 def match(p,q):
  ia=Image.open(p).convert('RGB');ib=Image.open(q).convert('RGB');assert ia.size==ib.size==(1024,768),(ia.size,ib.size)
  diff=ImageChops.difference(ia,ib);assert diff.getbbox() is None,f'pixel mismatch {diff.getbbox()}'
 try:
  wait(b'orxan$ ',timeout=90)
  sock=socket.create_connection(('127.0.0.1',port),timeout=10);qfile=sock.makefile('rwb');json.loads(qfile.readline());qmp('qmp_capabilities');(out/'pci-before.txt').write_text(qmp('human-monitor-command',{'command-line':'info pci'}))
  if a.mode=='absent':
   send('drivers svga2d',b'SVGA2D_BACKEND_UNAVAILABLE');send('drivers gpu',b'GPU_ACTIVE_BACKEND Bochs/QEMU BGA');snap('fallback');print('SVGA2D_ABSENT_FALLBACK_OK',flush=True)
  elif a.mode=='boot':
   wait(b'SVGA2D_BOOT_ACTIVE');snap('boot-warmup');time.sleep(.6);send('web basicos:start');n=send('drivers svga2d-test',b'SVGA2D_VERIFY_ARMED');wait(b'SVGA2D_FRAME_VERIFY_OK',n);snap('boot-offload');print('SVGA2D_BOOT_OPT_IN_OK',flush=True)
  else:
   send('web basicos:start');before=snap('browser-before')
   send('drivers svga2d-copy' if a.mode=='copy' else 'drivers svga2d',b'SVGA2D_BACKEND_ACTIVE');time.sleep(.6);n=send('drivers svga2d-test',b'SVGA2D_VERIFY_ARMED');m=wait_verify(n);assert m.group(1)==b'OK';f,c,u,pix=map(int,m.groups()[1:]);assert f+c+u==192 and pix==786432 and c>0,(f,c,u,pix)
   if a.mode=='copy':assert f==0
   else:assert f>0
   after=snap('browser-offload');match(before,after);print('SVGA2D_ACTUAL_OFFLOAD_SCREEN_PIXELS_EXACT',f,c,u,flush=True)
   send('desktop');n=send('drivers svga2d-test',b'SVGA2D_VERIFY_ARMED');wait_verify(n);snap('desktop-offload')
   send('web basicos:start');send('drivers svga2d-off',b'SVGA2D_BACKEND_STOPPED');after_stop=snap('browser-fallback');match(before,after_stop)
   send('drivers gpu',b'GPU_ACTIVE_BACKEND GRUB framebuffer');(out/'pci-after.txt').write_text(qmp('human-monitor-command',{'command-line':'info pci'}));print('SVGA2D_STOP_FALLBACK_SCREEN_PIXELS_EXACT',flush=True)
  print('SUCCESS',a.mode,round(time.monotonic()-start,3),flush=True)
 finally:
  if sock:sock.close()
  if pr.poll() is None:pr.terminate()
  try:pr.wait(timeout=5)
  except subprocess.TimeoutExpired:pr.kill();pr.wait()

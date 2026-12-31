#!/usr/bin/env python3
# Disposable emulated SVGA II test; no NIC or host GPU passthrough.
import argparse,json,os,pathlib,select,socket,subprocess,time,re
from PIL import Image,ImageChops,ImageDraw
p=argparse.ArgumentParser();p.add_argument('iso');p.add_argument('--disk',required=True);p.add_argument('--qemu',default='qemu-system-x86_64');p.add_argument('--firmware-dir');p.add_argument('--output',required=True);p.add_argument('--mode',choices=('present','copy','absent','boot','damage','damage-fallback'),default='present');p.add_argument('--label',default='test');a=p.parse_args()
out=pathlib.Path(a.output).resolve()/a.label;out.mkdir(exist_ok=True,parents=True);listener=socket.socket();listener.bind(('127.0.0.1',0));port=listener.getsockname()[1];listener.close()
cmd=[a.qemu]+(['-L',a.firmware_dir] if a.firmware_dir else [])+['-machine','q35,accel=tcg','-m','1536','-smp','2','-vga','std' if a.mode in ('absent','damage-fallback') else 'vmware','-display','none','-serial','stdio','-monitor','none','-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off','-nic','none','-no-reboot','-snapshot','-boot','d','-cdrom',str(pathlib.Path(a.iso).resolve()),'-drive',f'if=none,id=sys,format=raw,file={pathlib.Path(a.disk).resolve()}','-device','ide-hd,drive=sys,bus=ide.0']
if a.mode.startswith('damage'):cmd+=['-device','piix3-usb-uhci','-device','usb-tablet']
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
  elif a.mode.startswith('damage'):
   if a.mode=='damage':wait(b'SVGA2D_BOOT_ACTIVE')
   else:wait(b'SVGA2D_BOOT_FALLBACK')
   snap('damage-warmup');time.sleep(.6);send('web basicos:start')
   def stats():
    n=send('drivers ui-damage',b'UI_DAMAGE')
    m=re.search(rb'UI_DAMAGE full_compositions=(\d+) pointer_frames=(\d+) last_pointer_bytes=(\d+) last_pointer_ms=(\d+) last_full_ms=(\d+)',buf[n:])
    assert m,bytes(buf[n:])
    return tuple(map(int,m.groups()))
   def move(x,y):
    qmp('input-send-event',{'events':[{'type':'abs','data':{'axis':'x','value':round(x*32767/1023)}},{'type':'abs','data':{'axis':'y','value':round(y*32767/767)}}]})
    time.sleep(.2);pump(.1)
   def outside_cursor_equal(before,after,old,new):
    ia=Image.open(before).convert('RGB');ib=Image.open(after).convert('RGB')
    d=ImageChops.difference(ia,ib);assert d.getbbox() is not None
    mask=Image.new('L',ia.size,255);draw=ImageDraw.Draw(mask)
    for point in (old,new):
     if point is not None:
      x,y=point;draw.rectangle((x,y,min(x+9,1023),min(y+16,767)),fill=0)
    assert ImageChops.multiply(d,Image.merge('RGB',(mask,mask,mask))).getbbox() is None
   old=(680,480);move(*old);previous=stats();before=snap('damage-initial')
   for i,new in enumerate(((700,500),(710,506),(716,512),(1018,765),(995,740))):
    move(*new);after=snap(f'damage-{i}-partial');current=stats();reference=snap(f'damage-{i}-full')
    assert current[1]>previous[1] and 0<current[2]<=1360,(i,previous,current)
    outside_cursor_equal(before,after,old,new);match(after,reference)
    print('UI_POINTER_DAMAGE_EXACT',i,current,flush=True)
    previous=current;before=reference;old=new
   move(25,12);after=snap('damage-hover');current=stats();reference=snap('damage-hover-full')
   assert current[1]==previous[1],(previous,current)
   match(after,reference);print('UI_POINTER_HOVER_FULL_FALLBACK_OK',current,flush=True)
   send('desktop');desktop=snap('damage-desktop');stats();match(desktop,snap('damage-desktop-full'))
   send('web basicos:start');window=snap('damage-reopened');stats();match(window,snap('damage-reopened-full'))
   print('UI_WINDOW_CHANGES_FULL_FALLBACK_OK',flush=True)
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

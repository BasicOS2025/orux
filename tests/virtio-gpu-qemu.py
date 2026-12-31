#!/usr/bin/env python3
# Real emulated display test. No passthrough, no network, disposable disk snapshot.
import argparse, json, os, pathlib, select, socket, subprocess, time
from PIL import Image,ImageChops
p=argparse.ArgumentParser();p.add_argument('iso');p.add_argument('--mode',choices=('present','absent','duplicate'),default='present');p.add_argument('--label',default='test');p.add_argument('--disk',required=True);p.add_argument('--qemu',default='qemu-system-x86_64');p.add_argument('--firmware-dir');p.add_argument('--output',required=True);args=p.parse_args();
env=os.environ.copy();out=pathlib.Path(args.output).resolve()/args.label;out.mkdir(exist_ok=True,parents=True);listener=socket.socket();listener.bind(('127.0.0.1',0));port=listener.getsockname()[1];listener.close()
cmd=[args.qemu]+(['-L',args.firmware_dir] if args.firmware_dir else [])+['-machine','q35,accel=tcg','-m','1536','-smp','2','-vga','std','-display','none','-serial','stdio','-monitor','none','-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off','-nic','none','-no-reboot','-snapshot','-boot','d','-cdrom',str(pathlib.Path(args.iso).resolve()),'-drive',f'if=none,id=sys,format=raw,file={pathlib.Path(args.disk).resolve()}','-device','ide-hd,drive=sys,bus=ide.0']
if args.mode in ('present','duplicate'):cmd += ['-device','virtio-gpu-pci,id=vgpu']
if args.mode=='duplicate':cmd += ['-device','virtio-gpu-pci,id=vgpu2']
pr=subprocess.Popen(cmd,env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,bufsize=0)
buf=bytearray();start=time.monotonic();sock=None
with (out/'serial.log').open('wb') as log:
 def pump(seconds=.15):
  if select.select([pr.stdout],[],[],seconds)[0]:
   chunk=os.read(pr.stdout.fileno(),65536)
   if chunk:buf.extend(chunk);log.write(chunk);log.flush()
 def wait(marker,since=0,timeout=60):
  end=time.monotonic()+timeout
  while marker not in buf[since:] and time.monotonic()<end and pr.poll() is None:pump()
  if marker not in buf[since:]:raise RuntimeError(f'missing {marker!r}; serial tail {bytes(buf[-2000:])!r}')
 def send(s,marker=None,timeout=60):
  n=len(buf);pr.stdin.write((s+'\r').encode());pr.stdin.flush()
  if marker:wait(marker,n,timeout)
  wait(b'orxan$ ',n,timeout);pump(.2)
 def qmp_call(command,arguments=None):
  global next_id
  next_id+=1; ident=next_id
  q={'execute':command,'id':ident}
  if arguments:q['arguments']=arguments
  qfile.write(json.dumps(q).encode()+b'\n');qfile.flush()
  while True:
   obj=json.loads(qfile.readline())
   if obj.get('id')==ident:
    if 'error' in obj:raise RuntimeError(str(obj))
    return obj.get('return')
 def snap(name,dev=None):
  path=out/(name+'.ppm');k={'filename':str(path)}
  if dev:k.update(device=dev,head=0)
  qmp_call('screendump',k);return path
 def equal(a,b):
  ia=Image.open(a).convert('RGB');ib=Image.open(b).convert('RGB');assert ia.size==ib.size==(1024,768),(ia.size,ib.size)
  assert ImageChops.difference(ia,ib).getbbox() is None,'pixel mismatch';return ia
 try:
  wait(b'orxan$ ',timeout=90)
  sock=socket.create_connection(('127.0.0.1',port),timeout=10);qfile=sock.makefile('rwb');hello=json.loads(qfile.readline());next_id=0;qmp_call('qmp_capabilities');(out/'pci.txt').write_text(qmp_call('human-monitor-command',{'command-line':'info pci'}))
  if args.mode=='present':
   send('drivers virtio2d',b'VIRTIO_GPU_MIRROR_ACTIVE',timeout=90)
   send('desktop');time.sleep(.5);pump();qmp_call('stop');a=snap('desktop-primary');b=snap('desktop-virtio','vgpu');qmp_call('cont');im1=equal(a,b)
   print('VIRTIO_GPU_DESKTOP_PIXELS_EXACT',im1.size,flush=True)
   send('web basicos:start');time.sleep(.5);pump();qmp_call('stop');a=snap('browser-primary');b=snap('browser-virtio','vgpu');qmp_call('cont');im2=equal(a,b)
   assert ImageChops.difference(im1,im2).getbbox() is not None,'visual frame did not change';print('VIRTIO_GPU_BROWSER_PIXELS_EXACT_CHANGED',im2.size,flush=True)
   send('drivers gpu',b'GPU_SECONDARY_BACKEND VirtIO-GPU 2D CPU canvas mirror')
   send('drivers virtio2d-off',b'VIRTIO_GPU_MIRROR_STOPPED');send('drivers gpu',b'GPU_INVENTORY_COUNT');(out/'pci-after-stop.txt').write_text(qmp_call('human-monitor-command',{'command-line':'info pci'}))
   send('drivers virtio2d',b'VIRTIO_GPU_MIRROR_ACTIVE',timeout=90)
   send('desktop');time.sleep(.5);pump();qmp_call('stop');a=snap('restart-primary');b=snap('restart-virtio','vgpu');qmp_call('cont');equal(a,b);print('VIRTIO_GPU_RESET_RESTART_PIXELS_EXACT',flush=True)
  else:
   send('drivers virtio2d',b'VIRTIO_GPU_MIRROR_UNAVAILABLE');send('drivers gpu',b'GPU_ACTIVE_BACKEND Bochs/QEMU BGA');snap('fallback-primary');print('VIRTIO_GPU_'+args.mode.upper()+'_FALLBACK_OK',flush=True)
  print('SUCCESS',args.mode,round(time.monotonic()-start,3),flush=True)
 finally:
  if sock:sock.close()
  if pr.poll() is None:pr.terminate()
  try:pr.wait(timeout=5)
  except subprocess.TimeoutExpired:pr.kill();pr.wait()

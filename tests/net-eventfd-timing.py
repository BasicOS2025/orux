"""Real BasicOS guest TCP eventfd fixture; timing + deterministic checksum only."""
import argparse,os,pathlib,select,subprocess,time,re,socket,threading,json
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('iso',type=pathlib.Path);parser.add_argument('system_image',type=pathlib.Path)
parser.add_argument('name');parser.add_argument('--app',default='/apps/net-eventfd.elf')
parser.add_argument('--output',type=pathlib.Path,default=pathlib.Path('.'))
parser.add_argument('--qemu',default='qemu-system-x86_64');parser.add_argument('--bios-dir',type=pathlib.Path)
a=parser.parse_args();base=a.output.resolve();base.mkdir(parents=True,exist_ok=True)
iso=a.iso.resolve();name=a.name;app=a.app;env=os.environ.copy();events={}
assert pathlib.Path(name).name==name and re.fullmatch(r'[a-zA-Z0-9_-]+',name)
assert re.fullmatch(r'/apps/[a-zA-Z0-9_-]+\.elf',app)
def server():
 with socket.socket() as s:
  s.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1);s.bind(('127.0.0.1',38183));s.listen(1);s.settimeout(90)
  c,_=s.accept()
  with c:
   c.settimeout(120)
   if c.recv(1)!=b'X':return
   began=time.monotonic();c.sendall(bytes((i*17+9)&255 for i in range(4096)))
   actual=b''
   while len(actual)<8:
    chunk=c.recv(8-len(actual))
    if not chunk:return
    actual+=chunk
   events['reply_delay']=time.monotonic()-began
   want=0x123456789abcdef0
   for _ in range(500000):want=(want*6364136223846793005+1)&0xffffffffffffffff
   events['hash_ok']=int.from_bytes(actual,'little')==want
threading.Thread(target=server,daemon=True).start()
cmd=[a.qemu]+(['-L',str(a.bios_dir)] if a.bios_dir else [])+['-machine','q35','-accel','tcg','-m','2048','-smp','2','-display','none','-serial','stdio','-monitor','none','-netdev','user,id=net0','-device','pcnet,netdev=net0,romfile=','-no-reboot','-snapshot','-boot','d','-cdrom',str(iso),'-drive','if=none,id=sys,format=raw,file='+str(a.system_image.resolve()),'-device','ide-hd,drive=sys,bus=ide.0','-device','virtio-rng-pci,disable-modern=on']
p=subprocess.Popen(cmd,env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT);seen=b'';sent=False;deadline=time.monotonic()+180
try:
 with open(base/(name+'.log'),'wb') as log:
  while time.monotonic()<deadline:
   if not select.select([p.stdout],[],[],1)[0]:continue
   d=os.read(p.stdout.fileno(),65536)
   if not d:break
   log.write(d);log.flush();seen+=d
   if not sent and b'orxan$ ' in seen:
    p.stdin.write(('run '+app+'\n').encode());p.stdin.flush();sent=True
   if sent and re.search(rb'Exit code: [0-9]+\r?\n',seen):break
finally:
 p.terminate()
 try:p.wait(timeout=5)
 except subprocess.TimeoutExpired:p.kill();p.wait()
match=re.search(rb'EVENTFD_HANDOFF_OK gap_ms=(\d+)',seen)
if match:events['guest_gap_ms']=int(match[1])
match=re.search(rb'EVENTFD_WORKER_HASH ms=(\d+) hash=([0-9a-f]+)',seen)
if match:events['worker_ms']=int(match[1]);events['hash']=match[2].decode()
events['exit_ok']=b'NET_EVENTFD_FIXTURE_OK' in seen and b'Exit code: 0' in seen
(base/(name+'.json')).write_text(json.dumps(events,indent=2));print(events);assert events.get('hash_ok') and events['exit_ok']

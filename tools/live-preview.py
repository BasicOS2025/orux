#!/usr/bin/env python3
"""Interactive browser view of the BasicOS QEMU display."""
import json, os, queue, signal, socket, struct, subprocess, threading, time, zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
QMP = Path(os.environ.get('BASICOS_QMP', str(ROOT / 'build/basic-live.sock')))
PPM = ROOT / 'build/chrome-file-test/live.ppm'
_DEFAULT_IMAGE = ROOT / 'build/chrome-file-test/system.img'
_FALLBACK_IMAGE = ROOT / 'build/chrome-schema-test/system.img'
if not _DEFAULT_IMAGE.is_file() and _FALLBACK_IMAGE.is_file():
    _DEFAULT_IMAGE = _FALLBACK_IMAGE
IMAGE = Path(os.environ.get('BASICOS_IMAGE', _DEFAULT_IMAGE)).resolve()
QEMU_ROOT = ROOT / 'build/qemu-root'
FRAME = b''
VIEWER_STATUS = 'QEMU başlatılıyor'
VIEWER_ERROR = ''
LOCK = threading.Lock()
QMP_LOCK = threading.Lock()
INPUT_QUEUE = queue.Queue()
MOUSE_LOCK = threading.Lock()
MOUSE_POS = [732, 499]

def png_from_ppm(data):
    i = 0
    fields = []
    while len(fields) < 4:
        while i < len(data) and data[i] in b' \t\r\n': i += 1
        if data[i:i+1] == b'#':
            while i < len(data) and data[i] not in b'\r\n': i += 1
            continue
        j = i
        while i < len(data) and data[i] not in b' \t\r\n': i += 1
        fields.append(data[j:i])
    if fields[0] != b'P6' or fields[3] != b'255': raise ValueError('unexpected screendump')
    width, height = int(fields[1]), int(fields[2])
    if data[i:i+2] == b'\r\n': i += 2
    elif i < len(data): i += 1
    rgb = data[i:i + width * height * 3]
    if len(rgb) != width * height * 3: raise ValueError('incomplete frame')
    def chunk(tag, raw):
        return struct.pack('>I', len(raw)) + tag + raw + struct.pack('>I', zlib.crc32(tag + raw) & 0xffffffff)
    rows = b''.join(b'\0' + rgb[y*width*3:(y+1)*width*3] for y in range(height))
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>2I5B', width, height, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(rows, 1)) + chunk(b'IEND', b'')

if PPM.exists():
    try: FRAME = png_from_ppm(PPM.read_bytes())
    except (ValueError, IndexError): pass

def qmp_over(stream,command,args=None):
    request={'execute':command}
    if args: request['arguments']=args
    stream.write(json.dumps(request).encode()+b'\r\n')
    while True:
        msg=json.loads(stream.readline())
        if 'return' in msg: return msg['return']
        if 'error' in msg: raise RuntimeError(msg['error'])

def queued_qmp(command,args=None):
    ready=threading.Event(); result=[]
    INPUT_QUEUE.put((command,args,ready,result))
    if not ready.wait(5): raise TimeoutError('QEMU input timed out')
    if isinstance(result[0],Exception): raise result[0]
    return result[0]

def viewer():
    global FRAME, VIEWER_STATUS, VIEWER_ERROR
    while True:
        try:
            with socket.socket(socket.AF_UNIX) as s:
                s.settimeout(3)
                s.connect(str(QMP)); f=s.makefile('rwb', buffering=0)
                f.readline()
                f.write(b'{"execute":"qmp_capabilities"}\r\n')
                while True:
                    msg=json.loads(f.readline())
                    if 'return' in msg: break
                VIEWER_STATUS='QEMU bağlandı; görüntü bekleniyor'
                VIEWER_ERROR=''
                while True:
                    did_input=False
                    try:
                        command,args,ready,result=INPUT_QUEUE.get_nowait()
                        try: result.append(qmp_over(f,command,args))
                        except Exception as error: result.append(error)
                        finally:
                            ready.set()
                            did_input=True
                    except queue.Empty:
                        qmp_over(f,'screendump',{'filename':str(PPM)})
                    if not did_input:
                        try:
                            image=png_from_ppm(PPM.read_bytes())
                            with LOCK: FRAME=image
                            VIEWER_STATUS='Canlı görüntü alınıyor'
                        except (ValueError, IndexError): pass
                        time.sleep(.35)
        except Exception as e:
            error=f'{type(e).__name__}: {e}'
            VIEWER_ERROR=error
            if proc and proc.poll() is not None:
                VIEWER_STATUS=f'QEMU kapandı (kod {proc.returncode})'
            else:
                VIEWER_STATUS='QEMU ekranına bağlanıyor'
            print('QMP viewer:',error,flush=True); time.sleep(1)

PAGE='''<!doctype html><meta name="viewport" content="width=device-width,initial-scale=1"><title>BasicOS live</title><style>body{margin:0;background:#101319;color:#e8edf5;font:14px system-ui}header{padding:12px 18px;background:#202733;position:sticky;top:0}small{color:#b8c3d4}#screen{display:block;position:relative;width:min(100%,1280px);margin:14px auto;outline:0;touch-action:none;background:#08090b;min-height:45vh}img{display:block;width:100%;height:auto;background:#08090b}#help{padding:0 18px 12px;color:#b8c3d4}#error{padding:20px;margin:16px auto;width:min(90%,800px);background:#242c38;border-radius:12px;color:#e8edf5}</style><header>BasicOS • canlı ekran <small id="s">QEMU başlatılıyor</small></header><div id="error">QEMU ekranına bağlanılıyor…</div><div id="screen" tabindex="0" title="Tıkla, sonra klavye/fare kullan"><img id="f" hidden></div><div id="help">Ekrana tıkla; klavye ve fare olayları QEMU’ya gönderilir. Esc tuşu bu sekmede kalır.</div><script>let i=document.querySelector('#f'),v=document.querySelector('#screen'),s=document.querySelector('#s'),err=document.querySelector('#error'),last=0,pt=[0,0],old='';async function send(data){try{let r=await fetch('/input',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(data)});if(!r.ok)s.textContent='girdi gönderilemedi ('+r.status+')'}catch(e){s.textContent='bağlantı bekleniyor'}}async function tick(){try{let q=await fetch('/status?'+Date.now()),st=await q.json();s.textContent=st.status;if(st.error&&st.error!==old){err.hidden=false;err.textContent='Canlı görüntü henüz hazır değil: '+st.error;old=st.error}else if(st.frame){err.hidden=true}let r=await fetch('/frame?'+Date.now());if(r.ok){let u=URL.createObjectURL(await r.blob()),prev=i.src;i.hidden=false;i.src=u;if(prev.startsWith('blob:'))URL.revokeObjectURL(prev)}}catch(e){s.textContent='sunucuya bağlanılıyor'}setTimeout(tick,500)}function qkey(e){let map={' ':'spc','Enter':'ret','Escape':'esc','Backspace':'backspace','Tab':'tab','ArrowUp':'up','ArrowDown':'down','ArrowLeft':'left','ArrowRight':'right','Delete':'delete','Home':'home','End':'end','PageUp':'pgup','PageDown':'pgdn'};if(map[e.key])return map[e.key];if(e.key.length===1){let c=e.key.toLowerCase();if(/[a-z0-9]/.test(c))return c;let sym={'-':'minus','=':'equal','[':'bracket_left',']':'bracket_right','\\\\':'backslash',';':'semicolon',"'":'apostrophe',',':'comma','.':'dot','/':'slash','`':'grave'};return sym[c]||c}return null}v.addEventListener('keydown',e=>{if(e.key==='Escape'){e.preventDefault();return}let k=qkey(e);if(!k)return;e.preventDefault();let keys=[];if(e.ctrlKey)keys.push('ctrl');if(e.altKey)keys.push('alt');if(e.shiftKey)keys.push('shift');keys.push(k);send({type:'key',keys})});v.addEventListener('mousemove',e=>{let t=performance.now();if(t-last<60)return;last=t;let r=v.getBoundingClientRect();pt=[Math.round((e.clientX-r.left)/r.width*1023),Math.round((e.clientY-r.top)/r.height*767)];send({type:'move',x:pt[0],y:pt[1]})});v.addEventListener('pointerdown',e=>{v.focus();e.preventDefault();let r=v.getBoundingClientRect();pt=[Math.round((e.clientX-r.left)/r.width*1023),Math.round((e.clientY-r.top)/r.height*767)];send({type:'click',x:pt[0],y:pt[1],button:e.button===2?'right':'left',down:true})});v.addEventListener('pointerup',e=>send({type:'button',button:e.button===2?'right':'left',down:false}));v.addEventListener('contextmenu',e=>e.preventDefault());tick()</script>'''.encode()

QKEYS={' ':'spc','Enter':'ret','Escape':'esc','Backspace':'backspace','Tab':'tab','ArrowUp':'up','ArrowDown':'down','ArrowLeft':'left','ArrowRight':'right','Delete':'delete','Home':'home','End':'end','PageUp':'pgup','PageDown':'pgdn','-':'minus','=':'equal','[':'bracket_left',']':'bracket_right','\\':'backslash',';':'semicolon',"'":'apostrophe',',':'comma','.':'dot','/':'slash','`':'grave'}

def send_input(data):
    kind=data.get('type')
    if kind=='key':
        values=data.get('keys')
        if not isinstance(values,list) or not 1<=len(values)<=4: raise ValueError('key')
        keys=[]
        for key in values:
            if not isinstance(key,str): raise ValueError('key')
            if len(key)==1 and key.isalpha(): key=key.lower()
            elif len(key)==1 and key.isdigit(): pass
            elif key not in ('ctrl','alt','shift','esc','ret','spc','backspace','tab','up','down','left','right','delete','home','end','pgup','pgdn','minus','equal','bracket_left','bracket_right','backslash','semicolon','apostrophe','comma','dot','slash','grave'): raise ValueError('key')
            keys.append({'type':'qcode','data':key})
        queued_qmp('send-key',{'keys':keys,'hold-time':80})
    elif kind in ('move','click'):
        x=max(0,min(1023,int(data.get('x',0)))); y=max(0,min(767,int(data.get('y',0))))
        with MOUSE_LOCK:
            dx=x-MOUSE_POS[0]; dy=y-MOUSE_POS[1]; MOUSE_POS[:]=[x,y]
        while dx or dy:
            stepx=max(-100,min(100,dx)); stepy=max(-100,min(100,dy))
            events=[]
            if stepx: events.append({'type':'rel','data':{'axis':'x','value':stepx}})
            if stepy: events.append({'type':'rel','data':{'axis':'y','value':stepy}})
            queued_qmp('input-send-event',{'events':events})
            dx-=stepx; dy-=stepy
            if dx or dy: time.sleep(.01)  # Let the guest read each PS/2 mouse packet.
        if kind=='click':
            queued_qmp('input-send-event',{'events':[{'type':'btn','data':{'button':data.get('button','left'),'down':bool(data.get('down'))}}]})
    elif kind=='button':
        button=data.get('button','left')
        if button not in ('left','right','middle'): raise ValueError('button')
        queued_qmp('input-send-event',{'events':[{'type':'btn','data':{'button':button,'down':bool(data.get('down'))}}]})
    else: raise ValueError('type')

def stop_server(_signum,_frame):
    raise KeyboardInterrupt

class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path.startswith('/frame'):
            with LOCK: data=FRAME
            if not data: self.send_error(503,'QEMU frame not ready'); return
            self.send_response(200); self.send_header('Content-Type','image/png'); self.send_header('Cache-Control','no-store'); self.send_header('Content-Length',str(len(data))); self.end_headers(); self.wfile.write(data); return
        if self.path.startswith('/status'):
            with LOCK: has_frame=bool(FRAME)
            data=json.dumps({'status':VIEWER_STATUS,'error':VIEWER_ERROR,'frame':has_frame,'qemu_running':bool(proc and proc.poll() is None)}).encode()
            self.send_response(200); self.send_header('Content-Type','application/json'); self.send_header('Cache-Control','no-store'); self.send_header('Content-Length',str(len(data))); self.end_headers(); self.wfile.write(data); return
        self.send_response(200); self.send_header('Content-Type','text/html; charset=utf-8'); self.send_header('Cache-Control','no-store'); self.send_header('Content-Length',str(len(PAGE))); self.end_headers(); self.wfile.write(PAGE)
    def do_POST(self):
        if self.path!='/input': self.send_error(404); return
        try:
            n=int(self.headers.get('Content-Length','0'))
            if n<1 or n>2048: raise ValueError('length')
            send_input(json.loads(self.rfile.read(n)))
            self.send_response(204); self.end_headers()
        except (ValueError,KeyError,TypeError,json.JSONDecodeError) as e:
            self.send_error(400,str(e))
        except (OSError,TimeoutError,RuntimeError) as e:
            self.send_error(503,str(e))
    def log_message(self,*a): pass

proc=None
if os.environ.get('BASICOS_LAUNCH_QEMU','1')!='0':
    if QMP.exists(): QMP.unlink()
    serial_path=ROOT/'build/chrome-file-test/live-serial.log'
    initial_command=os.environ.get('BASICOS_GUEST_COMMAND')
    serial_path.write_bytes(b'')
    qemu_log=(ROOT/'build/chrome-file-test/live-qemu.log').open('wb')
    bundled=QEMU_ROOT/'usr/bin/qemu-system-x86_64'
    qemu=os.environ.get('BASICOS_QEMU',str(bundled if bundled.exists() else 'qemu-system-x86_64'))
    # Keep RAM below q35's PCI hole so the 32-bit guest address arena stays contiguous.
    from guest_proxy import start_gateway
    gateway = start_gateway()
    nic = 'user,model=rtl8139'
    if gateway:
        # The proxy binds to host loopback. QEMU guestfwd exposes it inside
        # the guest; the QEMU host alias itself cannot reach 127.0.0.1.
        nic += f',guestfwd=tcp:10.0.2.100:8080-tcp:127.0.0.1:{gateway.server_port}'
    serial_args=['-serial',f'file:{serial_path}']
    if initial_command:
        serial_args=['-chardev',f'stdio,id=guestserial,signal=off,logfile={serial_path}',
                     '-serial','chardev:guestserial']
    cmd=[qemu,'-L',str(QEMU_ROOT/'usr/share/qemu'),'-m','2752','-accel','tcg,thread=multi',
         *serial_args,'-display','none',
         '-qmp',f'unix:{QMP},server=on,wait=off','-nic',nic,
         '-device','virtio-rng-pci,disable-modern=on','-no-reboot','-snapshot','-machine','q35',
         '-drive',f'file={IMAGE},format=raw,if=ide']
    if gateway:
        cmd.extend(["-fw_cfg", "name=opt/basicos/gateway,string=http://10.0.2.100:8080"])
    qemu_env=os.environ.copy()
    qemu_lib=QEMU_ROOT/'usr/lib/x86_64-linux-gnu'
    qemu_tmp=ROOT/'build/chrome-file-test/tmp'
    qemu_tmp.mkdir(parents=True,exist_ok=True)
    qemu_env['LD_LIBRARY_PATH']=str(qemu_lib)+(':'+qemu_env['LD_LIBRARY_PATH'] if qemu_env.get('LD_LIBRARY_PATH') else '')
    qemu_env['QEMU_MODULE_DIR']=str(qemu_lib/'qemu')
    qemu_env['TMPDIR']=str(qemu_tmp)
    try:
        proc=subprocess.Popen(cmd,cwd=ROOT,stdin=subprocess.PIPE if initial_command else subprocess.DEVNULL,
                              stdout=qemu_log,stderr=subprocess.STDOUT,env=qemu_env)
        if initial_command:
            def send_initial_command():
                deadline=time.monotonic()+90
                while proc.poll() is None and time.monotonic()<deadline:
                    if b'orxan$ ' in serial_path.read_bytes():
                        try:
                            proc.stdin.write((initial_command+'\n').encode())
                            proc.stdin.flush()
                        except BrokenPipeError:
                            pass
                        return
                    time.sleep(.25)
            threading.Thread(target=send_initial_command,daemon=True).start()
    except OSError as error:
        VIEWER_STATUS='QEMU başlatılamadı'
        VIEWER_ERROR=f'{type(error).__name__}: {error}'
        qemu_log.close()
threading.Thread(target=viewer,daemon=True).start()
print('Serving port 3000; QMP:',QMP,flush=True)
signal.signal(signal.SIGTERM,stop_server)
try: ThreadingHTTPServer(('0.0.0.0',3000),Handler).serve_forever()
finally:
    if proc and proc.poll() is None:
        proc.terminate()
        try: proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill(); proc.wait()

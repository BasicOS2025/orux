/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "ramzip.h"
#include "guest_disk.h"
#include "native_bytes.h"
#include "input-poll-gate.h"
#ifdef __x86_64__
#include <cpuid.h>
#endif

#define COM1 0x3f8
static struct file boot_files[40];
static size_t boot_count;
static uint32_t ram_mib, ram_kib;
static char line[1024];
static unsigned line_len;
extern char kernel_start[], kernel_end[];

#ifdef __x86_64__
static bool copy_wide,fill_wide;
/* Keep the existing byte path on CPUs where it wins (including ERMS).
 * Calibrate at boot using bounded, pre-touched private kernel RAM.
 * A different hypervisor may implement REP differently. */
static uint8_t byte_probe_src[256*1024+64] __attribute__((aligned(64)));
static uint8_t byte_probe_dst[256*1024+64] __attribute__((aligned(64)));
static uint64_t byte_probe_ticks(void){
    uint32_t hi,lo;
    __asm__ volatile("lfence; rdtsc":"=a"(lo),"=d"(hi)::"memory");
    return ((uint64_t)hi<<32)|lo;
}
static uint64_t byte_probe_trial(bool fill,bool wide){
    uint64_t start=byte_probe_ticks();
    const size_t n=sizeof(byte_probe_src)-64;
    for(unsigned i=0;i<4;i++){
        if(fill){
            if(wide)native_fill_wide(byte_probe_dst+5,(int)i,n-3);
            else native_fill_bytes(byte_probe_dst+5,(int)i,n-3);
        }else{
            if(wide)native_copy_wide(byte_probe_dst+5,byte_probe_src+3,n-3);
            else native_copy_bytes(byte_probe_dst+5,byte_probe_src+3,n-3);
        }
    }
    uint64_t end=byte_probe_ticks();
    return end>start?end-start:0;
}
static void native_byte_calibrate(void){
    unsigned a,b,c,d;
    if(!__get_cpuid(1,&a,&b,&c,&d)||!(d&(1u<<4)))return;
    native_fill_bytes(byte_probe_src,0xa5,sizeof(byte_probe_src));
    native_fill_bytes(byte_probe_dst,0x5a,sizeof(byte_probe_dst));
    for(unsigned mode=0;mode<2;mode++){
        uint64_t byte_best=UINT64_MAX,wide_best=UINT64_MAX;
        for(unsigned r=0;r<4;r++){
            uint64_t x,y;
            if(r&1){y=byte_probe_trial(mode,true);x=byte_probe_trial(mode,false);}
            else{x=byte_probe_trial(mode,false);y=byte_probe_trial(mode,true);}
            if(!x||!y)return;
            if(x<byte_best)byte_best=x;
            if(y<wide_best)wide_best=y;
        }
        if(mode)fill_wide=native_wide_faster(byte_best,wide_best);
        else copy_wide=native_wide_faster(byte_best,wide_best);
    }
}
#endif
void *memcpy(void *dst, const void *src, size_t n) {
#ifdef __x86_64__
    if(copy_wide&&n>=256)return native_copy_wide(dst,src,n);
#endif
    return native_copy_bytes(dst,src,n);
}
void *memmove(void *dst, const void *src, size_t n) {
    uint8_t *out=dst;
    const uint8_t *in=src;
    if ((uintptr_t)out<=(uintptr_t)in) return memcpy(dst,src,n);
    while (n) { --n; out[n]=in[n]; }
    return dst;
}
void *memset(void *dst, int c, size_t n) {
#ifdef __x86_64__
    if(fill_wide&&n>=256)return native_fill_wide(dst,c,n);
#endif
    return native_fill_bytes(dst,c,n);
}
int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *x=a, *y=b;
    for (size_t i=0; i<n; ++i) if (x[i]!=y[i]) return x[i]-y[i];
    return 0;
}
size_t strlen(const char *s) { size_t n=0; while (s[n]) ++n; return n; }
bool eq(const char *a, const char *b) {
    while (*a && *a==*b) ++a, ++b;
    return *a==*b;
}
bool starts(const char *s, const char *prefix) {
    while (*prefix) if (*s++ != *prefix++) return false;
    return true;
}
void strcopy(char *dst, const char *src, size_t cap) {
    if (!cap) return;
    size_t n=0;
    while (n+1<cap && src[n]) { dst[n]=src[n]; ++n; }
    dst[n]=0;
}
static void serial_init(void) {
    outb(COM1+1,0); outb(COM1+3,0x80); outb(COM1,1); outb(COM1+1,0);
    outb(COM1+3,3); outb(COM1+2,0xc7); outb(COM1+4,0x0b);
}
void printn(const void *s, size_t len) {
    const char *p=s;
    for (size_t i=0; i<len; ++i) {
        char c=p[i];
        if (c=='\n') {
            while (!(inb(COM1+5)&0x20)) relax();
            outb(COM1,'\r');
        }
        while (!(inb(COM1+5)&0x20)) relax();
        outb(COM1,c);
        ui_add(c);
    }
}
void print(const char *s) { printn(s,strlen(s)); }
void number(uint32_t n) {
    char digits[10]; unsigned len=0;
    do { digits[len++]=(char)('0'+n%10); n/=10; } while(n);
    while(len) printn(&digits[--len],1);
}
uint32_t pci_read(uint32_t dev, unsigned reg) {
    outl(0xcf8,0x80000000|dev|(reg&0xfc)); return inl(0xcfc);
}
void pci_write(uint32_t dev, unsigned reg, uint32_t val) {
    outl(0xcf8,0x80000000|dev|(reg&0xfc)); outl(0xcfc,val);
}
uint32_t pci_find(uint16_t vendor, uint16_t device) {
    for (uint32_t slot=0; slot<65536; ++slot)
        if (pci_read(slot<<8,0)==((uint32_t)device<<16|vendor)) return slot<<8;
    return UINT32_MAX;
}
const char *arch_name(void) {
#ifdef __x86_64__
    return "x86_64";
#else
    return "i386";
#endif
}
uint32_t available_mib(void) { return ram_mib; }
uint32_t resident_kib(void) { return ram_kib; }

static bool installing,efi_boot,boot_native_desktop,lxqt_autostart_active,boot_svga2d;
const char *boot_firmware(void) { return efi_boot?"UEFI":"BIOS"; }
bool in_installer(void) { return installing; }
const struct file *boot_file_at(unsigned i) { return i<boot_count?&boot_files[i]:NULL; }

extern const struct file *installed_find(const char *name);
const struct file *file_find(const char *name) {
    for (size_t i=0; i<boot_count; ++i) if (eq(name,boot_files[i].name)) return &boot_files[i];
    for (unsigned i=0;disk_file_at(i);++i) if (eq(name,disk_file_at(i)->name)) return disk_open_file(i);
    return installed_find(name);
}
void files_list(void) {
    for (size_t i=0; i<boot_count; ++i) { print(boot_files[i].name); print("\n"); }
    for (unsigned i=0;disk_file_at(i);++i) { print(disk_file_at(i)->name); print("\n"); }
    package_list();
}

static void find_executable_memory(const uint8_t *map,uint64_t reserved) {
    if (!map) return;
    const uint64_t ceiling=0x100000000ull;
    uint32_t size=le32(map+4), stride=le32(map+8);
    if (stride<24) return;
    uintptr_t best=0;
    size_t capacity=0;
#ifdef __x86_64__
    const uint64_t high_ceiling=0x400000000ull;
    uintptr_t high_best=0;
    size_t high_capacity=0;
#endif
    for (uint32_t off=16;stride<=size-off;off+=stride) {
        const uint8_t *e=map+off;
        if (le32(e+16)!=1) continue;
        uint64_t begin=le32(e)|(uint64_t)le32(e+4)<<32;
        uint64_t length=le32(e+8)|(uint64_t)le32(e+12)<<32;
#ifdef __x86_64__
        if(begin<high_ceiling){
            uint64_t high_end=begin+(length>high_ceiling-begin?high_ceiling-begin:length);
            uint64_t high_begin=begin<ceiling?ceiling:begin;
            high_begin=(high_begin+4095)&~4095ull;
            high_end&=~4095ull;
            if(high_begin<high_end&&high_end-high_begin>high_capacity){
                high_best=(uintptr_t)high_begin;high_capacity=(size_t)(high_end-high_begin);
            }
        }
#endif
        if (begin>=ceiling) continue;
        uint64_t end=begin+(length>ceiling-begin?ceiling-begin:length);
        if (begin<reserved) begin=reserved;
        begin=(begin+4095)&~4095ull;
        if (begin>=end||end-begin<=capacity) continue;
        best=(uintptr_t)begin;
        capacity=(size_t)(end-begin);
    }
    if (best) executable_memory((void *)best,capacity);
#ifdef __x86_64__
    if(high_best)executable_memory_high((void *)high_best,high_capacity);
#endif
    executable_memory_finalize();
}
static struct framebuffer boot_info(uintptr_t addr) {
    struct framebuffer fb={0};
    const uint8_t *tag=(const uint8_t *)addr+8;
    const uint8_t *end=(const uint8_t *)addr+le32((void *)addr);
    uint64_t usable=0, reserved=(uintptr_t)kernel_end;
    if ((uintptr_t)end>reserved) reserved=(uintptr_t)end;
    const uint8_t *map=NULL;
    ram_kib=(uint32_t)(kernel_end-kernel_start+1023)/1024;
    while (tag+8<=end) {
        uint32_t type=le32(tag), size=le32(tag+4);
        if (!type || size<8 || size>(size_t)(end-tag)) break;
        if (type==1&&size>=9&&tag[size-1]==0) {
            const char *arg=(const char *)tag+8;
            installing=eq(arg,"installer");
            while (*arg) {
                const char *end=arg;
                while (*end&&*end!=' ') ++end;
                if (end-arg==7&&starts(arg,"lang=")) option_from_code(false,arg+5);
                if (end-arg==7&&starts(arg,"keys=")) option_from_code(true,arg+5);
                if (end-arg==14&&!memcmp(arg,"desktop=native",14)) boot_native_desktop=true;
                if (end-arg==10&&!memcmp(arg,"gpu=svga2d",10)) boot_svga2d=true;
                arg=*end?end+1:end;
            }
        }
        if (type==11||type==12||type==17) efi_boot=true;
        if (type==4 && size>=16) ram_mib=(le32(tag+12)+1024)/1024;
        if (type==6&&size>=16) {
            map=tag;
            uint32_t entry_size=le32(tag+8);
            if (entry_size>=24) for (uint32_t off=16;entry_size<=size-off;off+=entry_size) {
                const uint8_t *entry=tag+off;
                if (le32(entry+16)==1)
                    usable+=(uint64_t)le32(entry+12)<<32 | le32(entry+8);
            }
        }
        if (type==3&&size>=16&&le32(tag+12)>reserved) reserved=le32(tag+12);
        if (type==3 && size>=17 && boot_count<40 && tag[size-1]==0) {
            uint32_t start=le32(tag+8), stop=le32(tag+12);
            if (stop>=start) {
                boot_files[boot_count++]=(struct file){(const char *)tag+16,(void *)(uintptr_t)start,stop-start};
                ram_kib+=(stop-start+1023)/1024;
            }
        }
        if (type==8 && size>=38 && le32(tag+12)==0 && tag[28]==32 &&
            tag[29]==1 && tag[32]==16 && tag[33]==8 && tag[34]==8 &&
            tag[35]==8 && tag[36]==0 && tag[37]==8) {
            fb=(struct framebuffer){(void *)(uintptr_t)le32(tag+8),le32(tag+16)/4,le32(tag+20),le32(tag+24)};
        }
        tag+=(size+7u)&~7u;
    }
    if (usable) ram_mib=(uint32_t)(usable>>20);
    if (!installing) find_executable_memory(map,reserved);
    return fb;
}
#include "apt.inc"

/* Read the optional, credential-free QEMU fw_cfg proxy supplied by the host. */
static void boot_proxy(void) {
    if (pci_find(0x1234,0x1111)==UINT32_MAX) return;
    outw(0x510,0);
    for (unsigned i=0;i<4;i++) if (inb(0x511)!="QEMU"[i]) return;
    outw(0x510,0x19);
    uint32_t count=0;
    for (unsigned i=0;i<4;i++) count=(count<<8)|inb(0x511);
    if (count>4096) return;
    while (count--) {
        uint8_t entry[64];
        for (unsigned i=0;i<64;i++) entry[i]=inb(0x511);
        bool gateway=!memcmp(entry+8,"opt/basicos/gateway",sizeof("opt/basicos/gateway"));
        if (!gateway&&memcmp(entry+8,"opt/basicos/proxy",sizeof("opt/basicos/proxy"))) continue;
        if (entry[0]||entry[1]||entry[2]||!entry[3]||entry[3]>=160) return;
        char value[160]={0};
        outw(0x510,entry[4]*256+entry[5]);
        for (unsigned i=0;i<entry[3];i++) value[i]=inb(0x511);
        if (set_web_proxy(value)) {
            if (gateway) enable_proxy_https();
#ifdef __x86_64__
            strcopy(apt_proxy,value,sizeof(apt_proxy));
#endif
        }
        return;
    }
}
static void entropy(void) {
    uint8_t value[16];
    const char hex[]="0123456789abcdef";
    if (!rng_read(value,sizeof(value))) { print("virtio-rng: aygit bulunamadi veya yanit vermedi.\n"); return; }
    print("virtio_rng.0: ");
    for (unsigned i=0; i<sizeof(value); ++i) {
        char bytes[]={hex[value[i]>>4],hex[value[i]&15]};
        printn(bytes,2);
    }
    print("\n");
}
static void print_drivers(void) {
    print("Ethernet: "); print(net_name()); print("\n");
    print("Wi-Fi: "); print(wifi_name()); print("\n");
    print("Bluetooth: "); print(bluetooth_name()); print("\n");
    print("USB: "); print(usb_name()); print(" | "); number(usb_device_count()); print("\n");
    print("GPU: "); print(gpu_name()); print("\n");
}
static char sudo_command[sizeof(line)], sudo_input[64];
static unsigned sudo_length;
static bool sudo_asking;
void shell_cancel_sudo(void) {
    sudo_asking=false; sudo_length=0;
    secure_clear(sudo_input,sizeof(sudo_input));
    secure_clear(sudo_command,sizeof(sudo_command));
}
static void sudo_run(const char *command) {
    if (!*command||eq(command,"sudo")||starts(command,"sudo ")) {
        print("sudo <command>\n");
        return;
    }
    strcopy(sudo_command,command,sizeof(sudo_command));
    if (security_required(true)&&!security_authorized()) {
        sudo_asking=true;
        print(tr("Sudo parolası: ","Sudo password: "));
        return;
    }
    shell_run(sudo_command);
    secure_clear(sudo_command,sizeof(sudo_command));
}
static bool run_program(const char *name,const char *arg) {
    if (*name=='/'&&!*arg&&execute_system_path(name)) return true;
    if (starts(name,"./")) name+=2;
    if (*name=='/'&&*arg) {
        char full[1536];
        size_t n=strlen(name),m=strlen(arg);
        if (n+m+2>sizeof(full)) return false;
        memcpy(full,name,n);
        full[n]=' ';
        memcpy(full+n+1,arg,m+1);
        if (execute_system_path(full)) return true;
    }
    for (size_t i=0;i<boot_count;++i) if (eq(name,boot_files[i].name)) {
        execute_args(&boot_files[i],arg);
        return true;
    }
    for (unsigned i=0;disk_file_at(i);++i) if (eq(name,disk_file_at(i)->name)&&!disk_is_directory(i)) {
        if (*arg&&file_kind(name)!=FILE_EXE) execute_args(disk_open_file(i),arg);
        else execute_disk(i);
        return true;
    }
    const struct file *installed=installed_find(name);
    if (!installed) {
        static const char *dirs[]={"/usr/local/bin/","/usr/bin/","/bin/","/usr/sbin/","/sbin/"};
        for (const char *s=name;*s;s++) if (*s=='/') return false;
        for (unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++) {
            char full[1536];
            size_t d=strlen(dirs[i]),n=strlen(name),m=strlen(arg);
            if (d+n+m+2>sizeof(full)) return false;
            memcpy(full,dirs[i],d);
            memcpy(full+d,name,n);
            full[d+n]=' ';
            memcpy(full+d+n+1,arg,m+1);
            if (execute_system_path(full)) return true;
        }
        return false;
    }
    execute_args(installed,arg);
    return true;
}
void shell_run(char *cmd) {
    while (*cmd==' ') ++cmd;
    char *arg=cmd;
    while (*arg && *arg!=' ') ++arg;
    if (*arg) *arg++=0;
    while (*arg==' ') ++arg;
    if (!*cmd||ui_locked()) return;
    if (eq(cmd,"sudo")) { sudo_run(arg); return; }
    if (!security_authorized()&&(eq(cmd,"reboot")||((eq(cmd,"apt")||eq(cmd,"apt-get"))&&starts(arg,"install "))||
        (eq(cmd,"dpkg")&&starts(arg,"-i ")))) {
        print(tr("Bu komut için sudo kullanın.\n","Use sudo for this command.\n"));
        return;
    }
    if (eq(cmd,"help")) print("time [sync|UTC|UTC+03:00]  help  uname  free  ls  pwd  echo  cat\napt update | apt list | apt install <paket>\ndpkg -i <dosya.deb>  run <dosya>  rng  ramzip  drivers [ids|gpu|virtio2d|virtio2d-off|svga2d|svga2d-copy|svga2d-test|svga2d-off|ui-damage]  diskstats [expand|trim]  nativeprobe  nativeelfprobe\nweb <adres>  ping <host>  ip  proxy <http://host:port|off>  sudo <komut>\ndesktop  lock  reboot\n");
    else if (eq(cmd,"time")) clock_command(arg);
    else if (eq(cmd,"uname")) { print("BasicOS "); print(arch_name()); print("\n"); }
    else if (eq(cmd,"diskstats")) {
        if(eq(arg,"expand"))disk_cache_boot_prepare();
        else if(eq(arg,"trim"))disk_cache_boot_finish();
        else if(*arg){print("diskstats [expand|trim]\n");return;}
        disk_boot_metrics("shell");
    }
    else if (eq(cmd,"nativeprobe")) {
        if(wayland_guest_active())print("Native probe needs the idle recovery shell.\n");
        else if(eq(arg,"watchdog"))print(native_user_watchdog_probe()?"NATIVE_WATCHDOG_PROBE_OK\n":"NATIVE_WATCHDOG_PROBE_FAIL\n");
        else print(native_user_probe()?"NATIVE_PROBE_OK\n":"NATIVE_PROBE_FAIL\n");
    }
    else if (eq(cmd,"nativeelfprobe")) {
        if(wayland_guest_active())print("Native ELF probe needs the idle recovery shell.\n");
        else if(eq(arg,"tools"))print(native_tools_probe()?"NATIVE_TOOLS_PROBE_OK\n":"NATIVE_TOOLS_PROBE_FAIL\n");
        else if(eq(arg,"rust"))print(native_rust_probe()?"NATIVE_RUST_PROBE_OK\n":"NATIVE_RUST_PROBE_FAIL\n");
        else if(eq(arg,"huge"))print(native_huge_probe()?"NATIVE_HUGE_PROBE_OK\n":"NATIVE_HUGE_PROBE_FAIL\n");
        else if(eq(arg,"parallel"))print(native_elf_parallel_probe()?"NATIVE_ELF_PARALLEL_PROBE_OK\n":"NATIVE_ELF_PARALLEL_PROBE_FAIL\n");
        else print(native_elf_probe()?"NATIVE_ELF_PROBE_OK\n":"NATIVE_ELF_PROBE_FAIL\n");
    }
    else if (eq(cmd,"drivers")) {
        if(eq(arg,"ids"))hardware_driver_ids();else if(eq(arg,"gpu"))hardware_gpu_inventory();
        else if(eq(arg,"virtio2d"))print(virtio_gpu_start(ui_canvas_framebuffer())?"VIRTIO_GPU_MIRROR_ACTIVE (2D only)\n":"VIRTIO_GPU_MIRROR_UNAVAILABLE\n");
        else if(eq(arg,"virtio2d-off"))print(virtio_gpu_stop()?"VIRTIO_GPU_MIRROR_STOPPED\n":"VIRTIO_GPU_MIRROR_RESET_FAILED\n");
        else if(eq(arg,"svga2d"))print(svga2d_start(ui_display_framebuffer(),false)?"SVGA2D_BACKEND_ACTIVE\n":"SVGA2D_BACKEND_UNAVAILABLE\n");
        else if(eq(arg,"svga2d-copy"))print(svga2d_start(ui_display_framebuffer(),true)?"SVGA2D_BACKEND_ACTIVE\n":"SVGA2D_BACKEND_UNAVAILABLE\n");
        else if(eq(arg,"svga2d-test"))print(svga2d_start(ui_display_framebuffer(),false)&&svga2d_arm_test()?"SVGA2D_VERIFY_ARMED\n":"SVGA2D_BACKEND_UNAVAILABLE\n");
        else if(eq(arg,"ui-damage"))ui_damage_report();
        else if(eq(arg,"svga2d-off"))print(svga2d_stop()?"SVGA2D_BACKEND_STOPPED\n":"SVGA2D_BACKEND_RESET_FAILED\n");
        else print_drivers();
    }
    else if (eq(cmd,"ramzip")) {
        unsigned pages,bytes;
        ramzip_info(&pages,&bytes);
        print("RAMZIP /dev/zram0: "); number(RAMZIP_SIZE/1024);
        print(" KiB logical, "); number(pages); print(" allocated pages, ");
        number(bytes); print(" / "); number(RAMZIP_POOL); print(" compressed bytes\n");
        if (eq(arg,"test")) print(ramzip_selftest()?"RAMZIP_OK\n":"RAMZIP_FAIL\n");
    }
    else if (eq(cmd,"lock")) ui_lock();
    else if (eq(cmd,"ping")) {
        if (*arg) net_ping(arg); else print("ping <host>\n");
    } else if (eq(cmd,"proxy")) {
        if (!security_authorized()) print("sudo proxy <http://host:port|off>\n");
        else print(set_web_proxy(arg)?"Basic Web proxy OK\n":"proxy <http://host:port|off>\n");
    } else if (eq(cmd,"ip")||eq(cmd,"ifconfig")) {
        net_configure();
        const char *address=net_address(false);
        print(net_name()); print("\n");
        if (address) {
            print("IPv4: "); print(address);
            print(net_address(true)?" (DHCP)\n":" (QEMU)\n");
        } else print(tr("IPv4 bağlantısı yok.\n","No IPv4 connection.\n"));
    }
    else if (eq(cmd,"free")) {
        unsigned cached=0,encoded=0;
        disk_cache_info(&cached,&encoded);
        print("RAM "); number(available_mib()); print(" MiB | Cekirdek + moduller ~");
        number(resident_kib()); print(" KiB | Sikistirilmis disk onbellegi ");
        number(cached); print("/512 sektor, kodlu veri ");
        number(encoded/1024); print(" KiB, sabit RAM alani 64 KiB\n");
    } else if (eq(cmd,"pwd")) print("/\n");
    else if (eq(cmd,"ls")) files_list();
    else if (eq(cmd,"echo")) { print(arg); print("\n"); }
    else if (eq(cmd,"rng")) entropy();
    else if (eq(cmd,"web")) { browser_open(*arg?arg:"basicos:start"); ui_show(BROWSER); }
    else if (eq(cmd,"desktop")) ui_show(DESKTOP);
    else if (eq(cmd,"reboot")) outb(0x64,0xfe);
    else if (eq(cmd,"cat")) {
        const struct file *f=file_find(arg);
        if (f) { printn(f->data,f->size); print("\n"); }
        else print("Dosya bulunamadi.\n");
    } else if ((eq(cmd,"apt")||eq(cmd,"apt-get"))) apt_command(arg);
    else if (eq(cmd,"dpkg") && starts(arg,"-i ")) package_install(file_find(arg+3));
    else if (eq(cmd,"run")) { if (!run_program(arg,"")) execute(NULL); }
    else if (!run_program(cmd,arg)) print("Komut bulunamadi. help yazin.\n");
}
void shell_key(char ch) {
    if (ui_locked()) return;
    if (sudo_asking) {
        if (ch=='\r'||ch=='\n') {
            print("\n");
            sudo_input[sudo_length]=0;
            bool allowed=security_verify(true,sudo_input);
            sudo_asking=false;
            if (allowed) {
                security_grant(true); shell_run(sudo_command); security_grant(false);
            } else print(tr("Parola yanlış.\n","Incorrect password.\n"));
            shell_cancel_sudo();
            print("orxan$ ");
        } else if (ch==27) { shell_cancel_sudo(); print("\norxan$ "); }
        else if ((ch=='\b'||ch==127)&&sudo_length) --sudo_length;
        else if ((uint8_t)ch>=32&&ch!=127&&sudo_length+1<sizeof(sudo_input))
            sudo_input[sudo_length++]=ch;
        return;
    }
    if (ch=='\r'||ch=='\n') {
        print("\n"); line[line_len]=0; shell_run(line);
        line_len=0; if (!sudo_asking&&!ui_locked()) print("orxan$ ");
    } else if (ch=='\b'||ch==127) {
        if (line_len) {
            do { --line_len; } while (line_len&&((uint8_t)line[line_len]&0xc0)==0x80);
            print("\b \b");
        }
    } else if ((uint8_t)ch>=32 && line_len+1<sizeof(line)) {
        line[line_len++]=ch; printn(&ch,1);
    }
}
static bool ps2_wait(bool output) {
    for (unsigned i=0;i<100000;++i) {
        uint8_t status=inb(0x64);
        if (status!=0xff&&(output?(status&1):!(status&2))) return true;
        relax();
    }
    return false;
}
static bool ps2_command(uint8_t value) {
    if (!ps2_wait(false)) return false;
    outb(0x64,value);
    return true;
}
static bool ps2_data(uint8_t value) {
    if (!ps2_wait(false)) return false;
    outb(0x60,value);
    return true;
}
static bool ps2_reply(bool mouse,uint8_t *value) {
    for (unsigned i=0;i<32&&ps2_wait(true);++i) {
        uint8_t status=inb(0x64);
        uint8_t data=inb(0x60);
        if (!(status&0xc0)&&((status&0x20)!=0)==mouse) { *value=data; return true; }
    }
    return false;
}
static bool ps2_device(bool mouse,uint8_t command) {
    for (unsigned retry=0;retry<3;++retry) {
        uint8_t reply;
        if ((mouse&&!ps2_command(0xd4))||!ps2_data(command)||!ps2_reply(mouse,&reply)) return false;
        if (reply==0xfa) return true;
        if (reply!=0xfe) return false;
    }
    return false;
}
static bool ps2_keyboard, ps2_mouse;
static void ps2_init(void) {
    if (!ps2_command(0xad)||!ps2_command(0xa7)) return;
    for (unsigned i=0;i<32&&(inb(0x64)&1);++i) (void)inb(0x60);
    uint8_t config;
    if (!ps2_command(0x20)||!ps2_reply(false,&config)) return;
    config=(config&~3u)|0x40; /* Poll both ports and translate keyboard set 2 to set 1. */
    if (!ps2_command(0x60)||!ps2_data(config)) return;
    if (ps2_command(0xae))
        ps2_keyboard=ps2_device(false,0xf5)&&ps2_device(false,0xf0)&&
                     ps2_device(false,2)&&ps2_device(false,0xf4);
    if (ps2_command(0xa8))
        ps2_mouse=ps2_device(true,0xf6)&&ps2_device(true,0xf4);
}
static bool reading_console;
static char console_key;
bool console_waiting(void) { return reading_console; }
static void deliver_key(char ch) {
    if (reading_console) { console_key=ch; return; }
    if (!ui_key(ch)&&!installing) { ui_show(TERMINAL); shell_key(ch); }
}
static void deliver_symbol(uint16_t value) {
    if (value<0x80) deliver_key((char)value);
    else if (value<0x800) {
        deliver_key((char)(0xc0|(value>>6)));
        deliver_key((char)(0x80|(value&63)));
    } else {
        deliver_key((char)(0xe0|(value>>12)));
        deliver_key((char)(0x80|((value>>6)&63)));
        deliver_key((char)(0x80|(value&63)));
    }
}
struct scan_state {
    bool extended, altgr, control, extended_control;
    uint8_t shifts, pause_bytes;
};
static struct scan_state ps2_scan, usb_scan;
static void scan_code(struct scan_state *state,uint8_t key) {
    static const char plain[]="\0\0331234567890-=\b\tqwertyuiop[]\n\0asdfghjkl;'\x60\0\\zxcvbnm,./\0*\0 ";
    static const char upper[]="\0\033!@#$%^&*()_+\b\tQWERTYUIOP{}\n\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
    if (state->pause_bytes) { --state->pause_bytes; return; }
    if (key==0xe1) { state->pause_bytes=5; state->extended=false; return; }
    if (key==0xe0) { state->extended=true; return; }
    if(reading_console&&wayland_guest_scan(key,state->extended)){state->extended=false;return;}
    if (state->extended) {
        state->extended=false;
        if (reading_console) return;
        if (key==0x38||key==0xb8) state->altgr=key==0x38;
        if (key==0x1d||key==0x9d) state->extended_control=key==0x1d;
        if (key==0x53) deliver_key(127);
        if (key==0x5b) ui_start_toggle();
        if (key==0x49) ui_scroll(-15);
        if (key==0x51) ui_scroll(15);
        if (key==0x4b) ui_menu_horizontal(-1);
        if (key==0x4d) ui_menu_horizontal(1);
        if (key==0x48) ui_scroll(-1);
        if (key==0x50) ui_scroll(1);
        return;
    }
    if (key==0x1d||key==0x9d) { state->control=key==0x1d; return; }
    if ((key&0x7f)==42||(key&0x7f)==54) {
        unsigned bit=(key&0x7f)==42?1u:2u;
        if (key&0x80) state->shifts&=~bit;
        else state->shifts|=bit;
        return;
    }
    if (key&0x80) return;
    if (reading_console&&key>=59&&key<=68) return;
    if (key==68) { ui_menu_toggle(); return; }
    if (key>=59 && key<=63) { if (!installing) ui_show((enum app)(key-58)); return; }
    if ((state->control||state->extended_control)&&key<sizeof(plain)&&plain[key]>='a'&&plain[key]<='z') {
        deliver_key((char)(plain[key]-'a'+1));
        return;
    }
    bool shift=(ps2_scan.shifts|usb_scan.shifts)!=0;
    uint16_t mapped=keyboard_symbol(key,shift,ps2_scan.altgr||usb_scan.altgr);
    if (mapped) deliver_symbol(mapped);
    else if (key<sizeof(plain)&&plain[key]) deliver_key((shift?upper:plain)[key]);
}
void input_scan(uint8_t key) { scan_code(&usb_scan,key); }
static void input_poll(void) {
    static uint8_t packet[3], pos;
    uint8_t status=inb(0x64);
    if (status==0xff||!(status&1)) return;
    uint8_t key=inb(0x60);
    if (status&0xc0) {
        if (status&0x20) pos=0;
        else ps2_scan=(struct scan_state){0};
        return;
    }
    if (status&0x20) {
        if (!ps2_mouse) return;
        if (!pos && !(key&8)) return;
        packet[pos++]=key;
        if (pos==3) {
            pos=0;
            if (!vbox_mouse_packet(packet[0]&3)&&!(packet[0]&0xc0))
                ui_mouse((int)packet[1]-((packet[0]&16)?256:0),
                         (int)packet[2]-((packet[0]&32)?256:0),packet[0]&3);
        }
        return;
    }
    if (ps2_keyboard) scan_code(&ps2_scan,key);
}
bool guest_cancel_requested(void) {
#ifdef __x86_64__
    /* Repeated empty port accesses are especially costly after LXQt:
     * the browser's idle workers can cause tens of thousands of polls
     * per second. Keep the boot interval and use one millisecond while
     * interactive; the original hardware drain and serial recovery
     * below remain intact. */
    static struct input_poll_gate input_gate;
    uint64_t now=0;
    bool clock_valid=guest_monotonic_ms(&now);
    if(!input_poll_due(&input_gate,ui_lxqt_boot_loading(),clock_valid,now))return false;
#endif
    uint8_t status=inb(COM1+5);
    if (status!=0xff&&(status&1)&&inb(COM1)==3) return true;
    reading_console=true;
    console_key=0;
    /* A PS/2 mouse packet is three bytes. Drain a bounded pending burst
       while an ELF session is running instead of one byte per scheduler poll. */
    for(unsigned i=0;i<16&&(inb(0x64)&1);i++)input_poll();
    usb_poll();vbox_mouse_poll();
    ui_lxqt_boot_tick();
    reading_console=false;
    /* Ordinary keyboard Escape/Ctrl+C must not close the default graphical session.
       Serial Ctrl+C above remains an explicit recovery action. */
    return !lxqt_autostart_active&&(console_key==3||console_key==27);
}
char console_read_key(void) {
    reading_console=true;
    console_key=0;
    ui_draw();
    while (!console_key) {
        uint8_t status=inb(COM1+5);
        if (status!=0xff&&(status&1)) console_key=inb(COM1);
        else { input_poll(); usb_poll(); vbox_mouse_poll(); }
        relax();
    }
    reading_console=false;
    return console_key;
}
/* A complete installed LXQt profile is opt-in at image construction,
   and is the default desktop on that image. Recovery boot and the native
   installer never launch userland, nor does a locked login screen. */
static bool default_lxqt_profile(void){
#ifdef __x86_64__
    static const char profile[]="lxqt\n";
    struct exfat_node marker,session,panel,bus,supervisor;
    char value[sizeof(profile)-1];
    return !boot_native_desktop&&disk_system_file("/etc/basicos/default-desktop",&marker)&&
        marker.length==sizeof(value)&&exfat_read(&marker,0,value,sizeof(value))&&
        !memcmp(value,profile,sizeof(value))&&
        disk_system_file("/usr/bin/basicos-lxqt-session",&supervisor)&&supervisor.length&&
        disk_system_file("/usr/bin/lxqt-session",&session)&&session.length&&
        disk_system_file("/usr/bin/lxqt-panel",&panel)&&panel.length&&
        disk_system_file("/usr/bin/dbus-daemon",&bus)&&bus.length;
#else
    return false;
#endif
}
void kernel_main(uintptr_t mb, uint32_t magic) {
    serial_init();
    if (magic!=0x36d76289) { print("Multiboot2 gerekli.\n"); return; }
    disk_boot_metrics("kernel-entry");
#ifdef __x86_64__
    native_byte_calibrate();
    print("BASICOS_NATIVE_COPY_MODE ");print(copy_wide?"wide":"byte");
    print(" FILL ");print(fill_wide?"wide":"byte");print("\n");
#endif
    struct framebuffer display=boot_info(mb);
    usb_init();
    if (!installing) { disk_load_apps(); (void)config_load(); disk_restore_packages(); hardware_scan(); }
    rng_init();
    net_init();
    boot_proxy();
    display=gpu_init(display);
    ps2_init();
    ui_init(display);
    if(boot_svga2d&&!installing)print(svga2d_start(display,false)?"SVGA2D_BOOT_ACTIVE\n":"SVGA2D_BOOT_FALLBACK\n");
    if(ps2_mouse&&display.base)vbox_mouse_init();
    disk_boot_metrics("devices-ready");
    if (!installing&&security_required(false)) ui_lock();
    bool lxqt_pending=!installing&&display.base&&default_lxqt_profile();
    if(lxqt_pending)ui_lxqt_default(true);
    if (installing) print("BasicOS Installer: 1 Turkce / 2 English / 3 US / 4 Turkish Q, Enter to continue.\n");
    else {
        print("BasicOS 0.1 / "); print(arch_name());
        if (ui_locked()) print("\nBasicOS locked.\n");
        else if(!lxqt_pending)print(tr("\nKomutlar icin help yazin.\norxan$ ","\nType help for commands.\norxan$ "));
        else print("\nBasicOS default desktop: LXQt / native Wayland\n");
    }
    ui_draw();
    if (!installing&&!network_disabled()) {
        disk_boot_metrics("clock-sync-start");
        clock_command("boot");
        disk_boot_metrics("clock-sync-ready");
    }
    bool last_cr=false;
    for (;;) {
        if(lxqt_pending&&!ui_locked()){
            lxqt_pending=false;
            print("LXQt default session starting\n");
            disk_cache_boot_prepare();
            disk_boot_metrics("lxqt-start");
            lxqt_autostart_active=true;
            (void)execute_system_path("/usr/bin/basicos-lxqt-session");
            lxqt_autostart_active=false;
            disk_cache_boot_finish();
            ui_guest_reset();ui_lxqt_default(false);
            print("LXQt session ended; BasicOS recovery desktop.\norxan$ ");
        }
        uint8_t serial_status=inb(COM1+5);
        if (serial_status!=0xff&&(serial_status&1)) {
            char c=inb(COM1);
            if (!(serial_status&0x1c)&&(c!='\n'||!last_cr)) {
                if (installing) ui_key(c=='\r'?'\n':c);
                else if (!ui_locked()) shell_key(c);
            }
            last_cr=c=='\r';
        }
        input_poll();
        usb_poll();vbox_mouse_poll();
        ui_lxqt_boot_tick();
        ui_draw();
        relax();
    }
}

#ifdef __i386__
/* GCC's freestanding 32-bit ABI uses these helpers for wide division. */
uint64_t __udivmoddi4(uint64_t n,uint64_t d,uint64_t *remainder) {
    uint64_t quotient=0;
    if (!d) __builtin_trap();
    for (unsigned i=64;i--;) {
        if ((n>>i)>=d) {
            n-=d<<i;
            quotient|=UINT64_C(1)<<i;
        }
    }
    if (remainder) *remainder=n;
    return quotient;
}
uint64_t __udivdi3(uint64_t n,uint64_t d) {
    return __udivmoddi4(n,d,NULL);
}
#endif

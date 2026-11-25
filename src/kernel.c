/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"

#define COM1 0x3f8
static struct file boot_files[40];
static size_t boot_count;
static uint32_t ram_mib, ram_kib;
static char line[160];
static unsigned line_len;
extern char kernel_start[], kernel_end[];

void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *out=dst; const uint8_t *in=src;
    for (size_t i=0; i<n; ++i) out[i]=in[i];
    return dst;
}
void *memmove(void *dst, const void *src, size_t n) {
    uint8_t *out=dst;
    const uint8_t *in=src;
    if ((uintptr_t)out<=(uintptr_t)in) return memcpy(dst,src,n);
    while (n) { --n; out[n]=in[n]; }
    return dst;
}
void *memset(void *dst, int c, size_t n) {
    uint8_t *out=dst;
    for (size_t i=0; i<n; ++i) out[i]=(uint8_t)c;
    return dst;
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

static bool installing,efi_boot;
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

static struct framebuffer boot_info(uintptr_t addr) {
    struct framebuffer fb={0};
    const uint8_t *tag=(const uint8_t *)addr+8;
    const uint8_t *end=(const uint8_t *)addr+le32((void *)addr);
    uint64_t usable=0;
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
                arg=*end?end+1:end;
            }
        }
        if (type==11||type==12||type==17) efi_boot=true;
        if (type==4 && size>=16) ram_mib=(le32(tag+12)+1024)/1024;
        if (type==6&&size>=16) {
            uint32_t entry_size=le32(tag+8);
            if (entry_size>=24) for (uint32_t off=16;entry_size<=size-off;off+=entry_size) {
                const uint8_t *entry=tag+off;
                if (le32(entry+16)==1)
                    usable+=(uint64_t)le32(entry+12)<<32 | le32(entry+8);
            }
        }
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
    return fb;
}
static void apt_command(const char *arg) {
    if (eq(arg,"list")||eq(arg,"update")) {
        if (eq(arg,"update")) print("BasicOS disk deposu hazir.\n");
        for (size_t i=0;i<boot_count;++i) {
            const char *name=boot_files[i].name;
            size_t len=strlen(name);
            if (len>4&&eq(name+len-4,".deb")) {
                printn(name,len-4); print("/yerel\n");
            }
        }
    } else if (starts(arg,"install ")) {
        const char *name=arg+8;
        size_t len=strlen(name);
        if (!len||len>=80) { print("Gecersiz paket adi.\n"); return; }
        char file[84];
        memcpy(file,name,len);
        memcpy(file+len,".deb",5);
        package_install(file_find(file));
    } else print("Kullanim: apt update | apt list | apt install <paket>\n");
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
static char sudo_command[160], sudo_input[64];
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
void shell_run(char *cmd) {
    while (*cmd==' ') ++cmd;
    char *arg=cmd;
    while (*arg && *arg!=' ') ++arg;
    if (*arg) *arg++=0;
    while (*arg==' ') ++arg;
    if (!*cmd||ui_locked()) return;
    if (eq(cmd,"sudo")) { sudo_run(arg); return; }
    if (!security_authorized()&&(eq(cmd,"reboot")||(eq(cmd,"apt")&&starts(arg,"install "))||
        (eq(cmd,"dpkg")&&starts(arg,"-i ")))) {
        print(tr("Bu komut için sudo kullanın.\n","Use sudo for this command.\n"));
        return;
    }
    if (eq(cmd,"help")) print("help  uname  free  ls  pwd  echo  cat\napt update | apt list | apt install <paket>\ndpkg -i <dosya.deb>  run <dosya>  rng  drivers\nweb <adres>  ping <host>  ip  sudo <komut>\ndesktop  lock  reboot\n");
    else if (eq(cmd,"uname")) { print("BasicOS "); print(arch_name()); print("\n"); }
    else if (eq(cmd,"drivers")) print_drivers();
    else if (eq(cmd,"lock")) ui_lock();
    else if (eq(cmd,"ping")) {
        if (*arg) net_ping(arg); else print("ping <host>\n");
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
        print("RAM "); number(available_mib()); print(" MiB | Cekirdek + moduller ~");
        number(resident_kib()); print(" KiB\n");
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
    } else if (eq(cmd,"apt")) apt_command(arg);
    else if (eq(cmd,"dpkg") && starts(arg,"-i ")) package_install(file_find(arg+3));
    else if (eq(cmd,"run")) execute(file_find(arg));
    else {
        const struct file *f=file_find(cmd);
        if (f) execute(f);
        else print("Komut bulunamadi. help yazin.\n");
    }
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
        uint8_t s=inb(0x64);
        if (output ? (s&1) : !(s&2)) return true;
    }
    return false;
}
static void ps2_command(uint8_t c) { if (ps2_wait(false)) outb(0x64,c); }
static void ps2_data(uint8_t c) { if (ps2_wait(false)) outb(0x60,c); }
static void mouse_init(void) {
    ps2_command(0xa8);
    ps2_command(0xd4); ps2_data(0xf6);
    if (ps2_wait(true)) (void)inb(0x60);
    ps2_command(0xd4); ps2_data(0xf4);
    if (ps2_wait(true)) (void)inb(0x60);
}
static void deliver_key(char ch) {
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
void input_scan(uint8_t key) {
    static bool shift, extended, altgr, control, extended_control;
    static const char plain[]="\0\0331234567890-=\b\tqwertyuiop[]\n\0asdfghjkl;'\x60\0\\zxcvbnm,./\0*\0 ";
    static const char upper[]="\0\033!@#$%^&*()_+\b\tQWERTYUIOP{}\n\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
    if (key==0xe0) { extended=true; return; }
    if (extended) {
        extended=false;
        if (key==0x38||key==0xb8) altgr=key==0x38;
        if (key==0x1d||key==0x9d) extended_control=key==0x1d;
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
    if (key==0x1d||key==0x9d) { control=key==0x1d; return; }
    if (key==42||key==54) { shift=true; return; }
    if (key==170||key==182) { shift=false; return; }
    if (key==68) { ui_menu_toggle(); return; }
    if (key>=59 && key<=63) { if (!installing) ui_show((enum app)(key-58)); return; }
    if ((control||extended_control)&&key<sizeof(plain)&&plain[key]>='a'&&plain[key]<='z') {
        deliver_key((char)(plain[key]-'a'+1));
        return;
    }
    uint16_t mapped=keyboard_symbol(key,shift,altgr);
    if (mapped) deliver_symbol(mapped);
    else if (key<sizeof(plain)&&plain[key]) deliver_key((shift?upper:plain)[key]);
}
static void input_poll(void) {
    static uint8_t packet[3], pos;
    uint8_t status=inb(0x64);
    if (!(status&1)) return;
    uint8_t key=inb(0x60);
    if (status&0x20) {
        if (!pos && !(key&8)) return;
        packet[pos++]=key;
        if (pos==3) {
            pos=0;
            if (!(packet[0]&0xc0))
                ui_mouse((int)packet[1]-((packet[0]&16)?256:0),
                         (int)packet[2]-((packet[0]&32)?256:0),packet[0]&1);
        }
        return;
    }
    input_scan(key);
}
void kernel_main(uintptr_t mb, uint32_t magic) {
    serial_init();
    if (magic!=0x36d76289) { print("Multiboot2 gerekli.\n"); return; }
    struct framebuffer display=boot_info(mb);
    if (!installing) { disk_load_apps(); (void)config_load(); hardware_scan(); }
    rng_init();
    net_init();
    display=gpu_init(display);
    mouse_init();
    usb_init();
    ui_init(display);
    if (!installing&&security_required(false)) ui_lock();
    if (installing) print("BasicOS Installer: 1 Turkce / 2 English / 3 US / 4 Turkish Q, Enter to continue.\n");
    else {
        print("BasicOS 0.1 / "); print(arch_name());
        if (ui_locked()) print("\nBasicOS locked.\n");
        else print(tr("\nKomutlar icin help yazin.\norxan$ ","\nType help for commands.\norxan$ "));
    }
    ui_draw();
    bool last_cr=false;
    for (;;) {
        if (inb(COM1+5)&1) {
            char c=inb(COM1);
            if (c!='\n'||!last_cr) {
                if (installing) ui_key(c=='\r'?'\n':c);
                else if (!ui_locked()) shell_key(c);
            }
            last_cr=c=='\r';
        }
        input_poll();
        usb_poll();
        ui_draw();
        relax();
    }
}

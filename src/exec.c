/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"

/* The guest instruction pointer and every guest pointer are offsets into this arena. */
#define ARENA (1024*1024)
#define STACK (ARENA-65536)
static uint8_t arena[ARENA],output[65536];

enum { AX,CX,DX,BX,SP,BP,SI,DI };
enum win_import { WIN_PUTS, WIN_EXIT, WIN_HANDLE, WIN_WRITE, WIN_ERROR, WIN_CREATE_DIR, WIN_CREATE_FILE, WIN_CLOSE,
                  WIN_MEMCPY, WIN_MEMSET, WIN_STRLEN, WIN_IMPORTS };
struct vm {
    uint64_t base, ip, code_start, code_end, r[16], iat[WIN_IMPORTS];
    uint32_t last_error;
    bool long_mode, windows, installer, zero, output_replace, needs_clr, needs_msvc;
    char output_path[160];
    size_t output_size;
};
static bool range(size_t start,size_t length,size_t maximum) {
    return start<=maximum && length<=maximum-start;
}
static uint8_t *memory(struct vm *vm,uint64_t addr,size_t length) {
    if (addr<vm->base||addr-vm->base>ARENA||length>ARENA-(size_t)(addr-vm->base)) return NULL;
    return arena+(size_t)(addr-vm->base);
}
static bool fetch(struct vm *vm,unsigned len,uint32_t *out) {
    if (vm->ip<vm->code_start||vm->ip>vm->code_end||len>vm->code_end-vm->ip) return false;
    const uint8_t *p=memory(vm,vm->ip,len);
    if (!p) return false;
    *out=len==1?*p:le32(p);
    vm->ip+=len;
    return true;
}
static bool arena_string(struct vm *vm,uint64_t addr,const char *text,bool ignore_case) {
    size_t size=strlen(text)+1;
    const uint8_t *p=memory(vm,addr,size);
    if (!p) return false;
    for (size_t i=0;i<size;++i) {
        uint8_t c=p[i];
        if (ignore_case&&c>='A'&&c<='Z') c+=32;
        if (c!=(uint8_t)text[i]) return false;
    }
    return true;
}
static bool elf_load(const struct file *f,struct vm *vm) {
    const uint8_t *d=f->data;
    if (f->size<52||d[5]!=1||d[6]!=1||(d[4]!=1&&d[4]!=2)||le16(d+16)!=2) return false;
    vm->long_mode=d[4]==2;
    if (vm->long_mode && f->size<64) return false;
    if (le16(d+18)!=(vm->long_mode?62:3)) return false;
    uint32_t entry=le32(d+24), ph=le32(d+(vm->long_mode?32:28));
    unsigned phsize=le16(d+(vm->long_mode?54:42)), count=le16(d+(vm->long_mode?56:44));
    if (vm->long_mode && (le32(d+28)||le32(d+36))) return false;
    if (phsize!=(vm->long_mode?56:32)||count>32||!range(ph,(size_t)count*phsize,f->size)) return false;
    vm->base=entry&0xfff00000u;
    if (vm->base>UINT32_MAX-ARENA) return false;
    for (unsigned i=0;i<count;++i) {
        const uint8_t *p=d+ph+i*phsize;
        if (le32(p)==3) return false; /* PT_INTERP */
        if (le32(p)!=1) continue;
        uint32_t off,va,filesz,memsz,flags;
        if (vm->long_mode) {
            if (le32(p+12)||le32(p+20)||le32(p+36)||le32(p+44)) return false;
            off=le32(p+8); va=le32(p+16); filesz=le32(p+32); memsz=le32(p+40); flags=le32(p+4);
        } else {
            off=le32(p+4); va=le32(p+8); filesz=le32(p+16); memsz=le32(p+20); flags=le32(p+24);
        }
        if (va<vm->base||!range(va-vm->base,memsz,STACK)||filesz>memsz||!range(off,filesz,f->size)) return false;
        memcpy(arena+va-vm->base,d+off,filesz);
        if ((flags&1)&&entry>=va&&entry-va<filesz) { vm->code_start=va; vm->code_end=va+filesz; }
    }
    vm->ip=entry;
    return vm->code_end!=0;
}
static bool pe_prefix(struct vm *vm,uint64_t address,const char *prefix) {
    size_t len=strlen(prefix);
    const uint8_t *data=memory(vm,address,len);
    if (!data) return false;
    for (size_t i=0;i<len;++i) {
        uint8_t c=data[i];
        if (c>='A'&&c<='Z') c+=32;
        if (c!=(uint8_t)prefix[i]) return false;
    }
    return true;
}
static const char *win_string(struct vm *vm,uint64_t address,size_t limit) {
    const uint8_t *data=memory(vm,address,1);
    if (!data) return NULL;
    size_t max=(size_t)(arena+ARENA-data);
    if (limit>max) limit=max;
    for (size_t i=0;i<limit;++i) if (!data[i]) return (const char *)data;
    return NULL;
}
static bool pe_imports(struct vm *vm,uint32_t rva,uint32_t size) {
    if (!range(rva,size,STACK)) return false;
    unsigned stride=vm->long_mode?8:4;
    for (uint32_t i=0;i+20<=size;i+=20) {
        uint8_t *p=arena+rva+i;
        uint32_t module=le32(p+12), iat=le32(p+16), lookup=le32(p);
        if (!iat&&!module&&!lookup) return vm->iat[WIN_EXIT]!=0;
        if (!lookup) lookup=iat;
        bool crt=module<STACK&&(arena_string(vm,vm->base+module,"msvcrt.dll",true)||
                                arena_string(vm,vm->base+module,"ucrtbase.dll",true));
        bool kernel=module<STACK && arena_string(vm,vm->base+module,"kernel32.dll",true);
        if (!crt&&!kernel) {
            vm->needs_msvc=module<STACK&&(pe_prefix(vm,vm->base+module,"vcruntime")||
                                         pe_prefix(vm,vm->base+module,"msvcp"));
            return false;
        }
        for (unsigned j=0;j<32;++j) {
            if (!range(lookup,(j+1)*stride,STACK)||!range(iat,(j+1)*stride,STACK)) return false;
            const uint8_t *thunk=arena+lookup+j*stride;
            uint32_t spec=le32(thunk);
            if (vm->long_mode&&le32(thunk+4)) return false;
            if (!spec) break;
            if (!range(spec,3,STACK)) return false;
            static const char *const imports[]={"puts","ExitProcess","GetStdHandle","WriteFile","GetLastError",
                "CreateDirectoryA","CreateFileA","CloseHandle","memcpy","memset","strlen"};
            unsigned index=0;
            while (index<WIN_IMPORTS&&
                   ((((index==WIN_PUTS||index>=WIN_MEMCPY))!=crt)||!arena_string(vm,vm->base+spec+2,imports[index],false))) ++index;
            if (index==WIN_IMPORTS||vm->iat[index]) return false;
            vm->iat[index]=vm->base+iat+j*stride;
            if (j==31) return false;
        }
    }
    return false;
}
static bool pe_load(const struct file *f,struct vm *vm) {
    const uint8_t *d=f->data;
    if (f->size<64) return false;
    uint32_t pe=le32(d+60);
    if (!range(pe,24,f->size)||memcmp(d+pe,"PE\0\0",4)) return false;
    vm->windows=true;
    vm->long_mode=le16(d+pe+4)==0x8664;
    if (!vm->long_mode&&le16(d+pe+4)!=0x14c) return false;
    unsigned count=le16(d+pe+6), optsize=le16(d+pe+20), dirs=vm->long_mode?112:96;
    const uint8_t *opt=d+pe+24;
    if (optsize<dirs+16||!range((size_t)pe+24,optsize+(size_t)count*40,f->size)||!count||count>32||
        le16(opt)!=(vm->long_mode?0x20b:0x10b)||le32(opt+dirs-4)<2) return false;
    if (optsize>=dirs+120&&le32(opt+dirs-4)>14&&le32(opt+dirs+112)&&le32(opt+dirs+116)) {
        vm->needs_clr=true;
        return false;
    }
    vm->base=le32(opt+(vm->long_mode?24:28));
    if (vm->long_mode) vm->base|=(uint64_t)le32(opt+28)<<32;
    uint32_t entry=le32(opt+16);
    if (vm->base>(vm->long_mode?UINT64_MAX:UINT32_MAX)-ARENA||entry>=STACK) return false;
    for (unsigned i=0;i<count;++i) {
        const uint8_t *p=opt+optsize+i*40;
        uint32_t va=le32(p+12), len=le32(p+16), off=le32(p+20);
        if (!range(va,len,STACK)||!range(off,len,f->size)) return false;
        memcpy(arena+va,d+off,len);
        if ((le32(p+36)&0x20000000)&&entry>=va&&entry-va<len) {
            vm->code_start=vm->base+va;
            vm->code_end=vm->code_start+len;
        }
    }
    vm->ip=vm->base+entry;
    return vm->code_end && pe_imports(vm,le32(opt+dirs+8),le32(opt+dirs+12));
}
static void put_u32(uint8_t *where,uint32_t value) {
    for (unsigned i=0;i<4;++i) where[i]=(uint8_t)(value>>(8*i));
}
static bool win_argument(struct vm *vm,unsigned index,uint64_t *arg) {
    const unsigned registers[]={CX,DX,8,9};
    if (vm->long_mode&&index<4) { *arg=vm->r[registers[index]]; return true; }
    unsigned stride=vm->long_mode?8:4;
    const uint8_t *p=memory(vm,vm->r[SP]+index*stride,stride);
    if (!p) return false;
    *arg=le32(p);
    if (vm->long_mode) *arg|=(uint64_t)le32(p+4)<<32;
    return true;
}
static void status(uint32_t code) {
    print(tr("Cikis kodu: ","Exit code: ")); number(code); print("\n");
}
enum call_result { CALL_FAIL, CALL_CONTINUE, CALL_EXIT };
static enum call_result windows_call(struct vm *vm,uint64_t address) {
    unsigned fn=0;
    while (fn<WIN_IMPORTS&&(!vm->iat[fn]||address!=vm->iat[fn])) ++fn;
    if (fn==WIN_IMPORTS) return CALL_FAIL;
    if (fn==WIN_ERROR) { vm->r[AX]=vm->last_error; return CALL_CONTINUE; }
    uint64_t first;
    if (!win_argument(vm,0,&first)) return CALL_FAIL;
    if (fn==WIN_EXIT) { status((uint32_t)first); return CALL_EXIT; }
    if (fn==WIN_HANDLE) {
        uint32_t id=(uint32_t)first;
        vm->last_error=(id==(uint32_t)-11||id==(uint32_t)-12)?0:6;
        vm->r[AX]=vm->last_error?UINT64_MAX:(id==(uint32_t)-11?1:2);
        if (!vm->long_mode) vm->r[SP]+=4;
        return CALL_CONTINUE;
    }
    if (fn==WIN_CREATE_DIR||fn==WIN_CREATE_FILE) {
        const char *path=win_string(vm,first,sizeof(vm->output_path));
        bool okay=false;
        if (!vm->long_mode) vm->r[SP]+=fn==WIN_CREATE_DIR?8:0;
        if (fn==WIN_CREATE_DIR) {
            okay=vm->installer&&path&&disk_winapps_save(path,NULL,0,true,false);
            vm->r[AX]=okay;
        } else {
            uint64_t access, mode;
            if (!win_argument(vm,1,&access)||!win_argument(vm,4,&mode)) return CALL_FAIL;
            if (!vm->long_mode) vm->r[SP]+=28;
            okay=vm->installer&&path&&!vm->output_path[0]&&(access&0x40000000u)&&(mode==1||mode==2);
            if (okay) {
                strcopy(vm->output_path,path,sizeof(vm->output_path));
                vm->output_size=0; vm->output_replace=mode==2;
            }
            vm->r[AX]=okay?3:UINT64_MAX;
        }
        vm->last_error=okay?0:5;
        return CALL_CONTINUE;
    }
    if (fn==WIN_CLOSE) {
        bool okay=first==1||first==2;
        if (first==3&&vm->output_path[0]) {
            okay=disk_winapps_save(vm->output_path,output,vm->output_size,false,vm->output_replace);
            if (okay) { print("Winapps: "); print(vm->output_path); print("\n"); }
            vm->output_path[0]=0; vm->output_size=0;
        }
        if (!vm->long_mode) vm->r[SP]+=4;
        vm->r[AX]=okay;
        vm->last_error=okay?0:6;
        return CALL_CONTINUE;
    }
    if (fn==WIN_WRITE) {
        uint64_t buffer, count, written, overlap;
        if (!win_argument(vm,1,&buffer)||!win_argument(vm,2,&count)||
            !win_argument(vm,3,&written)||!win_argument(vm,4,&overlap)) return CALL_FAIL;
        uint32_t len=(uint32_t)count;
        bool disk=first==3&&vm->output_path[0];
        const uint8_t *data=len<=(disk?sizeof(output)-vm->output_size:4096)?memory(vm,buffer,len):NULL;
        uint8_t *result=written?memory(vm,written,4):NULL;
        vm->last_error=(!disk&&first!=1&&first!=2)?6:(!data||overlap||(written&&!result)?87:0);
        vm->r[AX]=vm->last_error==0;
        if (!vm->long_mode) vm->r[SP]+=20;
        if (!vm->last_error) {
            if (disk) {
                memcpy(output+vm->output_size,data,len);
                vm->output_size+=len;
            } else printn(data,len);
        }
        if (result) put_u32(result,vm->last_error?0:len);
        return CALL_CONTINUE;
    }
    if (fn==WIN_MEMCPY||fn==WIN_MEMSET) {
        uint64_t arg,count;
        if (!win_argument(vm,1,&arg)||!win_argument(vm,2,&count)||count>ARENA) return CALL_FAIL;
        uint8_t *dest=memory(vm,first,(size_t)count);
        if (!dest) return CALL_FAIL;
        if (fn==WIN_MEMCPY) {
            const uint8_t *src=memory(vm,arg,(size_t)count);
            if (!src) return CALL_FAIL;
            memmove(dest,src,(size_t)count);
        } else memset(dest,(uint8_t)arg,(size_t)count);
        vm->r[AX]=first;
        return CALL_CONTINUE;
    }
    const char *str=win_string(vm,first,4096);
    if (!str) return CALL_FAIL;
    size_t len=strlen(str);
    if (fn==WIN_PUTS) { printn(str,len); print("\n"); }
    vm->r[AX]=fn==WIN_PUTS?len+1:len;
    return CALL_CONTINUE;
}
static bool interpret(struct vm *vm) {
    uint64_t *r=vm->r;
    r[SP]=vm->base+ARENA-16;
    for (unsigned fuel=0;fuel<10000;++fuel) {
        uint32_t op,arg;
        if (!fetch(vm,1,&op)) break;
        unsigned rex=0;
        if (vm->long_mode&&op>=0x40&&op<=0x4f) {
            rex=op&15;
            if (!fetch(vm,1,&op)) break;
        }
        if (op>=0xb8&&op<=0xbf) {
            if (!fetch(vm,4,&arg)) break;
            uint64_t value=arg;
            if (rex&8) {
                if (!fetch(vm,4,&arg)) break;
                value|=(uint64_t)arg<<32;
            }
            r[op-0xb8+((rex&1)?8:0)]=value;
        } else if (op==0x31||op==0x89||op==0x85) {
            if (!fetch(vm,1,&arg)||arg<0xc0) break;
            unsigned dst=(arg&7)+((rex&1)?8:0), src=((arg>>3)&7)+((rex&4)?8:0);
            uint64_t value=op==0x31?r[dst]^r[src]:r[src];
            if (op==0x85) {
                value=r[dst]&r[src];
                vm->zero=(rex&8?value:(uint32_t)value)==0;
            } else r[dst]=rex&8?value:(uint32_t)value;
        } else if ((op==0x74||op==0x75||op==0xeb)&&!rex) {
            if (!fetch(vm,1,&arg)) break;
            if (op==0xeb||(op==0x74?vm->zero:!vm->zero)) vm->ip+=(int8_t)arg;
        } else if (op==0x8d&&vm->long_mode) {
            if (!fetch(vm,1,&arg)||(arg&0xc7)!=5||(rex&1)) break;
            unsigned dst=((arg>>3)&7)+((rex&4)?8:0);
            if (!fetch(vm,4,&arg)) break;
            uint64_t addr=vm->ip+(int32_t)arg;
            r[dst]=rex&8?addr:(uint32_t)addr;
        } else if (op==0x68||op==0x6a||(op>=0x50&&op<=0x57)) {
            if (vm->long_mode) break;
            if (op>=0x50&&op<=0x57) arg=(uint32_t)r[op-0x50];
            else {
                if (!fetch(vm,op==0x68?4:1,&arg)) break;
                if (op==0x6a) arg=(uint32_t)(int32_t)(int8_t)arg;
            }
            r[SP]-=4;
            uint8_t *p=memory(vm,r[SP],4);
            if (!p) break;
            put_u32(p,arg);
        } else if (op==0xff&&vm->windows) {
            if (rex||!fetch(vm,1,&arg)||arg!=0x15||!fetch(vm,4,&arg)) break;
            uint64_t address=vm->long_mode?vm->ip+(int32_t)arg:arg;
            enum call_result result=windows_call(vm,address);
            if (result==CALL_EXIT) return true;
            if (result==CALL_FAIL) break;
        } else if (op==0x83) {
            if ((rex&7)||!fetch(vm,1,&arg)||(arg!=0xc4&&arg!=0xec)) break;
            uint32_t delta;
            if (!fetch(vm,1,&delta)||delta>127) break;
            uint64_t sp=arg==0xc4?r[SP]+delta:r[SP]-delta;
            r[SP]=rex&8?sp:(uint32_t)sp;
        } else if (!vm->windows && op==(vm->long_mode?0x0f:0xcd)) {
            if (!fetch(vm,1,&arg)||arg!=(vm->long_mode?0x05:0x80)) break;
            if (r[AX]==(vm->long_mode?60:1)) { status(r[vm->long_mode?DI:BX]); return true; }
            if (r[AX]!=(vm->long_mode?1:4)) { r[AX]=(uint32_t)-38; continue; }
            uint64_t fd=r[vm->long_mode?DI:BX], ptr=r[vm->long_mode?SI:CX], len=r[DX];
            if (len>4096||(fd!=1&&fd!=2)) break;
            const uint8_t *p=memory(vm,ptr,len);
            if (!p) break;
            printn(p,len);
            r[AX]=len;
        } else if (op!=0x90) break;
    }
    return false;
}
void execute(const struct file *file) {
    if (!file) { print(tr("Program bulunamadi.\n","Program not found.\n")); return; }
    memset(arena,0,sizeof(arena));
    struct vm vm={0};
    if (strlen(file->name)==9) {
        char name[10];
        for (unsigned i=0;i<9;++i) {
            char c=file->name[i];
            name[i]=c>='A'&&c<='Z'?(char)(c+32):c;
        }
        name[9]=0;
        vm.installer=eq(name,"setup.exe");
    }
    bool valid=false;
    if (file->size>=16&&!memcmp(file->data,"\x7f" "ELF",4)) valid=elf_load(file,&vm);
    else if (file->size>=2&&!memcmp(file->data,"MZ",2)) valid=pe_load(file,&vm);
    if (vm.needs_clr) print(tr("Bu uygulama .NET Framework veya .NET çalışma zamanı gerektirir.\n",
                              "This application requires a .NET runtime.\n"));
    else if (vm.needs_msvc) print(tr("Bu uygulama Visual C++ Redistributable gerektirir.\n",
                                    "This application requires the Visual C++ Redistributable.\n"));
    else if (!valid) print(tr("Desteklenmeyen veya gecersiz ELF/PE.\n","Unsupported or invalid ELF/PE file.\n"));
    else if (!interpret(&vm)) print(tr("Program durdu: komut veya bellek erisimi desteklenmiyor.\n","Program stopped: unsupported instruction or memory access.\n"));
}

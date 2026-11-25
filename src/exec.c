/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"

/* The guest instruction pointer and every guest pointer are offsets into this arena. */
#define ARENA (1024*1024)
#define STACK (ARENA-65536)
static uint8_t arena[ARENA];

enum { AX,CX,DX,BX,SP,BP,SI,DI };
struct vm {
    uint32_t base, ip, code_start, code_end, r[8];
    bool long_mode, windows;
    uint32_t puts_iat, exit_iat;
};
static bool range(size_t start,size_t length,size_t maximum) {
    return start<=maximum && length<=maximum-start;
}
static uint8_t *memory(struct vm *vm,uint32_t addr,size_t length) {
    if (addr<vm->base||!range(addr-vm->base,length,ARENA)) return NULL;
    return arena+addr-vm->base;
}
static bool fetch(struct vm *vm,unsigned len,uint32_t *out) {
    if (vm->ip<vm->code_start||vm->ip>vm->code_end||len>vm->code_end-vm->ip) return false;
    const uint8_t *p=memory(vm,vm->ip,len);
    if (!p) return false;
    *out=len==1?*p:le32(p);
    vm->ip+=len;
    return true;
}
static bool arena_string(struct vm *vm,uint32_t addr,const char *text) {
    uint8_t *p=memory(vm,addr,strlen(text)+1);
    return p && !memcmp(p,text,strlen(text)+1);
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
static bool pe_imports(struct vm *vm,uint32_t rva,uint32_t size) {
    if (!range(rva,size,STACK)) return false;
    unsigned stride=vm->long_mode?8:4;
    for (uint32_t i=0;i+20<=size;i+=20) {
        uint8_t *p=arena+rva+i;
        uint32_t module=le32(p+12), iat=le32(p+16), lookup=le32(p);
        if (!iat&&!module&&!lookup) return vm->exit_iat!=0;
        if (!lookup) lookup=iat;
        bool crt=module<STACK && arena_string(vm,vm->base+module,"msvcrt.dll");
        bool kernel=module<STACK && arena_string(vm,vm->base+module,"kernel32.dll");
        if (!crt&&!kernel) return false;
        for (unsigned j=0;j<32;++j) {
            if (!range(lookup,(j+1)*stride,STACK)||!range(iat,(j+1)*stride,STACK)) return false;
            const uint8_t *thunk=arena+lookup+j*stride;
            uint32_t spec=le32(thunk);
            if (vm->long_mode&&le32(thunk+4)) return false;
            if (!spec) break;
            if (!range(spec,3,STACK)) return false;
            if (crt && arena_string(vm,vm->base+spec+2,"puts")) vm->puts_iat=vm->base+iat+j*stride;
            else if (kernel && arena_string(vm,vm->base+spec+2,"ExitProcess")) vm->exit_iat=vm->base+iat+j*stride;
            else return false;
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
    if (vm->long_mode&&le32(opt+28)) return false;
    vm->base=le32(opt+(vm->long_mode?24:28));
    uint32_t entry=le32(opt+16);
    if (vm->base>UINT32_MAX-ARENA||entry>=STACK) return false;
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
static bool stack_value(struct vm *vm,uint32_t *value) {
    uint8_t *p=memory(vm,vm->r[SP],4);
    if (!p) return false;
    *value=le32(p);
    return true;
}
static void status(uint32_t code) {
    print("Cikis kodu: "); number(code); print("\n");
}
static bool interpret(struct vm *vm) {
    uint32_t *r=vm->r;
    r[SP]=vm->base+ARENA-16;
    for (unsigned fuel=0;fuel<10000;++fuel) {
        uint32_t op,arg;
        if (!fetch(vm,1,&op)) break;
        if (op>=0xb8&&op<=0xbf) {
            if (!fetch(vm,4,&r[op-0xb8])) break;
        } else if (op==0x31) {
            if (!fetch(vm,1,&arg)||arg<0xc0) break;
            r[arg&7]^=r[(arg>>3)&7];
        } else if (op==0x68||op==0x6a) {
            if (vm->long_mode||!fetch(vm,op==0x68?4:1,&arg)) break;
            if (op==0x6a) arg=(uint32_t)(int32_t)(int8_t)arg;
            r[SP]-=4;
            uint8_t *p=memory(vm,r[SP],4);
            if (!p) break;
            for (unsigned i=0;i<4;++i) p[i]=(uint8_t)(arg>>(i*8));
        } else if (op==0xff && vm->windows) {
            if (!fetch(vm,1,&arg)||arg!=0x15||!fetch(vm,4,&arg)) break;
            if (vm->long_mode) arg+=vm->ip;
            uint32_t param;
            if (vm->long_mode) param=r[CX];
            else if (!stack_value(vm,&param)) break;
            if (arg==vm->exit_iat) { status(param); return true; }
            if (arg!=vm->puts_iat||!vm->puts_iat) break;
            uint8_t *str=memory(vm,param,1);
            if (!str) break;
            size_t len=0, max=(size_t)(arena+ARENA-str);
            if (max>4096) max=4096;
            while (len<max&&str[len]) ++len;
            if (len==max) break;
            printn(str,len); print("\n"); r[AX]=(uint32_t)len+1;
        } else if (op==0x83 || (vm->long_mode&&op==0x48)) {
            if (op==0x48&&(!fetch(vm,1,&op)||op!=0x83)) break;
            if (!fetch(vm,1,&arg)||(arg!=0xc4&&arg!=0xec)) break;
            uint32_t delta;
            if (!fetch(vm,1,&delta)||delta>127) break;
            if (arg==0xc4) r[SP]+=delta; else r[SP]-=delta;
        } else if (!vm->windows && op==(vm->long_mode?0x0f:0xcd)) {
            if (!fetch(vm,1,&arg)||arg!=(vm->long_mode?0x05:0x80)) break;
            if (r[AX]==(vm->long_mode?60:1)) { status(r[vm->long_mode?DI:BX]); return true; }
            if (r[AX]!=(vm->long_mode?1:4)) { r[AX]=(uint32_t)-38; continue; }
            uint32_t fd=r[vm->long_mode?DI:BX], ptr=r[vm->long_mode?SI:CX], len=r[DX];
            const uint8_t *p=memory(vm,ptr,len);
            if (!p||len>4096||(fd!=1&&fd!=2)) break;
            printn(p,len);
            r[AX]=len;
        } else if (op!=0x90) break;
    }
    return false;
}
void execute(const struct file *file) {
    if (!file) { print("Program bulunamadi.\n"); return; }
    memset(arena,0,sizeof(arena));
    struct vm vm={0};
    bool valid=false;
    if (file->size>=16&&!memcmp(file->data,"\x7f" "ELF",4)) valid=elf_load(file,&vm);
    else if (file->size>=2&&!memcmp(file->data,"MZ",2)) valid=pe_load(file,&vm);
    if (!valid) print("Desteklenmeyen veya gecersiz ELF/PE.\n");
    else if (!interpret(&vm)) print("Program durdu: komut veya bellek erisimi desteklenmiyor.\n");
}

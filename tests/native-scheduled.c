/* SPDX-License-Identifier: GPL-2.0-only */
/* Standalone scheduled trusted Debian dynamic echo experiment. No production ABI. */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <cpuid.h>
#define P 4096u
#define MASK UINT64_C(0x000ffffffffff000)
#define NX (UINT64_C(1)<<63)
#define ELF_MIN UINT64_C(0x400000)
#define ELF_MAX UINT64_C(0x600000)
#define HEAP_MAX UINT64_C(0xa00000)
#define INTERP_MIN UINT64_C(0x18000000)
#define INTERP_MAX UINT64_C(0x18200000)
#define MMAP_MIN UINT64_C(0x10000000)
#define MMAP_MAX UINT64_C(0x11000000)
#define STACK_MIN UINT64_C(0x70000000)
#define STACK_MAX UINT64_C(0x70010000)
#define U 4u
#define W 2u
#define PRESENT 1u
struct irq_frame {uint64_t r15,r14,r13,r12,r11,r10,r9,r8,rdi,rsi,rbp,rdx,rcx,rbx,rax,ip,cs,flags,sp,ss;};
struct process_state {
    uint64_t m_tables[16][512] __attribute__((aligned(P)));
    uint64_t m_root[512] __attribute__((aligned(P)));
    uint64_t m_pdpt[512] __attribute__((aligned(P)));
    uint64_t m_pd[2][512] __attribute__((aligned(P)));
    unsigned m_pages,m_table_count,m_phnum;
    uint64_t m_entry,m_phdr,m_heap_base,m_heap_end,m_mmap_next,m_tid_address,m_robust_address,m_interp_entry,m_interp_base;
    struct {bool used;unsigned file;uint64_t offset;} m_fdtable[16];
    bool m_stdio_open[3],dead;
    unsigned m_descriptor_flags[19],m_file_flags[19];
    uint8_t m_process_name[16];
    struct irq_frame frame;
    uint8_t fx[512] __attribute__((aligned(16)));
    uint64_t fs;
    uintptr_t tls_physical;
    unsigned ticks,syscalls,stdout_len;
    uint8_t stdout_bytes[64];
};
static struct process_state contexts[2];
static uint8_t pools[2][12*1024*1024] __attribute__((section(".native_user_pool"),aligned(P)));
static unsigned current,total_ticks;
static uint64_t supervisor_cr3,supervisor_fs;
static bool active;
struct fixture_file {const uint8_t *data;size_t n;};
static struct fixture_file modules[3];
#define pool pools[current]
#define pages (contexts[current].m_pages)
#define tables (contexts[current].m_tables)
#define table_count (contexts[current].m_table_count)
#define root (contexts[current].m_root)
#define pdpt (contexts[current].m_pdpt)
#define pd (contexts[current].m_pd)
#define entry (contexts[current].m_entry)
#define phdr (contexts[current].m_phdr)
#define heap_base (contexts[current].m_heap_base)
#define heap_end (contexts[current].m_heap_end)
#define mmap_next (contexts[current].m_mmap_next)
#define tid_address (contexts[current].m_tid_address)
#define robust_address (contexts[current].m_robust_address)
#define phnum (contexts[current].m_phnum)
#define fdtable (contexts[current].m_fdtable)
#define interp_entry (contexts[current].m_interp_entry)
#define interp_base (contexts[current].m_interp_base)
#define stdio_open (contexts[current].m_stdio_open)
#define descriptor_flags (contexts[current].m_descriptor_flags)
#define file_flags (contexts[current].m_file_flags)
#define process_name (contexts[current].m_process_name)
static uint8_t ex_stack[32768] __attribute__((aligned(16)));
struct __attribute__((packed)) tss64 { uint32_t reserved0;uint64_t rsp[3];uint64_t reserved1,ist[7],reserved2;uint16_t reserved3,iomap; };
static struct tss64 tss;
static uint64_t gdt[7] __attribute__((aligned(16)));
struct __attribute__((packed)) table_ptr {uint16_t limit;uint64_t address;};
struct __attribute__((packed)) idt_gate {uint16_t low,selector;uint8_t ist,type;uint16_t mid;uint32_t high,zero;};
static struct idt_gate idt[256] __attribute__((aligned(16)));
struct fault_frame {uint64_t error,ip,cs,flags,sp,ss;};
extern _Noreturn void native_sched_enter(struct irq_frame *);
extern void ring3_syscall(void),ring3_page_fault(void),native_sched_irq(void);
static inline void outb(uint16_t p,uint8_t v){__asm__ volatile("outb %0,%1"::"a"(v),"Nd"(p));}
static inline uint8_t inb(uint16_t p){uint8_t v;__asm__ volatile("inb %1,%0":"=a"(v):"Nd"(p));return v;}
static void put(char c){while(!(inb(0x3fd)&0x20)){}outb(0x3f8,(uint8_t)c);}
static void str(const char*s){while(*s)put(*s++);}
static void hex(uint64_t n){for(int i=15;i>=0;i--)put("0123456789abcdef"[(n>>(i*4))&15]);}
static _Noreturn void stop(unsigned status){outb(0xf4,(uint8_t)status);for(;;)__asm__ volatile("cli; hlt");}
static _Noreturn void fail(const char*s){str("NATIVE_SCHEDULED_FAIL ");str(s);put('\n');stop(0x11);}
static uint64_t rdmsr(uint32_t m){uint32_t lo,hi;__asm__ volatile("rdmsr":"=a"(lo),"=d"(hi):"c"(m));return ((uint64_t)hi<<32)|lo;}
static void wrmsr(uint32_t m,uint64_t v){__asm__ volatile("wrmsr"::"c"(m),"a"((uint32_t)v),"d"((uint32_t)(v>>32)));}
static uint16_t le16(const uint8_t*p){return (uint16_t)p[0]|(uint16_t)p[1]<<8;}
static uint32_t le32(const uint8_t*p){return (uint32_t)le16(p)|(uint32_t)le16(p+2)<<16;}
static uint64_t le64(const uint8_t*p){return (uint64_t)le32(p)|(uint64_t)le32(p+4)<<32;}
static void put64(uint8_t*p,uint64_t n){for(unsigned i=0;i<8;i++)p[i]=(uint8_t)(n>>(8*i));}
static void zero(void*p,size_t n){uint8_t*b=p;while(n--)*b++=0;}
static bool allowed(uint64_t va){return (va>=ELF_MIN&&va<HEAP_MAX)||(va>=INTERP_MIN&&va<INTERP_MAX)||(va>=MMAP_MIN&&va<MMAP_MAX)||(va>=STACK_MIN&&va<STACK_MAX);}
static uint64_t *pte(uint64_t va,bool create){
    if(!allowed(va))return NULL;
    unsigned a=(unsigned)(va>>30),b=(unsigned)(va>>21)&511,c=(unsigned)(va>>12)&511;
    if(a>1)return NULL;
    if(!(pd[a][b]&U)){
        if(!create||table_count==16)return NULL;
        uint64_t *t=tables[table_count++];
        zero(t,P);pd[a][b]=(uintptr_t)t|7;
    }
    uint64_t *table=(void *)(uintptr_t)(pd[a][b]&MASK);
    return &table[c];
}
static bool map_page_replace(uint64_t va,unsigned prot,bool replace){
    if((prot&6)==6||va%P)return false;
    uint64_t *p=pte(va,true);if(!p||(*p&&!replace)||pages>=sizeof(pool)/P)return false;
    uint8_t *b=pool+pages++*P;zero(b,P);
    *p=(uintptr_t)b|PRESENT|(prot?U:0)|(prot&2?W:0)|(prot&4?0:NX);
    __asm__ volatile("invlpg (%0)"::"r"(va):"memory");
    return true;
}
static bool map_page(uint64_t va,unsigned prot){return map_page_replace(va,prot,false);}
static uint8_t *user_ptr(uint64_t va,bool write){
    uint64_t *p=pte(va,false);
    if(!p||!(*p&PRESENT)||!(*p&U)||(write&&!(*p&W)))return NULL;
    return (uint8_t *)(uintptr_t)((*p&MASK)+(va&(P-1)));
}
static bool copyout(uint64_t va,const void *in,size_t n){
    const uint8_t *s=in;if(n>UINT64_MAX-va)return false;
    for(size_t i=0;i<n;i++){uint8_t *d=user_ptr(va+i,true);if(!d)return false;*d=s[i];}
    return true;
}
static bool copyin(void *out,uint64_t va,size_t n){
    uint8_t *d=out;if(n>UINT64_MAX-va)return false;
    for(size_t i=0;i<n;i++){uint8_t *s=user_ptr(va+i,false);if(!s)return false;d[i]=*s;}
    return true;
}
/* Loader may populate its own user pages through the supervisor alias.
   Ring3 never receives access to that alias. */
static bool load_copy(uint64_t va,const uint8_t *s,size_t n){
    if(n>UINT64_MAX-va)return false;
    for(size_t i=0;i<n;i++){
        uint64_t *p=pte(va+i,false);
        if(!p||!(*p&PRESENT))return false;
        uint8_t *d=(uint8_t *)(uintptr_t)((*p&MASK)+((va+i)&(P-1)));
        *d=s[i];
    }
    return true;
}
static bool mapped_range(uint64_t va,size_t n,bool write){
    if(n==0)return true;
    if(n>UINT64_MAX-va)return false;
    uint64_t end=va+n;
    for(uint64_t at=va;at<end;){if(!user_ptr(at,write))return false;uint64_t next=(at&~(uint64_t)(P-1))+P;at=next<end?next:end;}
    return true;
}
static uint64_t current_cr3(void){uint64_t x;__asm__ volatile("mov %%cr3,%0":"=r"(x));return x;}
static void bytes(void *dst,const void *src,size_t n){uint8_t*d=dst;const uint8_t*s=src;while(n--)*d++=*s++;}
static void fxsave(struct process_state *c){__asm__ volatile("fxsave64 %0":"=m"(c->fx)::"memory");}
static void fxrestore(struct process_state *c){__asm__ volatile("fxrstor64 %0"::"m"(c->fx):"memory");}
static void switch_context(unsigned i){
    current=i;
    __asm__ volatile("mov %0,%%cr3"::"r"((uint64_t)(uintptr_t)root):"memory");
    if(current_cr3()!=(uintptr_t)root)fail("wrong process CR3");
    wrmsr(0xc0000100,contexts[i].fs);fxrestore(&contexts[i]);
}
static const char *expected_output(unsigned i){return i?"BASICOS_NATIVE_DYNAMIC_TASK_2_OK":"BASICOS_NATIVE_DYNAMIC_TASK_1_OK";}
static _Noreturn void native_finish(long result){
    if(!active||contexts[current].dead||result)fail("native exit status");
    struct process_state *p=&contexts[current];
    const char *expected=expected_output(current);unsigned n=0;while(expected[n])++n;
    if(p->stdout_len!=n+1||p->stdout_bytes[n]!='\n')fail("stdout length");
    for(unsigned i=0;i<n;i++)if(p->stdout_bytes[i]!=(uint8_t)expected[i])fail("stdout identity");
    p->fs=rdmsr(0xc0000100);p->tls_physical=(uintptr_t)user_ptr(p->fs,false);p->dead=true;
    str("NATIVE_SCHEDULED_TASK_EXIT ");hex(current+1);str(" TICKS ");hex(p->ticks);str(" SYSCALLS ");hex(p->syscalls);put('\n');
    if(!contexts[0].dead||!contexts[1].dead){
        switch_context(current^1u);native_sched_enter(&contexts[current].frame);
    }
    if(!contexts[0].ticks||!contexts[1].ticks||!contexts[0].syscalls||!contexts[1].syscalls||
       contexts[0].m_root[0]==contexts[1].m_root[0]||!contexts[0].tls_physical||!contexts[1].tls_physical||
       contexts[0].tls_physical==contexts[1].tls_physical)fail("no isolated preemption/TLS");
    active=false;outb(0x21,0xff);
    __asm__ volatile("mov %0,%%cr3"::"r"(supervisor_cr3):"memory");wrmsr(0xc0000100,supervisor_fs);
    str("NATIVE_SCHEDULED_BOTH_REAL_DYNAMIC_ELFS_OK\n");stop(0x10);
}
void native_sched_tick(struct irq_frame *f){
    if(!active||contexts[current].dead||(f->cs&3)!=3||current_cr3()!=(uintptr_t)root)fail("timer context");
    struct process_state *old=&contexts[current];
    bytes(&old->frame,f,sizeof(*f));fxsave(old);old->fs=rdmsr(0xc0000100);
    ++old->ticks;if(++total_ticks>100000)fail("native timer timeout");
    outb(0x20,0x20);
    if(!contexts[current^1u].dead)switch_context(current^1u);
    bytes(f,&contexts[current].frame,sizeof(*f));
}
static void install_page_root(void){
    uint64_t cr3;__asm__ volatile("mov %%cr3,%0":"=r"(cr3));
    uint64_t *o=(void *)(uintptr_t)(cr3&MASK),*op=(void *)(uintptr_t)(o[0]&MASK);
    for(unsigned i=0;i<512;i++){root[i]=o[i];pdpt[i]=op[i];}
    root[0]=(uintptr_t)pdpt|7;
    for(unsigned a=0;a<2;a++){
        uint64_t *old=(void *)(uintptr_t)(op[a]&MASK);
        for(unsigned j=0;j<512;j++)pd[a][j]=old[j];
        pdpt[a]=(uintptr_t)pd[a]|7;
    }
    __asm__ volatile("mov %0,%%cr3"::"r"((uint64_t)(uintptr_t)root):"memory");
}
static void install_tables(void){
    gdt[1]=UINT64_C(0x00af9a000000ffff);gdt[2]=UINT64_C(0x00cf92000000ffff);
    gdt[3]=UINT64_C(0x00cff2000000ffff);gdt[4]=UINT64_C(0x00affa000000ffff);
    uint64_t b=(uintptr_t)&tss,l=sizeof(tss)-1;
    gdt[5]=(l&0xffff)|((b&0xffffff)<<16)|(UINT64_C(0x89)<<40)|((l&0xf0000)<<32)|((b&0xff000000)<<32);gdt[6]=b>>32;
    tss.rsp[0]=(uintptr_t)(ex_stack+sizeof(ex_stack));tss.iomap=sizeof(tss);
    struct table_ptr gd={sizeof(gdt)-1,(uintptr_t)gdt};__asm__ volatile("lgdt %0; mov $0x28,%%ax; ltr %%ax"::"m"(gd):"rax","memory");
    uint64_t h=(uintptr_t)ring3_page_fault;
    idt[14]=(struct idt_gate){(uint16_t)h,8,0,0x8e,(uint16_t)(h>>16),(uint32_t)(h>>32),0};
    h=(uintptr_t)native_sched_irq;
    idt[32]=(struct idt_gate){(uint16_t)h,8,0,0x8e,(uint16_t)(h>>16),(uint32_t)(h>>32),0};
    struct table_ptr id={sizeof(idt)-1,(uintptr_t)idt};__asm__ volatile("lidt %0"::"m"(id):"memory");
}
static void load_modules(uintptr_t mb){
    const uint8_t*m=(const uint8_t*)mb;uint32_t total=le32(m);unsigned count=0;
    if(total<16||total>1024*1024)fail("multiboot size");
    for(uint32_t o=8;o+8<=total;){
        unsigned t=le32(m+o),n=le32(m+o+4);if(n<8||n>total-o)fail("tag");if(!t)break;
        if(t==3){
            if(n<16||count==3)fail("module count");
            uint32_t lo=le32(m+o+8),hi=le32(m+o+12);
            if(hi<=lo||hi-lo>8*1024*1024)fail("module bounds");
            modules[count++]=(struct fixture_file){(const uint8_t*)(uintptr_t)lo,hi-lo};
        }
        uint32_t step=(n+7)&~7u;if(step>total-o)break;o+=step;
    }
    if(count!=3)fail("module missing");
}
static uint64_t load_elf(const uint8_t *e,size_t n,uint64_t bias,uint64_t limit,bool main){
    if(n<64||le32(e)!=0x464c457f||e[4]!=2||e[5]!=1||e[6]!=1||le16(e+16)!=3||le16(e+18)!=62||le32(e+20)!=1||le16(e+52)!=64||le16(e+54)!=56)fail("ELF header");
    uint64_t off=le64(e+32);unsigned count=le16(e+56);uint64_t ep=le64(e+24);
    if(ep>limit-bias||!count||count>32||off<64||off>n||count>(n-off)/56)fail("phdr bounds");
    ep+=bias;
    bool entry_ok=false,interpreter_seen=false;
    if(main){phnum=count;entry=ep;}
    for(unsigned i=0;i<count;i++){
        const uint8_t*p=e+off+i*56;unsigned type=le32(p),flags=le32(p+4);
        uint64_t foff=le64(p+8),va=le64(p+16),files=le64(p+32),mem=le64(p+40);
        if(type==3){
            const char path[]="/lib64/ld-linux-x86-64.so.2";
            if(!main||interpreter_seen||files!=sizeof path||foff>n||files>n-foff)fail("interpreter path");
            for(unsigned j=0;j<sizeof path;j++)if(e[foff+j]!=(uint8_t)path[j])fail("interpreter path");
            interpreter_seen=true;continue;
        }
        if(type!=1)continue;
        if(va>=limit-bias)fail("ELF VA");
        va+=bias;
        if(!(flags&4)||(flags&~7u)||(flags&3)==3||!mem||files>mem||foff>n||files>n-foff||mem>limit-va||(foff&4095)!=(va&4095))fail("ELF permissions/bounds");
        unsigned prot=1|(flags&2?2:0)|(flags&1?4:0);
        for(uint64_t a=va&~(uint64_t)(P-1);a<va+mem;a+=P)if(!map_page(a,prot))fail("overlap/page");
        if(!load_copy(va,e+foff,(size_t)files))fail("copy");
        if((flags&1)&&ep>=va&&ep-va<files)entry_ok=true;
        if(main&&off>=foff&&off-foff<=files&&count*56<=files-(off-foff))phdr=va+off-foff;
        if(main&&va+mem>heap_base)heap_base=va+mem;
    }
    if(!entry_ok||(main&&(!phdr||!interpreter_seen)))fail("entry/phdr");
    if(main){heap_base=(heap_base+P-1)&~(uint64_t)(P-1);heap_end=heap_base;}
    return ep;
}
static bool random64(uint64_t *v){
    unsigned a,b,c,d;if(!__get_cpuid(1,&a,&b,&c,&d)||!(c&(1u<<30)))return false;
    for(unsigned i=0;i<16;i++){uint8_t ok;__asm__ volatile("rdrand %0; setc %1":"=r"(*v),"=qm"(ok)::"cc");if(ok)return true;}return false;
}
static uint64_t stack_string(uint64_t *sp,const char*s){size_t n=1;while(s[n-1])n++;*sp-=n;if(!copyout(*sp,s,n))fail("stack string");return *sp;}
static uint64_t init_stack(void){
    for(uint64_t va=STACK_MIN;va<STACK_MAX;va+=P)if(!map_page(va,3))fail("stack map");
    uint64_t sp=STACK_MAX;
    uint64_t arg2=stack_string(&sp,expected_output(current)),arg1=stack_string(&sp,"/usr/bin/echo"),env=stack_string(&sp,"PATH=/usr/bin"),locale=stack_string(&sp,"LANG=C");
    uint64_t rand[2];if(!random64(&rand[0])||!random64(&rand[1]))fail("rng");
    sp=(sp-16)&~UINT64_C(15);if(!copyout(sp,rand,16))fail("random stack");uint64_t at_random=sp;
    uint64_t v[]={2,arg1,arg2,0,env,locale,0,3,phdr,4,56,5,phnum,6,P,7,interp_base,9,entry,11,1000,12,1000,13,1000,14,1000,23,0,25,at_random,31,arg1,0,0};
    sp=(sp-sizeof(v))&~UINT64_C(15);if(!copyout(sp,v,sizeof(v)))fail("auxv");return sp;
}
static long console_write(uint64_t fd,uint64_t p,uint64_t n){
    if((fd!=1&&fd!=2)||!stdio_open[fd])return -9;
    if(n>65536||!mapped_range(p,(size_t)n,false))return -14;
    if(fd==1){
        struct process_state *t=&contexts[current];
        if(n>sizeof(t->stdout_bytes)-t->stdout_len)return -7;
        for(uint64_t i=0;i<n;i++)t->stdout_bytes[t->stdout_len++]=*user_ptr(p+i,false);
    }
    for(uint64_t i=0;i<n;i++)put((char)*user_ptr(p+i,false));
    return (long)n;
}
static bool user_eq(uint64_t p,const char*s){if(p>UINT64_MAX-128)return false;for(unsigned i=0;i<128;i++){uint8_t b;if(!copyin(&b,p+i,1)||b!=(uint8_t)s[i])return false;if(!b)return true;}return false;}
static int file_for_path(uint64_t p){
    if(user_eq(p,"/lib/x86_64-linux-gnu/libc.so.6")||user_eq(p,"/usr/lib/x86_64-linux-gnu/libc.so.6")||user_eq(p,"/lib64/libc.so.6")||user_eq(p,"/lib/libc.so.6"))return 2;
    if(user_eq(p,"/lib64/ld-linux-x86-64.so.2")||user_eq(p,"/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2"))return 1;
    if(user_eq(p,"/usr/bin/echo"))return 0;
    return -1;
}
static int fd_file(uint64_t fd){return fd>=3&&fd<19&&fdtable[fd-3].used?(int)fdtable[fd-3].file:-1;}
static long open_file(uint64_t path,uint64_t flags){
    if((flags&3)||(flags&~UINT64_C(0x88000)))return -13;
    int file=file_for_path(path);if(file<0)return -2;
    for(unsigned i=0;i<16;i++)if(!fdtable[i].used){fdtable[i].used=true;fdtable[i].file=(unsigned)file;fdtable[i].offset=0;descriptor_flags[i+3]=(flags&0x80000)?1:0;file_flags[i+3]=0;return i+3;}
    return -24;
}
static long file_read(uint64_t fd,uint64_t dst,uint64_t n,uint64_t off,bool advance){
    int f=fd_file(fd);if(f<0)return -9;if(off>=modules[f].n)return 0;
    if(n>modules[f].n-off)n=modules[f].n-off;
    if(!mapped_range(dst,(size_t)n,true)||!copyout(dst,modules[f].data+off,(size_t)n))return -14;
    if(advance)fdtable[fd-3].offset=off+n;
    return (long)n;
}
static long stat_file(int f,uint64_t p){
    uint8_t b[144];zero(b,sizeof b);put64(b+8,(uint64_t)(f+10));put64(b+16,1);
    b[24]=0xa4;b[25]=0x81;put64(b+48,modules[f].n);put64(b+56,4096);put64(b+64,(modules[f].n+511)/512);
    return copyout(p,b,sizeof b)?0:-14;
}
static long guest_stat(uint64_t fd,uint64_t p){
    int f=fd_file(fd);if(f>=0)return stat_file(f,p);
    if(fd>2||!stdio_open[fd])return -9;
    uint8_t b[144];zero(b,sizeof b);
    put64(b+8,1);put64(b+16,1);b[24]=0x80;b[25]=0x21;put64(b+40,0x440);put64(b+56,4096);
    return copyout(p,b,sizeof b)?0:-14;
}
long linux_dispatch(uint64_t nr,uint64_t a,uint64_t b,uint64_t c,uint64_t d,uint64_t e,uint64_t f){
    (void)f;long result=-38;
    uint64_t flags;__asm__ volatile("pushfq;popq %0":"=r"(flags));
    if(!active||contexts[current].dead||(flags&0x200)||current_cr3()!=(uintptr_t)root)fail("syscall context");
    ++contexts[current].syscalls;
    switch(nr){
    case 1:return console_write(a,b,c);
    case 20:{if(c>64||b>UINT64_MAX-c*16)return -22;long total=0;for(uint64_t i=0;i<c;i++){uint64_t vec[2];if(!copyin(vec,b+i*16,16))return -14;long k=console_write(a,vec[0],vec[1]);if(k<0)return k;total+=k;}return total;}
    case 60:case 231:native_finish((long)a);
    case 12:{
        if(!a||a<heap_base||a>HEAP_MAX)return (long)heap_end;
        uint64_t old=(heap_end+P-1)&~(uint64_t)(P-1),end=(a+P-1)&~(uint64_t)(P-1);
        for(uint64_t va=old;va<end;va+=P)if(!map_page(va,3))return (long)heap_end;
        /* Test heap only grows; a shrink returns the unchanged break. */
        if(a>=heap_end)heap_end=a;
        return (long)heap_end;}
    case 9:{
        bool fixed=(d&0x10)!=0,anon=(d&0x20)!=0;int file=anon?-1:fd_file(e);
        if(!b||b>MMAP_MAX-MMAP_MIN||(c&~UINT64_C(7))||(c&6)==6||
           !(d&2)||(d&~UINT64_C(0x4832))||(!anon&&file<0)||(anon&&(int32_t)e!=-1)||(f&4095))return -22;
        uint64_t size=(b+P-1)&~(uint64_t)(P-1),start=fixed?a:mmap_next;
        if((start&(P-1))||start<MMAP_MIN||start>MMAP_MAX||size>MMAP_MAX-start)return -12;
        if(file>=0&&f>modules[file].n)return -22;
        for(uint64_t x=start;x<start+size;x+=P)
            if(!map_page_replace(x,(unsigned)c,fixed))return -12;
        if(file>=0){
            uint64_t available=modules[file].n-f;if(available>b)available=b;
            if(!load_copy(start,modules[file].data+f,(size_t)available))return -14;
        }
        if(!fixed)mmap_next=start+size;
        return (long)start;}
    case 11:{
        if((a&(P-1))||!b||a<MMAP_MIN||a>=MMAP_MAX||b>MMAP_MAX-a)return -22;
        for(uint64_t x=a;x<a+b;x+=P){uint64_t*p=pte(x,false);if(p)*p=0;__asm__ volatile("invlpg (%0)"::"r"(x):"memory");}return 0;}
    case 2:return open_file(a,b);
    case 257:if((int32_t)a!=-100)return -9;return open_file(b,c);
    case 0:{int file=fd_file(a);if(file<0)return -9;return file_read(a,b,c,fdtable[a-3].offset,true);}
    case 17:return file_read(a,b,c,d,false);
    case 3:
        if(a<3){if(!stdio_open[a])return -9;stdio_open[a]=false;return 0;}
        if(fd_file(a)<0)return -9;
        fdtable[a-3].used=false;return 0;
    case 72:
        if(a>=19||(a<3?!stdio_open[a]:fd_file(a)<0))return -9;
        if(b==1)return descriptor_flags[a];
        if(b==2){if(c&~UINT64_C(1))return -22;descriptor_flags[a]=(unsigned)c;return 0;}
        if(b==3)return file_flags[a];
        if(b==4){
            /* Append has no further effect on the serial console; the
             * fixture does not advertise arbitrary mutable file status. */
            if(c&~UINT64_C(0x403))return -22;
            file_flags[a]=(file_flags[a]&3)|(unsigned)(c&0x400);return 0;
        }
        return -38;
    case 8:{int file=fd_file(a);if(file<0)return -9;uint64_t base=c==0?0:c==1?fdtable[a-3].offset:c==2?modules[file].n:UINT64_MAX;if(base==UINT64_MAX)return -22;
        int64_t delta=(int64_t)b;if(delta<0&&(uint64_t)(-(delta+1))+1>base)return -22;
        if(delta>=0&&(uint64_t)delta>UINT64_MAX-base)return -22;
        uint64_t pos=base+b;fdtable[a-3].offset=pos;return (long)pos;}
    case 21:return file_for_path(a)>=0?0:-2;
    case 10:{
        if((a&(P-1))||!b||b>UINT64_MAX-a||(c&~7u)||(c&6)==6)return -22;
        uint64_t end=a+b;
        for(uint64_t x=a;x<end;x+=P){uint64_t*p=pte(x,false);if(!p||!(*p&PRESENT))return -12;}
        for(uint64_t x=a;x<end;x+=P){uint64_t*p=pte(x,false);if(!c)*p=(*p&MASK)|PRESENT|NX;else*p=(*p&MASK)|PRESENT|U|(c&2?W:0)|(c&4?0:NX);__asm__ volatile("invlpg (%0)"::"r"(x):"memory");}
        return 0;}
    case 157:
        if(a==16)return copyout(b,process_name,sizeof(process_name))?0:-14;
        if(a==15){
            uint8_t name[16]={0};
            for(unsigned i=0;i<15;i++){if(!copyin(&name[i],b+i,1))return -14;if(!name[i])break;}
            for(unsigned i=0;i<16;i++)process_name[i]=name[i];
            return 0;
        }
        return -38;
    case 158:if(a==0x1002&&user_ptr(b,false)){wrmsr(0xc0000100,b);return 0;}return -22;
    case 218:if(a&&!mapped_range(a,4,true))return -14;tid_address=a;return (long)(1001+current);
    case 273:if(b!=24||!mapped_range(a,24,false))return -22;robust_address=a;return 0;
    case 334:return -38; /* rseq unsupported, libc fallback */
    case 318:{
        if(c&~3u||b>4096||!mapped_range(a,(size_t)b,true))return -22;
        for(uint64_t i=0;i<b;){uint64_t v;if(!random64(&v))return i?(long)i:-5;for(unsigned j=0;j<8&&i<b;j++,i++)*user_ptr(a+i,true)=(uint8_t)(v>>(8*j));}
        return (long)b;}
    case 89:case 267:{uint64_t path=nr==89?a:b,dst=nr==89?b:c,n=nr==89?c:d;const char s[]="/usr/bin/echo";size_t count=sizeof s-1;if(!user_eq(path,"/proc/self/exe"))return -2;if(n<count)count=(size_t)n;return copyout(dst,s,count)?(long)count:-14;}
    case 302:{if(a>1||c||!d)return -22;uint64_t limit[2]={UINT64_MAX,UINT64_MAX};if(b==3)limit[0]=limit[1]=STACK_MAX-STACK_MIN;else if(b==7)limit[0]=limit[1]=3;else if(b==4)limit[0]=limit[1]=0;else return -22;return copyout(d,limit,16)?0:-14;}
    case 5:return guest_stat(a,b);
    case 262:{if(d==0x1000&&user_eq(b,""))return guest_stat(a,c);int file=file_for_path(b);return file>=0?stat_file(file,c):-2;}
    case 16:return -25;
    case 39:case 186:return (long)(1001+current);
    case 102:case 104:case 107:case 108:return 1000;
    case 105:case 106:return a==1000?0:-1;
    case 24:return 0;
    case 202:return -38;
    default:break;
    }
    str("NATIVE_DYNAMIC_UNSUPPORTED_SYSCALL ");hex(nr);put(' ');hex(a);put('\n');return result;
}
void linux_fault(struct fault_frame*f){
    uint64_t a;__asm__ volatile("mov %%cr2,%0":"=r"(a));
    str("NATIVE_SCHEDULED_FAULT ");hex(a);put(' ');hex(f->ip);put('\n');fail("unexpected fault");
}
static void setup_fp(void){
    uint64_t cr0,cr4;
    __asm__ volatile("mov %%cr0,%0; mov %%cr4,%1":"=r"(cr0),"=r"(cr4));
    cr0=(cr0&~UINT64_C(12))|2;cr4|=UINT64_C(0x600);
    __asm__ volatile("mov %0,%%cr0; mov %1,%%cr4; fninit"::"r"(cr0),"r"(cr4):"memory");
    uint32_t mxcsr=0x1f80;__asm__ volatile("ldmxcsr %0"::"m"(mxcsr):"memory");
}
static void setup_timer(void){
    outb(0x20,0x11);outb(0xa0,0x11);outb(0x21,0x20);outb(0xa1,0x28);
    outb(0x21,4);outb(0xa1,2);outb(0x21,1);outb(0xa1,1);outb(0x21,0xfe);outb(0xa1,0xff);
    unsigned divisor=119;outb(0x43,0x36);outb(0x40,(uint8_t)divisor);outb(0x40,(uint8_t)(divisor>>8));
}
static void prepare(unsigned i){
    if(active||current_cr3()!=supervisor_cr3)fail("prepare while native");
    current=i;mmap_next=MMAP_MIN;
    for(unsigned j=0;j<3;j++)stdio_open[j]=true;
    file_flags[1]=file_flags[2]=1;
    const char name[]="echo";bytes(process_name,name,sizeof name);
    install_page_root();
    load_elf(modules[0].data,modules[0].n,ELF_MIN,ELF_MAX,true);
    interp_base=INTERP_MIN;interp_entry=load_elf(modules[1].data,modules[1].n,interp_base,INTERP_MAX,false);
    struct process_state *p=&contexts[i];
    p->frame.sp=init_stack();p->frame.ip=interp_entry;p->frame.cs=0x23;p->frame.ss=0x1b;p->frame.flags=0x202;
    fxsave(p);
    __asm__ volatile("mov %0,%%cr3"::"r"(supervisor_cr3):"memory");
}
void kernel_main(uintptr_t mb,uint32_t magic){
    outb(0x3f9,0);outb(0x3fb,0x80);outb(0x3f8,1);outb(0x3f9,0);outb(0x3fb,3);outb(0x3fa,0xc7);outb(0x3fc,0x0b);
    if(magic!=0x36d76289)fail("boot");
    unsigned a,b,c,d;if(!__get_cpuid(0x80000001,&a,&b,&c,&d)||!(d&(1u<<20))||!(d&(1u<<11)))fail("NX/SYSCALL unavailable");
    if(!__get_cpuid(1,&a,&b,&c,&d)||!(d&(1u<<24))||!(d&(1u<<26)))fail("FXSAVE/SSE2 unavailable");
    supervisor_cr3=current_cr3();supervisor_fs=rdmsr(0xc0000100);setup_fp();
    wrmsr(0xc0000080,rdmsr(0xc0000080)|UINT64_C(0x801));install_tables();load_modules(mb);
    wrmsr(0xc0000081,(UINT64_C(0x10)<<48)|(UINT64_C(8)<<32));wrmsr(0xc0000082,(uintptr_t)ring3_syscall);wrmsr(0xc0000084,0x700);
    prepare(0);prepare(1);switch_context(0);active=true;setup_timer();
    str("NATIVE_SCHEDULED_BEGIN\n");native_sched_enter(&contexts[0].frame);
}

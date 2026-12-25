/* SPDX-License-Identifier: GPL-2.0-only */
/* Fixed native ring-3 diagnostic. No arbitrary ELF or production syscall ABI. */
#include "os.h"
#include "native_user_internal.h"
#ifdef __x86_64__
#include <cpuid.h>
#define USER_CODE UINT64_C(0x4000000000)
#define USER_STACK (USER_CODE+4096)
#define USER_DATA (USER_CODE+8192)
#define PAGE_MASK UINT64_C(0x000ffffffffff000)
#define NX (UINT64_C(1)<<63)
static uint8_t code_page[4096] __attribute__((aligned(4096)));
static uint8_t stack_page[4096] __attribute__((aligned(4096)));
static uint8_t data_page[4096] __attribute__((aligned(4096)));
static uint64_t user_pml4[512] __attribute__((aligned(4096)));
static uint64_t user_pdpt[512] __attribute__((aligned(4096)));
static uint64_t user_pd[512] __attribute__((aligned(4096)));
static uint64_t user_pt[512] __attribute__((aligned(4096)));
static uint64_t user_gdt[7] __attribute__((aligned(16)));
static uint8_t exception_stack[16384] __attribute__((aligned(16)));
struct __attribute__((packed)) native_tss {
    uint32_t reserved0;uint64_t rsp[3];uint64_t reserved1,ist[7],reserved2;uint16_t reserved3,iomap;
};
static struct native_tss tss;
struct __attribute__((packed)) native_table_ptr {uint16_t limit;uint64_t address;};
struct __attribute__((packed)) native_idt_gate {
    uint16_t low,selector;uint8_t ist,type;uint16_t mid;uint32_t high,zero;
};
static struct native_idt_gate user_idt[256] __attribute__((aligned(16)));
struct native_fault_frame {uint64_t error,ip,cs,flags,sp,ss;};
static struct native_table_ptr saved_idt;
static uint64_t saved_cr3,saved_fs,saved_efer,saved_star,saved_lstar,saved_fmask;
static uint64_t last_fault_address,last_fault_error;
static unsigned last_fault_vector;
static bool gdt_ready,active;
static uint8_t saved_fx[512] __attribute__((aligned(16)));
static native_fixture_dispatch_fn fixture_dispatch;
static unsigned fixture_syscalls;
struct native_irq_frame {
    uint64_t r15,r14,r13,r12,r11,r10,r9,r8,rdi,rsi,rbp,rdx,rcx,rbx,rax,ip,cs,flags,sp,ss;
};
struct native_pair_task {
    struct native_irq_frame frame;
    uint8_t fx[512] __attribute__((aligned(16)));
    uint64_t *root,fs;
    unsigned ticks;
    long result;
    bool dead;
};
static struct native_pair_task pair_tasks[2];
bool native_pair_active;
static unsigned pair_current,pair_ticks;
extern _Noreturn void native_pair_resume(struct native_irq_frame *);
/* The idle recovery kernel uses polling. Borrow an already enabled and
   idle xAPIC timer without altering + guessing the PIC vector mapping. */
volatile uint32_t *native_watch_apic;
static uint32_t watch_lvt,watch_div,watch_lint0,watch_lint1,watch_count;
static uint8_t watch_pic0,watch_pic1,watch_spurious;
static bool watch_active,watch_restored,watch_poisoned;
extern long native_probe_enter(uint64_t,uint64_t,uint64_t);
extern _Noreturn void native_probe_return(long);
extern void native_probe_syscall_entry(void),native_probe_pf_entry(void),native_probe_gp_entry(void),native_probe_ud_entry(void);
extern void native_watch_irq_entry(void),native_watch_spurious_entry(void),native_watch_drain_pending(void);
extern const uint8_t native_watch_loop_start[],native_watch_loop_end[],native_watch_pending_start[],native_watch_pending_end[];
extern const uint8_t native_probe_good_start[],native_probe_good_end[],native_probe_bad_start[],native_probe_bad_end[];
extern const uint8_t native_probe_write_start[],native_probe_write_end[];
extern const uint8_t native_probe_nx_start[],native_probe_nx_end[],native_probe_io_start[],native_probe_io_end[];
static uint64_t rdmsr_native(uint32_t m){
    uint32_t lo,hi;__asm__ volatile("rdmsr":"=a"(lo),"=d"(hi):"c"(m));return ((uint64_t)hi<<32)|lo;
}
static void wrmsr_native(uint32_t m,uint64_t v){
    __asm__ volatile("wrmsr"::"c"(m),"a"((uint32_t)v),"d"((uint32_t)(v>>32)):"memory");
}
static uint64_t native_cr3(void){uint64_t v;__asm__ volatile("mov %%cr3,%0":"=r"(v));return v;}
static void native_set_cr3(uint64_t v){__asm__ volatile("mov %0,%%cr3"::"r"(v):"memory");}
static uint64_t native_flags(void){uint64_t v;__asm__ volatile("pushfq; popq %0":"=r"(v));return v;}
#define WATCH_VECTOR 0xf0u
#define APIC_MASKED 0x10000u
static uint32_t apic_read(unsigned reg){return native_watch_apic[reg/4];}
static void apic_write(unsigned reg,uint32_t v){native_watch_apic[reg/4]=v;(void)apic_read(0x20);}
static bool apic_vector(unsigned base,unsigned vector){return (apic_read(base+(vector/32)*16)&(1u<<(vector%32)))!=0;}
static void watchdog_stop(void){
    if(!watch_active)return;
    apic_write(0x320,APIC_MASKED|WATCH_VECTOR);apic_write(0x380,0);
    if(apic_vector(0x100,WATCH_VECTOR))apic_write(0xb0,0);
    if(apic_vector(0x200,WATCH_VECTOR))native_watch_drain_pending();
    apic_write(0x3e0,watch_div);apic_write(0x320,watch_lvt);
    apic_write(0x350,watch_lint0);apic_write(0x360,watch_lint1);
    outb(0x21,watch_pic0);outb(0xa1,watch_pic1);
    watch_restored=!apic_vector(0x100,WATCH_VECTOR)&&!apic_vector(0x200,WATCH_VECTOR)&&
        apic_read(0x380)==0&&apic_read(0x390)==0&&apic_read(0x3e0)==watch_div&&
        ((apic_read(0x320)^watch_lvt)&~0x1000u)==0&&
        ((apic_read(0x350)^watch_lint0)&~0x5000u)==0&&
        ((apic_read(0x360)^watch_lint1)&~0x5000u)==0&&
        inb(0x21)==watch_pic0&&inb(0xa1)==watch_pic1;
    if(!watch_restored){
        watch_poisoned=true;
        print("Native watchdog restore not verified: ISR/IRR ");number(apic_vector(0x100,WATCH_VECTOR));print("/");number(apic_vector(0x200,WATCH_VECTOR));
        print(" timer ");number(apic_read(0x380));print("/");number(apic_read(0x390));
        print(" LVT ");number(apic_read(0x320));print("/");number(watch_lvt);print("\n");
    }
    watch_active=false;native_watch_apic=NULL;
}
static bool watchdog_prepare(unsigned ms){
    unsigned a,b,c,d;
    if(watch_active||watch_poisoned||!ms||ms>5000||!__get_cpuid(1,&a,&b,&c,&d)||!(d&(1u<<9)))return false;
    uint64_t base=rdmsr_native(0x1b);
    /* This path deliberately refuses x2APIC and a nonstandard/MMIO base. */
    if(!(base&0x800)||(base&0x400)||(base&PAGE_MASK)!=UINT64_C(0xfee00000))return false;
    native_watch_apic=(void *)(uintptr_t)(base&PAGE_MASK);
    uint32_t svr=apic_read(0xf0);
    watch_lvt=apic_read(0x320);watch_div=apic_read(0x3e0);
    watch_lint0=apic_read(0x350);watch_lint1=apic_read(0x360);
    watch_spurious=(uint8_t)svr;
    if(!(svr&0x100)||watch_spurious<32||watch_spurious==WATCH_VECTOR||
       !(watch_lvt&APIC_MASKED)||apic_read(0x380)||apic_read(0x390)||apic_read(0x80)||
       !(apic_read(0x330)&APIC_MASKED)||!(apic_read(0x340)&APIC_MASKED)||!(apic_read(0x370)&APIC_MASKED)){
        native_watch_apic=NULL;return false;
    }
    for(unsigned i=0;i<8;i++)if(apic_read(0x100+16*i)||apic_read(0x200+16*i)){
        native_watch_apic=NULL;return false;
    }
    watch_pic0=inb(0x21);watch_pic1=inb(0xa1);outb(0x21,0xff);outb(0xa1,0xff);
    apic_write(0x350,watch_lint0|APIC_MASKED);apic_write(0x360,watch_lint1|APIC_MASKED);
    apic_write(0x320,APIC_MASKED|WATCH_VECTOR);apic_write(0x3e0,3); /* divide 16 */
    apic_write(0x380,0xffffffffu);hardware_delay(10);
    uint32_t elapsed=0xffffffffu-apic_read(0x390);apic_write(0x380,0);
    watch_active=true;
    uint64_t count=(uint64_t)elapsed*ms/10;
    if(!elapsed||!count||count>=0xffffffffu){watchdog_stop();return false;}
    watch_count=(uint32_t)count;watch_restored=false;return true;
}
static bool init_gdt(void){
    uint16_t cs,ss,tr;
    __asm__ volatile("mov %%cs,%0; mov %%ss,%1; str %2":"=r"(cs),"=r"(ss),"=r"(tr));
    if(cs!=8||ss!=16)return false;
    if(gdt_ready)return tr==0x28;
    /* Current BasicOS boot GDT has no task register. Do not replace a
       different runtime's task register or enable this diagnostic there. */
    if(tr)return false;
    user_gdt[1]=UINT64_C(0x00af9a000000ffff);
    user_gdt[2]=UINT64_C(0x00cf92000000ffff);
    user_gdt[3]=UINT64_C(0x00cff2000000ffff);
    user_gdt[4]=UINT64_C(0x00affa000000ffff);
    uint64_t base=(uintptr_t)&tss,limit=sizeof(tss)-1;
    user_gdt[5]=(limit&0xffff)|((base&0xffffff)<<16)|(UINT64_C(0x89)<<40)|
                ((limit&0xf0000)<<32)|((base&0xff000000)<<32);
    user_gdt[6]=base>>32;
    tss.rsp[0]=(uintptr_t)(exception_stack+sizeof(exception_stack));
    tss.iomap=sizeof(tss);
    struct native_table_ptr gd={sizeof(user_gdt)-1,(uintptr_t)user_gdt};
    __asm__ volatile("lgdt %0; mov $0x28,%%ax; ltr %%ax"::"m"(gd):"rax","memory");
    /* Retain the extended GDT with the same kernel selectors. Only the
       explicit diagnostic uses the user descriptors/TSS at present. */
    gdt_ready=true;
    return true;
}
static void set_gate(unsigned v,void(*handler)(void)){
    uint64_t h=(uintptr_t)handler;
    user_idt[v]=(struct native_idt_gate){(uint16_t)h,8,0,0x8e,(uint16_t)(h>>16),(uint32_t)(h>>32),0};
}
static bool setup_user_pages(void){
    uint64_t *orig=(void *)(uintptr_t)(saved_cr3&PAGE_MASK);
    uint64_t *pdpt=(void *)(uintptr_t)(orig[0]&PAGE_MASK);
    if(!(orig[0]&1)||!pdpt||pdpt[256])return false;
    /* The existing identity map must remain supervisor-only. */
    for(unsigned i=0;i<512;i++)if((orig[i]&4)||(pdpt[i]&4))return false;
    memcpy(user_pml4,orig,4096);memcpy(user_pdpt,pdpt,4096);
    memset(user_pd,0,sizeof(user_pd));memset(user_pt,0,sizeof(user_pt));
    user_pml4[0]=(uintptr_t)user_pdpt|7;
    user_pdpt[256]=(uintptr_t)user_pd|7;
    user_pd[0]=(uintptr_t)user_pt|7;
    user_pt[0]=(uintptr_t)code_page|5;
    user_pt[1]=(uintptr_t)stack_page|7|NX;
    user_pt[2]=(uintptr_t)data_page|7|NX;
    return true;
}
static _Noreturn void native_finish(long result){
    if(!active){
        print("Native probe: unexpected kernel exit.\n");
        for(;;)__asm__ volatile("cli; hlt");
    }
    active=false;fixture_dispatch=NULL;native_pair_active=false;
    watchdog_stop();
    native_set_cr3(saved_cr3);
    wrmsr_native(0xc0000100,saved_fs);
    wrmsr_native(0xc0000081,saved_star);
    wrmsr_native(0xc0000082,saved_lstar);
    wrmsr_native(0xc0000084,saved_fmask);
    wrmsr_native(0xc0000080,saved_efer);
    __asm__ volatile("lidt %0; fxrstor64 %1"::"m"(saved_idt),"m"(saved_fx):"memory");
    native_probe_return(result);
}
unsigned native_user_fixture_index(void){return native_pair_active?pair_current:0;}
static void pair_switch(unsigned next){
    pair_current=next;
    native_set_cr3((uintptr_t)pair_tasks[next].root);
    if(native_cr3()!=(uintptr_t)pair_tasks[next].root)native_finish(-1);
    wrmsr_native(0xc0000100,pair_tasks[next].fs);
    if(rdmsr_native(0xc0000100)!=pair_tasks[next].fs)native_finish(-1);
    __asm__ volatile("fxrstor64 %0"::"m"(pair_tasks[next].fx):"memory");
}
static _Noreturn void pair_exit(long result){
    struct native_pair_task *old=&pair_tasks[pair_current];
    if(!native_pair_active||old->dead)native_finish(-1);
    old->fs=rdmsr_native(0xc0000100);old->result=result;old->dead=true;
    if(pair_tasks[pair_current^1u].dead){
        native_finish(pair_tasks[0].result||pair_tasks[1].result||
                      !pair_tasks[0].ticks||!pair_tasks[1].ticks?-1:0);
    }
    pair_switch(pair_current^1u);
    native_pair_resume(&pair_tasks[pair_current].frame);
}
void native_pair_tick(struct native_irq_frame *f){
    if(!active||!native_pair_active||!watch_active||(f->cs&3)!=3||
       native_cr3()!=(uintptr_t)pair_tasks[pair_current].root)native_finish(-1);
    struct native_pair_task *old=&pair_tasks[pair_current];
    __asm__ volatile("fxsave64 %0":"=m"(old->fx)::"memory");
    memcpy(&old->frame,f,sizeof(*f));old->fs=rdmsr_native(0xc0000100);++old->ticks;
    apic_write(0xb0,0);
    if(++pair_ticks>=5000)native_finish(-110);
    if(!pair_tasks[pair_current^1u].dead)pair_switch(pair_current^1u);
    memcpy(f,&pair_tasks[pair_current].frame,sizeof(*f));
    apic_write(0x380,watch_count);
}
long native_probe_dispatch(uint64_t nr,uint64_t address,uint64_t size,uint64_t c,uint64_t d,uint64_t e,uint64_t f){
    if(!active)return -1;
    if(fixture_dispatch){
        if(native_pair_active&&(pair_tasks[pair_current].dead||native_cr3()!=(uintptr_t)pair_tasks[pair_current].root))native_finish(-1);
        if(++fixture_syscalls>(native_pair_active?512u:256u))native_finish(-110);
        if(nr==60||nr==231){if(native_pair_active)pair_exit((long)address);native_finish((long)address);}
        return fixture_dispatch(nr,address,size,c,d,e,f);
    }
    if(nr==4096&&watch_active){
        /* Fixed self-test only: let the one-shot expire with IF masked in
           the syscall. Cleanup must drain the pending timer safely. */
        hardware_delay(250);
        if(!apic_vector(0x200,WATCH_VECTOR))native_finish(-1);
        print("NATIVE_USER_WATCHDOG_PENDING_IRQ_OK\n");
        native_finish(0);
    }
    if(nr==1){
        if(address<USER_DATA||address>USER_DATA+4096||size>64||size>USER_DATA+4096-address)return -14;
        printn(data_page+(address-USER_DATA),(size_t)size);
        return (long)size;
    }
    if(nr==60)native_finish((long)address);
    return -38;
}
void native_probe_fault(struct native_fault_frame *f,unsigned vector){
    if(active&&(f->cs&3)==3){
        last_fault_vector=vector;last_fault_error=f->error;
        last_fault_address=0;
        if(vector==14)__asm__ volatile("mov %%cr2,%0":"=r"(last_fault_address));
        native_finish(vector==WATCH_VECTOR?-110:-11);
    }
    print("Native probe: unexpected supervisor exception.\n");
    for(;;)__asm__ volatile("cli; hlt");
}
static bool native_supported(void){
    unsigned a,b,c,d;
    if(watch_poisoned){print("Native watchdog restore unverified; refusing native entry.\n");return false;}
    if(active||(native_flags()&0x200)||!__get_cpuid(0x80000001,&a,&b,&c,&d)||
       !(d&(1u<<20))||!(d&(1u<<11))||!__get_cpuid(1,&a,&b,&c,&d)||
       !(d&(1u<<24))||!(d&(1u<<26))||!init_gdt())return false;
    return true;
}
static void save_native_state(void){
    saved_cr3=native_cr3();saved_fs=rdmsr_native(0xc0000100);
    saved_efer=rdmsr_native(0xc0000080);saved_star=rdmsr_native(0xc0000081);
    saved_lstar=rdmsr_native(0xc0000082);saved_fmask=rdmsr_native(0xc0000084);
    __asm__ volatile("sidt %0; fxsave64 %1":"=m"(saved_idt),"=m"(saved_fx)::"memory");
}
static long enter_native(uint64_t *root,uint64_t ip,uint64_t stack){
    last_fault_address=last_fault_error=last_fault_vector=0;
    memset(user_idt,0,sizeof(user_idt));
    set_gate(14,native_probe_pf_entry);set_gate(13,native_probe_gp_entry);set_gate(6,native_probe_ud_entry);
    if(watch_active){set_gate(WATCH_VECTOR,native_watch_irq_entry);set_gate(watch_spurious,native_watch_spurious_entry);}
    struct native_table_ptr id={sizeof(user_idt)-1,(uintptr_t)user_idt};
    __asm__ volatile("lidt %0"::"m"(id):"memory");
    wrmsr_native(0xc0000080,saved_efer|UINT64_C(0x801));
    wrmsr_native(0xc0000081,(UINT64_C(0x10)<<48)|(UINT64_C(8)<<32));
    wrmsr_native(0xc0000082,(uintptr_t)native_probe_syscall_entry);
    wrmsr_native(0xc0000084,0x700);
    wrmsr_native(0xc0000100,0);
    /* Clear the fixed user's x87/SSE state; save/restore the supervisor state. */
    uint8_t clean[512] __attribute__((aligned(16)))={0};
    clean[0]=0x7f;clean[1]=3;clean[24]=0x80;clean[25]=0x1f;
    if(native_pair_active)for(unsigned i=0;i<2;i++)memcpy(pair_tasks[i].fx,clean,sizeof clean);
    __asm__ volatile("fxrstor64 %0"::"m"(clean):"memory");
    active=true;native_set_cr3((uintptr_t)root);
    if(watch_active){apic_write(0x320,WATCH_VECTOR);apic_write(0x380,watch_count);}
    long status=native_probe_enter(ip,stack,watch_active?0x202:2);
    if(active||native_cr3()!=saved_cr3||rdmsr_native(0xc0000100)!=saved_fs)return -1;
    return status;
}
/* Only a private extension of the existing supervisor identity map is
   accepted. No root from user space can enter this internal interface. */
static bool fixture_root_valid(uint64_t *root){
    const uint64_t *old=(const void *)(uintptr_t)(native_cr3()&PAGE_MASK);
    if(!(old[0]&1)||(root[0]&7)!=7)return false;
    const uint64_t *old_pdpt=(const void *)(uintptr_t)(old[0]&PAGE_MASK);
    const uint64_t *new_pdpt=(const void *)(uintptr_t)(root[0]&PAGE_MASK);
    if(!old_pdpt||!new_pdpt||old_pdpt==new_pdpt)return false;
    for(unsigned i=1;i<512;i++)if(((old[i]^root[i])&~UINT64_C(0x60))||(root[i]&4))return false;
    for(unsigned i=0;i<512;i++){
        if(i==256||i==257){
            if(old_pdpt[i]||(new_pdpt[i]&7)!=7)return false;
        }else if(((old_pdpt[i]^new_pdpt[i])&~UINT64_C(0x60))||(new_pdpt[i]&4))return false;
    }
    return true;
}
long native_user_fixture_run(uint64_t *root,uint64_t ip,uint64_t stack,native_fixture_dispatch_fn dispatch){
    if(!native_supported()||!root||((uintptr_t)root&4095)||!dispatch||
       ip<USER_CODE||ip>=USER_CODE+UINT64_C(0x80000000)||
       stack<USER_CODE||stack>=USER_CODE+UINT64_C(0x80000000)||(stack&15)||
       !fixture_root_valid(root))return -1;
    save_native_state();
    if(!watchdog_prepare(5000)){print("Native ELF probe: watchdog unavailable.\n");return -1;}
    fixture_dispatch=dispatch;fixture_syscalls=0;
    long status=enter_native(root,ip,stack);
    if(status){
        print("NATIVE_FIXTURE_ABORT status ");if(status<0)print("-");number((uint32_t)(status<0?-status:status));
        print(" vector ");number(last_fault_vector);print(" error ");number((uint32_t)last_fault_error);
        print(" address hi/lo ");number((uint32_t)(last_fault_address>>32));print("/");number((uint32_t)last_fault_address);print("\n");
    }
    return watch_restored?status:-1;
}
long native_user_fixture_run_pair(const struct native_fixture_task tasks[2],native_fixture_dispatch_fn dispatch,struct native_fixture_report *report){
    if(!native_supported()||!tasks||!dispatch||!report||tasks[0].root==tasks[1].root)return -1;
    for(unsigned i=0;i<2;i++){
        const struct native_fixture_task *t=&tasks[i];
        if(!t->root||((uintptr_t)t->root&4095)||t->ip<USER_CODE||t->ip>=USER_CODE+UINT64_C(0x80000000)||
           t->stack<USER_CODE||t->stack>=USER_CODE+UINT64_C(0x80000000)||(t->stack&15)||!fixture_root_valid(t->root))return -1;
    }
    save_native_state();
    if(!watchdog_prepare(1)){print("Native ELF pair: watchdog unavailable.\n");return -1;}
    memset(pair_tasks,0,sizeof(pair_tasks));memset(report,0,sizeof(*report));
    for(unsigned i=0;i<2;i++){
        pair_tasks[i].root=tasks[i].root;pair_tasks[i].frame.ip=tasks[i].ip;
        pair_tasks[i].frame.sp=tasks[i].stack;pair_tasks[i].frame.cs=0x23;
        pair_tasks[i].frame.ss=0x1b;pair_tasks[i].frame.flags=0x202;
        pair_tasks[i].result=-1;
    }
    pair_current=pair_ticks=fixture_syscalls=0;fixture_dispatch=dispatch;native_pair_active=true;
    long status=enter_native(tasks[0].root,tasks[0].ip,tasks[0].stack);
    for(unsigned i=0;i<2;i++){
        report->ticks[i]=pair_tasks[i].ticks;report->fs[i]=pair_tasks[i].fs;
        report->result[i]=pair_tasks[i].result;
    }
    memset(pair_tasks,0,sizeof(pair_tasks));
    return watch_restored?status:-1;
}
static long run_probe(const uint8_t *start,const uint8_t *end,unsigned timeout){
    size_t n=(size_t)(end-start);
    if(active||!n||n>sizeof(code_page)||(native_flags()&0x200))return -1;
    save_native_state();
    if(!setup_user_pages())return -1;
    memset(code_page,0,sizeof(code_page));memcpy(code_page,start,n);
    memset(stack_page,0,sizeof(stack_page));memset(data_page,0,sizeof(data_page));
    const char msg[]="NATIVE_USER_PROBE_SYSCALL_OK\n";
    memcpy(data_page,msg,sizeof(msg)-1);
    if(timeout&&!watchdog_prepare(timeout))return -1;
    return enter_native(user_pml4,USER_CODE,USER_STACK+4096-16);
}
bool native_user_probe(void){
    if(!native_supported()){
        print("Native probe unavailable on this CPU/runtime.\n");return false;
    }
    if(run_probe(native_probe_good_start,native_probe_good_end,0)!=0)return false;
    if(run_probe(native_probe_bad_start,native_probe_bad_end,0)!=-11||last_fault_vector!=14||
       (last_fault_error&7)!=5||last_fault_address!=0x100000)return false;
    print("NATIVE_USER_PROBE_SUPERVISOR_DENIED\n");
    if(run_probe(native_probe_write_start,native_probe_write_end,0)!=-11||last_fault_vector!=14||
       (last_fault_error&7)!=7||last_fault_address!=USER_CODE)return false;
    print("NATIVE_USER_PROBE_RX_WRITE_DENIED\n");
    if(run_probe(native_probe_nx_start,native_probe_nx_end,0)!=-11||last_fault_vector!=14||
       (last_fault_error&0x15)!=0x15||last_fault_address!=USER_DATA)return false;
    print("NATIVE_USER_PROBE_NX_EXEC_DENIED\n");
    if(run_probe(native_probe_io_start,native_probe_io_end,0)!=-11||last_fault_vector!=13)return false;
    print("NATIVE_USER_PROBE_IO_DENIED\n");
    if(run_probe(native_probe_good_start,native_probe_good_end,0)!=0)return false;
    print("NATIVE_USER_PROBE_KERNEL_RETURN_OK\n");
    return true;
}
bool native_user_watchdog_probe(void){
    if(!native_supported())return false;
    long status=run_probe(native_watch_loop_start,native_watch_loop_end,100);
    if(status!=-110||last_fault_vector!=WATCH_VECTOR||watch_active||native_watch_apic||!watch_restored)return false;
    print("NATIVE_USER_WATCHDOG_TIMEOUT_OK\n");
    if(run_probe(native_watch_pending_start,native_watch_pending_end,100)!=0||!watch_restored)return false;
    print("NATIVE_USER_WATCHDOG_RESTORE_OK\n");
    return run_probe(native_probe_good_start,native_probe_good_end,0)==0;
}
#else
bool native_user_watchdog_probe(void){print("Native watchdog probe requires x86-64.\n");return false;}
bool native_user_probe(void){print("Native user probe requires x86-64.\n");return false;}
#endif

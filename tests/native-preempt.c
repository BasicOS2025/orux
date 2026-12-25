/* SPDX-License-Identifier: GPL-2.0-only */
/* Standalone native timer preemption proof; not production scheduling. */
#include <stdint.h>
#include <stddef.h>
#include <cpuid.h>
#include <stdbool.h>
#define USER_CODE UINT64_C(0x40000000)
#define USER_STACK UINT64_C(0x40001000)
#define USER_DATA UINT64_C(0x40002000)
#define MASK UINT64_C(0x000ffffffffff000)
#define NX (UINT64_C(1)<<63)
static uint8_t code_page[4096] __attribute__((aligned(4096)));
static uint8_t stack_page[2][4096] __attribute__((aligned(4096)));
static uint8_t data_page[2][4096] __attribute__((aligned(4096)));
static uint64_t user_pt[2][512] __attribute__((aligned(4096)));
static uint64_t user_pd[2][512] __attribute__((aligned(4096)));
static uint64_t user_pdpt[2][512] __attribute__((aligned(4096)));
static uint64_t user_pml4[2][512] __attribute__((aligned(4096)));
static unsigned current;
static uint64_t gdt[7] __attribute__((aligned(16)));
static uint8_t exception_stack[16384] __attribute__((aligned(16)));
struct __attribute__((packed)) tss64 { uint32_t reserved0;uint64_t rsp[3];uint64_t reserved1,ist[7],reserved2;uint16_t reserved3,iomap; };
static struct tss64 tss;
struct __attribute__((packed)) table_ptr {uint16_t limit;uint64_t address;};
struct __attribute__((packed)) idt_gate {uint16_t low,selector;uint8_t ist,type;uint16_t mid;uint32_t high,zero;};
static struct idt_gate idt[256] __attribute__((aligned(16)));
struct irq_frame {
    uint64_t r15,r14,r13,r12,r11,r10,r9,r8,rdi,rsi,rbp,rdx,rcx,rbx,rax,ip,cs,flags,sp,ss;
};
struct context {
    struct irq_frame frame;
    uint8_t fx[512] __attribute__((aligned(16)));
    uint64_t fs;
    unsigned ticks,syscalls,rejected;
    bool dead;
};
static struct context tasks[2];
static uint64_t orig_cr3,orig_fs;
static unsigned ticks;
extern _Noreturn void native_preempt_enter(struct irq_frame *);
extern void native_preempt_irq(void),native_preempt_syscall(void),native_preempt_pf(void);
extern const uint8_t native_preempt_user_start[],native_preempt_user_end[];
static inline void outb(uint16_t p,uint8_t v){__asm__ volatile("outb %0,%1"::"a"(v),"Nd"(p));}
static inline uint8_t inb(uint16_t p){uint8_t v;__asm__ volatile("inb %1,%0":"=a"(v):"Nd"(p));return v;}
static void put(char c){while(!(inb(0x3fd)&0x20)){}outb(0x3f8,(uint8_t)c);}
static void str(const char*s){while(*s)put(*s++);}
static void hex(uint64_t n){for(int i=15;i>=0;i--)put("0123456789abcdef"[(n>>(i*4))&15]);}
static _Noreturn void stop(unsigned status){outb(0xf4,(uint8_t)status);for(;;)__asm__ volatile("cli; hlt");}
static _Noreturn void fail(const char*s){str("NATIVE_PREEMPT_FAIL ");str(s);put('\n');stop(0x11);}
static uint64_t rdmsr(uint32_t m){uint32_t lo,hi;__asm__ volatile("rdmsr":"=a"(lo),"=d"(hi):"c"(m));return ((uint64_t)hi<<32)|lo;}
static void wrmsr(uint32_t m,uint64_t v){__asm__ volatile("wrmsr"::"c"(m),"a"((uint32_t)v),"d"((uint32_t)(v>>32)));}
static void install_tables(void){
    gdt[1]=UINT64_C(0x00af9a000000ffff);
    gdt[2]=UINT64_C(0x00cf92000000ffff);
    gdt[3]=UINT64_C(0x00cff2000000ffff);
    gdt[4]=UINT64_C(0x00affa000000ffff);
    uint64_t base=(uintptr_t)&tss,limit=sizeof(tss)-1;
    gdt[5]=(limit&0xffff)|((base&0xffffff)<<16)|(UINT64_C(0x89)<<40)|((limit&0xf0000)<<32)|((base&0xff000000)<<32);
    gdt[6]=base>>32;
    tss.rsp[0]=(uintptr_t)(exception_stack+sizeof(exception_stack));
    tss.iomap=sizeof(tss);
    struct table_ptr gd={sizeof(gdt)-1,(uintptr_t)gdt};
    __asm__ volatile("lgdt %0; mov $0x28,%%ax; ltr %%ax"::"m"(gd):"rax","memory");
    uint64_t handler=(uintptr_t)native_preempt_irq;
    idt[32]=(struct idt_gate){(uint16_t)handler,8,0,0x8e,(uint16_t)(handler>>16),(uint32_t)(handler>>32),0};
    handler=(uintptr_t)native_preempt_pf;
    idt[14]=(struct idt_gate){(uint16_t)handler,8,0,0x8e,(uint16_t)(handler>>16),(uint32_t)(handler>>32),0};
    struct table_ptr id={sizeof(idt)-1,(uintptr_t)idt};
    __asm__ volatile("lidt %0"::"m"(id):"memory");
}
static void switch_user_pages(unsigned p){
    uint64_t value=(uintptr_t)user_pml4[p];
    __asm__ volatile("mov %0,%%cr3"::"r"(value):"memory");
}
static void install_user_pages(void){
    uint64_t cr3;__asm__ volatile("mov %%cr3,%0":"=r"(cr3));
    uint64_t *pml4=(void *)(uintptr_t)(cr3&MASK);
    uint64_t *pdpt=(void *)(uintptr_t)(pml4[0]&MASK);
    uint64_t *pd=(void *)(uintptr_t)(pdpt[1]&MASK);
    for(unsigned p=0;p<2;p++){
        for(unsigned i=0;i<512;i++){
            user_pml4[p][i]=pml4[i];user_pdpt[p][i]=pdpt[i];user_pd[p][i]=pd[i];
        }
        user_pml4[p][0]=(uintptr_t)user_pdpt[p]|7;
        user_pdpt[p][1]=(uintptr_t)user_pd[p]|7;
        user_pd[p][0]=(uintptr_t)user_pt[p]|7;
        user_pt[p][0]=(uintptr_t)code_page|5;
        user_pt[p][1]=(uintptr_t)stack_page[p]|7|NX;
        user_pt[p][2]=(uintptr_t)data_page[p]|7|NX;
    }

}

static void bytes(void *dest,const void *src,size_t n){
    uint8_t *d=dest;const uint8_t *s=src;
    while(n--)*d++=*s++;
}
static uint64_t value_at(const uint8_t *p){
    uint64_t v=0;for(unsigned i=0;i<8;i++)v|=(uint64_t)p[i]<<(8*i);return v;
}
static void value_put(uint8_t *p,uint64_t v){for(unsigned i=0;i<8;i++)p[i]=(uint8_t)(v>>(8*i));}
static void fxsave(struct context *c){__asm__ volatile("fxsave64 %0":"=m"(c->fx)::"memory");}
static void fxrestore(struct context *c){__asm__ volatile("fxrstor64 %0"::"m"(c->fx):"memory");}
static void setup_fp(void){
    uint64_t cr0,cr4;
    __asm__ volatile("mov %%cr0,%0; mov %%cr4,%1":"=r"(cr0),"=r"(cr4));
    cr0=(cr0&~UINT64_C(12))|2;cr4|=UINT64_C(0x600);
    __asm__ volatile("mov %0,%%cr0; mov %1,%%cr4; fninit"::"r"(cr0),"r"(cr4):"memory");
    uint32_t mxcsr=0x1f80;
    __asm__ volatile("ldmxcsr %0"::"m"(mxcsr):"memory");
}
static void setup_timer(void){
    /* Mask everything but PIT IRQ0; remap legacy PIC away from exceptions. */
    outb(0x20,0x11);outb(0xa0,0x11);
    outb(0x21,0x20);outb(0xa1,0x28);
    outb(0x21,4);outb(0xa1,2);
    outb(0x21,1);outb(0xa1,1);
    outb(0x21,0xfe);outb(0xa1,0xff);
    const unsigned divisor=1193;
    outb(0x43,0x36);outb(0x40,(uint8_t)divisor);outb(0x40,(uint8_t)(divisor>>8));
}
void native_preempt_tick(struct irq_frame *f){
    if((f->cs&3)!=3)fail("IRQ from supervisor");
    struct context *old=&tasks[current];
    bytes(&old->frame,f,sizeof(*f));fxsave(old);
    old->fs=rdmsr(0xc0000100);
    ++old->ticks;++ticks;
    value_put(data_page[current]+32,old->ticks);
    uint64_t count=value_at(data_page[current]+8),expected=value_at(data_page[current]);
    if(value_at(data_page[current]+16))fail("register/TLS/stack canary");
    if(count&&(old->frame.r12!=expected||value_at(old->fx+160)!=expected||
       old->fs!=USER_DATA+64u+64u*current||old->frame.sp!=USER_STACK+4096-24||
       value_at(stack_page[current]+4096-24)!=expected))fail("saved context");
    outb(0x20,0x20);
    if(ticks==40){
        for(unsigned i=0;i<2;i++){
#ifdef NATIVE_PREEMPT_FAULT_TEST
            if((i==0&&(tasks[i].dead||tasks[i].ticks!=36))||(i==1&&(!tasks[i].dead||tasks[i].ticks!=4)))
                fail("fault containment/fairness");
#else
            if(tasks[i].dead||tasks[i].ticks!=20)fail("fairness");
#endif
            if(!value_at(data_page[i]+8)||value_at(data_page[i]+16)||!tasks[i].syscalls||tasks[i].rejected!=1)fail("progress/syscall");

            str("NATIVE_PREEMPT_TASK ");hex(i+1);str(" TICKS ");hex(tasks[i].ticks);
            str(" COUNT ");hex(value_at(data_page[i]+8));str(" SYSCALLS ");hex(tasks[i].syscalls);put('\n');
        }
        if(value_at(data_page[0])==value_at(data_page[1]))fail("private memory");
        outb(0x21,0xff);
        __asm__ volatile("mov %0,%%cr3"::"r"(orig_cr3):"memory");
        wrmsr(0xc0000100,orig_fs);
        str("NATIVE_PREEMPT_GPR_TLS_SSE_STACK_OK\nNATIVE_PREEMPT_PRIVATE_CR3_OK\nNATIVE_PREEMPT_SYSCALL_ISOLATION_OK\n");
#ifdef NATIVE_PREEMPT_FAULT_TEST
        str("NATIVE_PREEMPT_HEALTHY_TASK_CONTINUED_OK\n");
#endif
        str("NATIVE_PREEMPT_ALL_OK\n");
        stop(0x10);
    }
    if(!tasks[current^1u].dead)current^=1u;
    struct context *next=&tasks[current];
    switch_user_pages(current);
    wrmsr(0xc0000100,next->fs);
    fxrestore(next);
    bytes(f,&next->frame,sizeof(*f));
}
/* The test syscall entry masks IF. A checked fixed-buffer write and getpid
   never schedule or dereference unchecked user pointers. */
long native_preempt_dispatch(uint64_t nr,uint64_t a,uint64_t b,uint64_t c){
    uint64_t flags;__asm__ volatile("pushfq;popq %0":"=r"(flags));
    if((flags&0x200)||tasks[current].dead)fail("syscall interrupt/dead task");
    struct context *t=&tasks[current];
    if(nr==39){++t->syscalls;return (long)(1001+current);}
    if(nr!=1)return -38;
    if(a!=1)return -9;
    if(b<USER_DATA||b>USER_DATA+4096||c>64||c>USER_DATA+4096-b){++t->rejected;return -14;}
    ++t->syscalls;
    for(uint64_t i=0;i<c;i++)put((char)data_page[current][b-USER_DATA+i]);
    return (long)c;
}
struct pf_frame {uint64_t gprs[15],error,ip,cs,flags,sp,ss;};
struct irq_frame *native_preempt_fault(struct pf_frame *f){
    uint64_t addr;__asm__ volatile("mov %%cr2,%0":"=r"(addr));
#ifdef NATIVE_PREEMPT_FAULT_TEST
    if(current==1&&!tasks[1].dead&&tasks[1].ticks==4&&(f->cs&3)==3&&(f->error&7)==5&&addr==0x100000){
        tasks[1].dead=true;
        str("NATIVE_PREEMPT_FAULTY_TASK_TERMINATED\n");
        current=0;switch_user_pages(0);
        wrmsr(0xc0000100,tasks[0].fs);fxrestore(&tasks[0]);
        return &tasks[0].frame;
    }
#endif
    (void)f;(void)addr;fail("unexpected page fault");
}
void kernel_main(uintptr_t mb,uint32_t magic){
    (void)mb;
    outb(0x3f9,0);outb(0x3fb,0x80);outb(0x3f8,1);outb(0x3f9,0);outb(0x3fb,3);outb(0x3fa,0xc7);outb(0x3fc,0x0b);
    if(magic!=0x36d76289)fail("boot");
    unsigned a,b,c,d;
    if(!__get_cpuid(0x80000001,&a,&b,&c,&d)||(!(d&(1u<<20))||!(d&(1u<<11))))fail("NX/SYSCALL unavailable");
    if(!__get_cpuid(1,&a,&b,&c,&d)||!(d&(1u<<24))||!(d&(1u<<26)))fail("SSE2/FXSAVE unavailable");
    __asm__ volatile("mov %%cr3,%0":"=r"(orig_cr3));orig_fs=rdmsr(0xc0000100);
    size_t n=(size_t)(native_preempt_user_end-native_preempt_user_start);
    if(!n||n>sizeof(code_page))fail("code size");
    bytes(code_page,native_preempt_user_start,n);
    setup_fp();install_tables();install_user_pages();
    for(unsigned i=0;i<2;i++){
        uint64_t canary=UINT64_C(0x12345678abcde001)+i;
        value_put(data_page[i],canary);value_put(data_page[i]+64+i*64,canary);
        value_put(data_page[i]+24,1001+i);
#ifdef NATIVE_PREEMPT_FAULT_TEST
        value_put(data_page[i]+40,i==1);
#endif
        const char msg[]="NATIVE_PREEMPT_SYSCALL_OK\n";
        bytes(data_page[i]+256,msg,sizeof(msg)-1);
        tasks[i].fs=USER_DATA+64+i*64;
        tasks[i].frame.ip=USER_CODE;tasks[i].frame.cs=0x23;tasks[i].frame.flags=0x202;
        tasks[i].frame.sp=USER_STACK+4096-16;tasks[i].frame.ss=0x1b;
        fxsave(&tasks[i]);
    }
    wrmsr(0xc0000080,rdmsr(0xc0000080)|UINT64_C(0x801));
    wrmsr(0xc0000081,(UINT64_C(0x10)<<48)|(UINT64_C(8)<<32));
    wrmsr(0xc0000082,(uintptr_t)native_preempt_syscall);wrmsr(0xc0000084,0x700);
    switch_user_pages(0);wrmsr(0xc0000100,tasks[0].fs);fxrestore(&tasks[0]);
    setup_timer();str("NATIVE_PREEMPT_BEGIN\n");native_preempt_enter(&tasks[0].frame);
}

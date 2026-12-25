/* SPDX-License-Identifier: GPL-2.0-only */
/* Standalone native CPU/privilege proof. Never used by the production kernel. */
#include <stdint.h>
#include <stddef.h>
#include <cpuid.h>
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
struct fault_frame {uint64_t error,ip,cs,flags,sp,ss;};
extern void ring3_enter(uint64_t,uint64_t),ring3_syscall(void),ring3_page_fault(void);
extern const uint8_t ring3_user_start[],ring3_user_end[],ring3_after_read[],ring3_after_supervisor_write[],ring3_after_alias_read[],ring3_after_write[],ring3_after_execute[];
static unsigned faults;
static inline void outb(uint16_t p,uint8_t v){__asm__ volatile("outb %0,%1"::"a"(v),"Nd"(p));}
static inline uint8_t inb(uint16_t p){uint8_t v;__asm__ volatile("inb %1,%0":"=a"(v):"Nd"(p));return v;}
static void put(char c){while(!(inb(0x3fd)&0x20)){}outb(0x3f8,(uint8_t)c);}
static void str(const char*s){while(*s)put(*s++);}
static void hex(uint64_t n){for(int i=15;i>=0;i--)put("0123456789abcdef"[(n>>(i*4))&15]);}
static _Noreturn void stop(unsigned status){outb(0xf4,(uint8_t)status);for(;;)__asm__ volatile("cli; hlt");}
static _Noreturn void fail(const char*s){str("NATIVE_RING3_FAIL ");str(s);put('\n');stop(0x11);}
static uint64_t rdmsr(uint32_t m){uint32_t lo,hi;__asm__ volatile("rdmsr":"=a"(lo),"=d"(hi):"c"(m));return ((uint64_t)hi<<32)|lo;}
static void wrmsr(uint32_t m,uint64_t v){__asm__ volatile("wrmsr"::"c"(m),"a"((uint32_t)v),"d"((uint32_t)(v>>32)));}
static uint64_t user_label(const uint8_t *p){return USER_CODE+(uintptr_t)(p-ring3_user_start);}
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
    uint64_t handler=(uintptr_t)ring3_page_fault;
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
    switch_user_pages(0);
}
long ring3_dispatch(uint64_t nr,uint64_t arg,uint64_t len,uint64_t unused){
    (void)unused;
    if(nr==4096){
        if(len!=0x8702b3ceu||!arg)return -22;
        str("NATIVE_RING3_LOOP_TICKS ");hex(arg);str(" HASH ");hex(len);put('\n');
        return 0;
    }
    if(nr==4097){
        if(arg!=(current?0x22u:0x11u))return -22;
        str("NATIVE_RING3_PRIVATE_VA_OK pid ");hex(current+1);put('\n');
        return 0;
    }
    if(nr==1){
        if(arg<USER_DATA||arg>USER_DATA+4096||len>USER_DATA+4096-arg)return -14;
        for(uint64_t i=0;i<len;i++)put((char)data_page[current][arg-USER_DATA+i]);
        return (long)len;
    }
    if(nr==60){
        if(arg||faults!=5||data_page[current][64]!=0xa7)fail("exit");
        if(!current){
            if(data_page[1][64]!=0x22)fail("cross-process write");
            current=1;faults=0;
            switch_user_pages(current);
            str("NATIVE_RING3_SWITCH_PRIVATE_CR3\n");
            ring3_enter(USER_CODE,USER_STACK+4096-16);
            fail("returned from second user");
        }
        if(data_page[0][64]!=0xa7||data_page[1][64]!=0xa7)fail("private data");
        str("NATIVE_RING3_TWO_ADDRESS_SPACES_OK\n");stop(0x10);
    }
    return -38;
}
void ring3_fault(struct fault_frame *f){
    uint64_t addr;__asm__ volatile("mov %%cr2,%0":"=r"(addr));
    if((f->cs&3)!=3||!(f->error&4))fail("not user page fault");
    if(faults==0&&addr==0x100000&&(f->error&7)==5){
        str("NATIVE_RING3_SUPERVISOR_READ_DENIED\n");
        f->ip=user_label(ring3_after_read);
    }else if(faults==1&&addr==0x100000&&(f->error&7)==7){
        str("NATIVE_RING3_SUPERVISOR_WRITE_DENIED\n");
        f->ip=user_label(ring3_after_supervisor_write);
    }else if(faults==2&&addr==(uintptr_t)data_page[1-current]&&(f->error&7)==5){
        str("NATIVE_RING3_OTHER_PROCESS_ALIAS_DENIED\n");
        f->ip=user_label(ring3_after_alias_read);
    }else if(faults==3&&addr==USER_CODE&&(f->error&7)==7){
        str("NATIVE_RING3_RX_WRITE_DENIED\n");
        f->ip=user_label(ring3_after_write);
    }else if(faults==4&&addr==USER_DATA+128&&(f->error&0x15)==0x15&&f->sp>=USER_STACK&&f->sp+8<=USER_STACK+4096){
        str("NATIVE_RING3_NX_EXEC_DENIED\n");
        f->ip=user_label(ring3_after_execute);f->sp+=8;
    }else {str("Fault ");hex(addr);put(' ');hex(f->error);put('\n');fail("unexpected fault");}
    ++faults;
}
void kernel_main(uintptr_t mb,uint32_t magic){
    (void)mb;
    outb(0x3f9,0);outb(0x3fb,0x80);outb(0x3f8,1);outb(0x3f9,0);outb(0x3fb,3);outb(0x3fa,0xc7);outb(0x3fc,0x0b);
    if(magic!=0x36d76289)fail("boot");
    unsigned a,b,c,d;
    if(!__get_cpuid(0x80000001,&a,&b,&c,&d)||!(d&(1u<<20))||!(d&(1u<<11)))fail("NX/SYSCALL unavailable");
    size_t n=(size_t)(ring3_user_end-ring3_user_start);if(n>sizeof(code_page))fail("code size");
    for(size_t i=0;i<n;i++)code_page[i]=ring3_user_start[i];
    const char msg[]="NATIVE_RING3_SYSCALL_OK\n";
    for(unsigned p=0;p<2;p++){
        for(size_t i=0;i<sizeof(msg)-1;i++)data_page[p][i]=(uint8_t)msg[i];
        data_page[p][64]=p?0x22:0x11;
        uint64_t alias=(uintptr_t)data_page[1-p];
        for(unsigned b=0;b<8;b++)data_page[p][72+b]=(uint8_t)(alias>>(8*b));
        data_page[p][128]=0xc3;
    }
    wrmsr(0xc0000080,rdmsr(0xc0000080)|UINT64_C(0x801));
    install_tables();install_user_pages();
    wrmsr(0xc0000081,(UINT64_C(0x10)<<48)|(UINT64_C(8)<<32));
    wrmsr(0xc0000082,(uintptr_t)ring3_syscall);wrmsr(0xc0000084,0x700);
    str("NATIVE_RING3_ENTER\n");
    ring3_enter(USER_CODE,USER_STACK+4096-16);
    fail("returned");
}

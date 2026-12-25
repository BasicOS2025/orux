/* SPDX-License-Identifier: GPL-2.0-only */
/* Fixed signed Debian echo pipeline, opt-in diagnostic in the real kernel. */
#include "os.h"
#include "native_user_internal.h"
#include "guest_disk.h"
#ifdef __x86_64__
#include <cpuid.h>
#define P 4096u
#define HUGE (2u*1024u*1024u)
#define PS UINT64_C(0x80)
#define HUGE_MASK UINT64_C(0x000fffffffe00000)
#define NATIVE_BASE UINT64_C(0x4000000000)
#define POOL_BYTES (12u*1024u*1024u)
#define MASK UINT64_C(0x000ffffffffff000)
#define NX (UINT64_C(1)<<63)
#define ELF_MIN (NATIVE_BASE+UINT64_C(0x400000))
#define ELF_MAX (NATIVE_BASE+UINT64_C(0x600000))
#define HEAP_MAX (NATIVE_BASE+UINT64_C(0xa00000))
#define INTERP_MIN (NATIVE_BASE+UINT64_C(0x18000000))
#define INTERP_MAX (NATIVE_BASE+UINT64_C(0x18200000))
#define MMAP_MIN (NATIVE_BASE+UINT64_C(0x10000000))
#define MMAP_MAX (NATIVE_BASE+UINT64_C(0x11000000))
#define STACK_MIN (NATIVE_BASE+UINT64_C(0x70000000))
#define STACK_MAX (NATIVE_BASE+UINT64_C(0x70010000))
#define U 4u
#define W 2u
#define PRESENT 1u
struct fixture_state {
    uint8_t *m_pool;
    uint64_t m_tables[16][512] __attribute__((aligned(P)));
    uint64_t m_root[512] __attribute__((aligned(P)));
    uint64_t m_pdpt[512] __attribute__((aligned(P)));
    uint64_t m_pd[2][512] __attribute__((aligned(P)));
    unsigned m_pages,m_table_count,m_phnum,m_huge_maps,m_huge_splits;
    uint64_t m_entry,m_phdr,m_heap_base,m_heap_end,m_mmap_next,m_tid_address,m_robust_address,m_interp_entry,m_interp_base;
    struct {bool used;unsigned file;uint64_t offset;} m_fdtable[16];
    bool m_stdio_open[3];
    unsigned m_descriptor_flags[19],m_file_flags[19];
    uint8_t m_process_name[16],m_output[64];
    unsigned m_output_len;
};
static struct fixture_state states[2];
static unsigned selected;
static bool parallel;
enum fixture_tool { TOOL_ECHO,TOOL_WC,TOOL_OD };
static enum fixture_tool tool;
static uint64_t fixture_stack_min(void){return tool==TOOL_ECHO?STACK_MIN:STACK_MAX-UINT64_C(0x80000);}
static size_t fixture_pool_bytes;
struct fixture_file {const uint8_t *data;size_t n;};
static struct fixture_file modules[4];
#define pool (states[selected].m_pool)
#define pages (states[selected].m_pages)
#define huge_maps (states[selected].m_huge_maps)
#define huge_splits (states[selected].m_huge_splits)
#define tables (states[selected].m_tables)
#define table_count (states[selected].m_table_count)
#define root (states[selected].m_root)
#define pdpt (states[selected].m_pdpt)
#define pd (states[selected].m_pd)
#define entry (states[selected].m_entry)
#define phdr (states[selected].m_phdr)
#define heap_base (states[selected].m_heap_base)
#define heap_end (states[selected].m_heap_end)
#define mmap_next (states[selected].m_mmap_next)
#define tid_address (states[selected].m_tid_address)
#define robust_address (states[selected].m_robust_address)
#define phnum (states[selected].m_phnum)
#define fdtable (states[selected].m_fdtable)
#define interp_entry (states[selected].m_interp_entry)
#define interp_base (states[selected].m_interp_base)
#define stdio_open (states[selected].m_stdio_open)
#define descriptor_flags (states[selected].m_descriptor_flags)
#define file_flags (states[selected].m_file_flags)
#define process_name (states[selected].m_process_name)
#define output (states[selected].m_output)
#define output_len (states[selected].m_output_len)
static void put(char c){printn(&c,1);}
static void str(const char *s){print(s);}
static void hex(uint64_t n){for(int i=15;i>=0;i--)put("0123456789abcdef"[(n>>(i*4))&15]);}
static void wrmsr(uint32_t m,uint64_t v){__asm__ volatile("wrmsr"::"c"(m),"a"((uint32_t)v),"d"((uint32_t)(v>>32)));}
static uint16_t fixture_le16(const uint8_t*p){return (uint16_t)p[0]|(uint16_t)p[1]<<8;}
static uint32_t fixture_le32(const uint8_t*p){return (uint32_t)fixture_le16(p)|(uint32_t)fixture_le16(p+2)<<16;}
static uint64_t fixture_le64(const uint8_t*p){return (uint64_t)fixture_le32(p)|(uint64_t)fixture_le32(p+4)<<32;}
static void put64(uint8_t*p,uint64_t n){for(unsigned i=0;i<8;i++)p[i]=(uint8_t)(n>>(8*i));}
static void zero(void*p,size_t n){uint8_t*b=p;while(n--)*b++=0;}
static bool allowed(uint64_t va){return (va>=ELF_MIN&&va<HEAP_MAX)||(va>=INTERP_MIN&&va<INTERP_MAX)||(va>=MMAP_MIN&&va<MMAP_MAX)||(va>=fixture_stack_min()&&va<STACK_MAX);}
static uint64_t *pde(uint64_t va){
    if(!allowed(va))return NULL;
    unsigned a=(unsigned)((va-NATIVE_BASE)>>30),b=(unsigned)(va>>21)&511;
    return a<2?&pd[a][b]:NULL;
}
/* The caller is changing a single small page. Demote an existing huge
   mapping into 512 equivalent 4 KiB leaves before changing permissions. */
static uint64_t *pte(uint64_t va,bool create){
    uint64_t *d=pde(va);if(!d)return NULL;
    if((*d&(PRESENT|PS))==(PRESENT|PS)){
        if(table_count==16)return NULL;
        uint64_t *t=tables[table_count++],old=*d;
        uint64_t base=old&HUGE_MASK,flags=old&(PRESENT|U|W|NX|UINT64_C(0x60));
        for(unsigned i=0;i<512;i++)t[i]=(base+(uint64_t)i*P)|flags;
        *d=(uintptr_t)t|7;
        __asm__ volatile("invlpg (%0)"::"r"(va):"memory");
        ++huge_splits;
    }
    if(!(*d&U)){
        if(!create||table_count==16)return NULL;
        uint64_t *t=tables[table_count++];
        zero(t,P);*d=(uintptr_t)t|7;
    }
    return &((uint64_t *)(uintptr_t)(*d&MASK))[(va>>12)&511];
}
static uint64_t leaf(uint64_t va,bool *large){
    uint64_t *d=pde(va);*large=false;
    if(!d||!(*d&PRESENT))return 0;
    if(*d&PS){*large=true;return *d;}
    if(!(*d&U))return 0;
    return ((const uint64_t *)(uintptr_t)(*d&MASK))[(va>>12)&511];
}
static bool map_page_replace(uint64_t va,unsigned prot,bool replace){
    if((prot&6)==6||va%P)return false;
    bool large;
    if(leaf(va,&large)&&!replace)return false;
    uint64_t *p=pte(va,true);if(!p||(*p&&!replace)||pages>=fixture_pool_bytes/P)return false;
    uint8_t *b=pool+pages++*P;zero(b,P);
    *p=(uintptr_t)b|PRESENT|(prot?U:0)|(prot&2?W:0)|(prot&4?0:NX);
    __asm__ volatile("invlpg (%0)"::"r"(va):"memory");
    return true;
}
static bool map_page(uint64_t va,unsigned prot){return map_page_replace(va,prot,false);}
static bool map_large(uint64_t va,unsigned prot){
    if((prot&6)==6||!prot||(va&(HUGE-1))||va>UINT64_MAX-HUGE||
       !allowed(va+HUGE-1)||pages>fixture_pool_bytes/P||fixture_pool_bytes/P-pages<HUGE/P)return false;
    uint64_t *d=pde(va);uint8_t *b=pool+(size_t)pages*P;
    if(!d||*d||((uintptr_t)b&(HUGE-1)))return false;
    zero(b,HUGE);pages+=HUGE/P;
    *d=(uintptr_t)b|PRESENT|U|PS|(prot&2?W:0)|(prot&4?0:NX);
    __asm__ volatile("invlpg (%0)"::"r"(va):"memory");
    ++huge_maps;return true;
}
static uint8_t *physical_ptr(uint64_t va,bool user,bool write,size_t *span){
    bool large;uint64_t p=leaf(va,&large);
    if(!(p&PRESENT)||(user&&(!(p&U)||(write&&!(p&W)))))return NULL;
    uint64_t mask=large?HUGE_MASK:MASK,offset=va&((large?HUGE:P)-1);
    if(span)*span=(large?HUGE:P)-(size_t)offset;
    return (uint8_t *)(uintptr_t)((p&mask)+offset);
}
static uint8_t *user_ptr(uint64_t va,bool write){return physical_ptr(va,true,write,NULL);}
static bool copyout(uint64_t va,const void *in,size_t n){
    const uint8_t *s=in;if(n>UINT64_MAX-va)return false;
    while(n){size_t span;uint8_t *d=physical_ptr(va,true,true,&span);if(!d)return false;
        if(span>n)span=n;
        memcpy(d,s,span);va+=span;s+=span;n-=span;}
    return true;
}
static bool copyin(void *out,uint64_t va,size_t n){
    uint8_t *d=out;if(n>UINT64_MAX-va)return false;
    while(n){size_t span;uint8_t *s=physical_ptr(va,true,false,&span);if(!s)return false;
        if(span>n)span=n;
        memcpy(d,s,span);va+=span;d+=span;n-=span;}
    return true;
}
/* Loader may populate its own user pages through the supervisor alias.
   Ring3 never receives access to that alias. */
static bool load_copy(uint64_t va,const uint8_t *s,size_t n){
    if(n>UINT64_MAX-va)return false;
    while(n){size_t span;uint8_t *d=physical_ptr(va,false,false,&span);if(!d)return false;
        if(span>n)span=n;
        memcpy(d,s,span);va+=span;s+=span;n-=span;}
    return true;
}
static bool mapped_range(uint64_t va,size_t n,bool write){
    if(n==0)return true;
    if(n>UINT64_MAX-va)return false;
    uint64_t end=va+n;
    for(uint64_t at=va;at<end;){if(!user_ptr(at,write))return false;uint64_t next=(at&~(uint64_t)(P-1))+P;at=next<end?next:end;}
    return true;
}
static bool install_page_root(void){
    uint64_t cr3;__asm__ volatile("mov %%cr3,%0":"=r"(cr3));
    uint64_t *o=(void *)(uintptr_t)(cr3&MASK),*op=(void *)(uintptr_t)(o[0]&MASK);
    if(!(o[0]&1)||!op||op[256]||op[257])return false;
    for(unsigned i=0;i<512;i++)if((o[i]&U)||(op[i]&U))return false;
    for(unsigned i=0;i<512;i++){root[i]=o[i];pdpt[i]=op[i];}
    zero(pd,sizeof pd);root[0]=(uintptr_t)pdpt|7;
    for(unsigned a=0;a<2;a++)pdpt[256+a]=(uintptr_t)pd[a]|7;
    return true;
}
static const char* const module_names[]={"native-echo","native-ld-linux","native-libc"};
static const char* const module_hashes[]={
    "416903b966ea8a2fc3b11e09b03a30e09aaf3b2e8f5a581b4c1b80899edf545f",
    "8642358c60bdf4579911381070c69cc7b1a447809b73d483ce799c4421609d21",
    "cc7377e8816cefadbb4ee083f5387f67a4a883d90bc273160842a6ac075af662"};
static const size_t module_sizes[]={43432,225672,1995216};
static uint8_t *module_memory;
static size_t module_memory_bytes;
static bool module_valid(unsigned n,const uint8_t *data,size_t size){
    if(!data||size!=module_sizes[n])return false;
    char hash[65];package_digest_hex(data,size,hash);
    return eq(hash,module_hashes[n]);
}
static void release_modules(void){
    if(module_memory){
        zero(module_memory,module_memory_bytes);
        native_fixture_release(module_memory,module_memory_bytes);
        module_memory=NULL;module_memory_bytes=0;
        print("NATIVE_FIXTURE_DISK_BYTES_RELEASED\n");
    }
    zero(modules,sizeof modules);
}
/* Boot fixtures retain priority. If a partial or invalid explicit module
   set is present, fail rather than silently falling back to disk. */
static int load_boot_modules(void){
    unsigned found=0;
    for(unsigned n=0;n<3;n++){
        const struct file *f=NULL;
        for(unsigned i=0;boot_file_at(i);i++)if(eq(boot_file_at(i)->name,module_names[n])){
            if(f)return -1;
            f=boot_file_at(i);
        }
        if(!f)continue;
        ++found;
        if(!module_valid(n,f->data,f->size))return -1;
        modules[n]=(struct fixture_file){f->data,f->size};
    }
    if(!found)return 0;
    return found==3?1:-1;
}
static bool load_disk_modules(void){
    static const char* const paths[]={"/usr/bin/echo","/lib64/ld-linux-x86-64.so.2","/lib/x86_64-linux-gnu/libc.so.6"};
    static const char* const alternate[]={NULL,"/usr/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2","/usr/lib/x86_64-linux-gnu/libc.so.6"};
    struct exfat_node nodes[3];
    size_t total=0;
    for(unsigned i=0;i<3;i++){
        if(!disk_system_file(paths[i],&nodes[i])&&
           (!alternate[i]||!disk_system_file(alternate[i],&nodes[i])))return false;
        if(nodes[i].length!=module_sizes[i])return false;
        total+=module_sizes[i];
    }
    module_memory_bytes=(total+4095)&~(size_t)4095;
    module_memory=native_fixture_allocate(module_memory_bytes);
    if(!module_memory){module_memory_bytes=0;return false;}
    size_t at=0;
    for(unsigned i=0;i<3;i++){
        uint8_t *data=module_memory+at;
        if(!exfat_read(&nodes[i],0,data,module_sizes[i])||!module_valid(i,data,module_sizes[i])){
            release_modules();return false;
        }
        modules[i]=(struct fixture_file){data,module_sizes[i]};
        at+=module_sizes[i];
    }
    print("NATIVE_FIXTURE_VERIFIED_INSTALLED_DEBIAN_FILES\n");
    return true;
}
static const char *fixture_program(void){return tool==TOOL_WC?"/usr/bin/wc":tool==TOOL_OD?"/usr/bin/od":"/usr/bin/echo";}
static bool load_tool_modules(void){
    const char* paths[]={fixture_program(),"/lib64/ld-linux-x86-64.so.2","/lib/x86_64-linux-gnu/libc.so.6","/usr/bin/echo"};
    const char* alt[]={NULL,"/usr/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2","/usr/lib/x86_64-linux-gnu/libc.so.6",NULL};
    size_t sizes[]={tool==TOOL_WC?68048u:84424u,module_sizes[1],module_sizes[2],module_sizes[0]};
    const char* hashes[]={tool==TOOL_WC?"e8fe45a85ebdb0dade6dabf96f21dfd686c6414ff2a4a8980727076a5981d2af":
                                        "ca16d7371fff2f206e104955a5cc1e5765cf9301707f438e6b00ff82f2979861",
                          module_hashes[1],module_hashes[2],module_hashes[0]};
    struct exfat_node nodes[4];size_t total=0;
    for(unsigned i=0;i<4;i++){
        if(!disk_system_file(paths[i],&nodes[i])&&(!alt[i]||!disk_system_file(alt[i],&nodes[i])))return false;
        if(nodes[i].length!=sizes[i])return false;
        total+=sizes[i];
    }
    module_memory_bytes=(total+4095)&~(size_t)4095;
    module_memory=native_fixture_allocate(module_memory_bytes);
    if(!module_memory){module_memory_bytes=0;return false;}
    size_t at=0;
    for(unsigned i=0;i<4;i++){
        uint8_t *data=module_memory+at;char digest[65];
        if(!exfat_read(&nodes[i],0,data,sizes[i])){release_modules();return false;}
        package_digest_hex(data,sizes[i],digest);
        if(!eq(digest,hashes[i])){release_modules();return false;}
        modules[i]=(struct fixture_file){data,sizes[i]};at+=sizes[i];
    }
    print("NATIVE_FIXTURE_VERIFIED_READONLY_TOOL ");print(fixture_program());print("\n");
    return true;
}
static uint64_t load_elf(const uint8_t *e,size_t n,uint64_t bias,uint64_t limit,bool main){
    if(n<64||fixture_le32(e)!=0x464c457f||e[4]!=2||e[5]!=1||e[6]!=1||fixture_le16(e+16)!=3||fixture_le16(e+18)!=62||fixture_le32(e+20)!=1||fixture_le16(e+52)!=64||fixture_le16(e+54)!=56)return 0;
    uint64_t off=fixture_le64(e+32);unsigned count=fixture_le16(e+56);uint64_t ep=fixture_le64(e+24);
    if(ep>limit-bias||!count||count>32||off<64||off>n||count>(n-off)/56)return 0;
    ep+=bias;
    bool entry_ok=false,interpreter_seen=false;
    if(main){phnum=count;entry=ep;}
    for(unsigned i=0;i<count;i++){
        const uint8_t*p=e+off+i*56;unsigned type=fixture_le32(p),flags=fixture_le32(p+4);
        uint64_t foff=fixture_le64(p+8),va=fixture_le64(p+16),files=fixture_le64(p+32),mem=fixture_le64(p+40);
        if(type==3){
            const char path[]="/lib64/ld-linux-x86-64.so.2";
            if(!main||interpreter_seen||files!=sizeof path||foff>n||files>n-foff)return 0;
            for(unsigned j=0;j<sizeof path;j++)if(e[foff+j]!=(uint8_t)path[j])return 0;
            interpreter_seen=true;continue;
        }
        if(type!=1)continue;
        if(va>=limit-bias)return 0;
        va+=bias;
        if(!(flags&4)||(flags&~7u)||(flags&3)==3||!mem||files>mem||foff>n||files>n-foff||mem>limit-va||(foff&4095)!=(va&4095))return 0;
        unsigned prot=1|(flags&2?2:0)|(flags&1?4:0);
        for(uint64_t a=va&~(uint64_t)(P-1);a<va+mem;a+=P)if(!map_page(a,prot))return 0;
        if(!load_copy(va,e+foff,(size_t)files))return 0;
        if((flags&1)&&ep>=va&&ep-va<files)entry_ok=true;
        if(main&&off>=foff&&off-foff<=files&&count*56<=files-(off-foff))phdr=va+off-foff;
        if(main&&va+mem>heap_base)heap_base=va+mem;
    }
    if(!entry_ok||(main&&(!phdr||!interpreter_seen)))return 0;
    if(main){heap_base=(heap_base+P-1)&~(uint64_t)(P-1);heap_end=heap_base;}
    return ep;
}
static bool random64(uint64_t *v){
    unsigned a,b,c,d;if(!__get_cpuid(1,&a,&b,&c,&d)||!(c&(1u<<30)))return false;
    for(unsigned i=0;i<16;i++){uint8_t ok;__asm__ volatile("rdrand %0; setc %1":"=r"(*v),"=qm"(ok)::"cc");if(ok)return true;}return false;
}
static uint64_t stack_string(uint64_t *sp,const char*s){size_t n=1;while(s[n-1])n++;*sp-=n;if(!copyout(*sp,s,n))return 0;return *sp;}
static const char *fixture_expected(void){
    if(tool==TOOL_WC)return "43432 /usr/bin/echo";
    if(tool==TOOL_OD)return " 7f 45 4c 46";
    return parallel?(selected?"BASICOS_NATIVE_DYNAMIC_TASK_2_OK":"BASICOS_NATIVE_DYNAMIC_TASK_1_OK"):"BASICOS_NATIVE_DYNAMIC_OK";
}
static uint64_t init_stack(void){
    for(uint64_t va=fixture_stack_min();va<STACK_MAX;va+=P)if(!map_page(va,3))return 0;
    uint64_t sp=STACK_MAX,args[5]={0};unsigned argc=0;
    args[argc++]=stack_string(&sp,fixture_program());
    if(tool==TOOL_WC){args[argc++]=stack_string(&sp,"-c");args[argc++]=stack_string(&sp,"/usr/bin/echo");}
    else if(tool==TOOL_OD){args[argc++]=stack_string(&sp,"-An");args[argc++]=stack_string(&sp,"-tx1");args[argc++]=stack_string(&sp,"-N4");args[argc++]=stack_string(&sp,"/usr/bin/echo");}
    else args[argc++]=stack_string(&sp,fixture_expected());
    uint64_t env=stack_string(&sp,"PATH=/usr/bin"),locale=stack_string(&sp,"LANG=C");
    for(unsigned i=0;i<argc;i++)if(!args[i])return 0;
    if(!env||!locale)return 0;
    uint64_t rand[2];if(!random64(&rand[0])||!random64(&rand[1]))return 0;
    sp=(sp-16)&~UINT64_C(15);if(!copyout(sp,rand,16))return 0;uint64_t at_random=sp;
    const uint64_t aux[]={3,phdr,4,56,5,phnum,6,P,7,interp_base,9,entry,11,1000,12,1000,13,1000,14,1000,23,0,25,at_random,31,args[0],0,0};
    uint64_t v[40];unsigned count=0;v[count++]=argc;
    for(unsigned i=0;i<argc;i++)v[count++]=args[i];
    v[count++]=0;v[count++]=env;v[count++]=locale;v[count++]=0;
    for(unsigned i=0;i<sizeof(aux)/sizeof(aux[0]);i++)v[count++]=aux[i];
    size_t bytes=count*sizeof(uint64_t);
    sp=(sp-bytes)&~UINT64_C(15);if(!copyout(sp,v,bytes))return 0;return sp;
}
static long console_write(uint64_t fd,uint64_t p,uint64_t n){
    if((fd!=1&&fd!=2)||!stdio_open[fd])return -9;
    if(n>65536||!mapped_range(p,(size_t)n,false))return -14;
    if(fd==1){
        if(n>sizeof output-output_len)return -7;
        for(uint64_t i=0;i<n;i++)output[output_len++]=*user_ptr(p+i,false);
    }
    for(uint64_t i=0;i<n;i++)put((char)*user_ptr(p+i,false));
    return (long)n;
}
static bool user_eq(uint64_t p,const char*s){if(p>UINT64_MAX-128)return false;for(unsigned i=0;i<128;i++){uint8_t b;if(!copyin(&b,p+i,1)||b!=(uint8_t)s[i])return false;if(!b)return true;}return false;}
static int file_for_path(uint64_t p){
    if(user_eq(p,"/lib/x86_64-linux-gnu/libc.so.6")||user_eq(p,"/usr/lib/x86_64-linux-gnu/libc.so.6")||user_eq(p,"/lib64/libc.so.6")||user_eq(p,"/lib/libc.so.6"))return 2;
    if(user_eq(p,"/lib64/ld-linux-x86-64.so.2")||user_eq(p,"/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2"))return 1;
    if(user_eq(p,fixture_program()))return 0;
    if(tool!=TOOL_ECHO&&user_eq(p,"/usr/bin/echo"))return 3;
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
static long fixture_dispatch(uint64_t nr,uint64_t a,uint64_t b,uint64_t c,uint64_t d,uint64_t e,uint64_t f){
    selected=native_user_fixture_index();
    (void)f;long result=-38;
    switch(nr){
    case 1:return console_write(a,b,c);
    case 20:{if(c>64||b>UINT64_MAX-c*16)return -22;long total=0;for(uint64_t i=0;i<c;i++){uint64_t vec[2];if(!copyin(vec,b+i*16,16))return -14;long k=console_write(a,vec[0],vec[1]);if(k<0)return k;total+=k;}return total;}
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
        /* Full, aligned spans only. For file mappings, never choose a huge
           leaf for bytes beyond the actual file, including a partial tail. */
        uint64_t eligible=anon?b:modules[file].n-f;
        if(eligible>b)eligible=b;
        for(uint64_t x=start;x<start+size;){
            uint64_t offset=x-start;
            if(!fixed&&eligible>=offset&&eligible-offset>=HUGE&&size-offset>=HUGE&&map_large(x,(unsigned)c)){x+=HUGE;continue;}
            if(!map_page_replace(x,(unsigned)c,fixed))return -12;
            x+=P;
        }
        if(file>=0){
            uint64_t available=modules[file].n-f;if(available>b)available=b;
            if(!load_copy(start,modules[file].data+f,(size_t)available))return -14;
        }
        if(!fixed)mmap_next=start+size;
        return (long)start;}
    case 11:{
        if((a&(P-1))||!b||a<MMAP_MIN||a>=MMAP_MAX||b>MMAP_MAX-a)return -22;
        uint64_t end=a+b;
        for(uint64_t x=a;x<end;){
            uint64_t *d=pde(x);
            if(d&&(*d&PS)&&!(x&(HUGE-1))&&end-x>=HUGE){*d=0;__asm__ volatile("invlpg (%0)"::"r"(x):"memory");x+=HUGE;continue;}
            bool large;uint64_t mapped=leaf(x,&large);
            uint64_t *p=pte(x,false);
            if(mapped&&large&&!p)return -12;
            if(p)*p=0;
            __asm__ volatile("invlpg (%0)"::"r"(x):"memory");x+=P;
        }
        return 0;}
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
        for(uint64_t x=a;x<end;x+=P){bool large;if(!(leaf(x,&large)&PRESENT))return -12;}
        /* Full large leaves keep their granularity. Preflight only partial
           changes, which must preserve neighboring 4 KiB permissions. */
        for(uint64_t x=a;x<end;){
            uint64_t *d=pde(x);
            if(d&&(*d&PS)&&!(x&(HUGE-1))&&end-x>=HUGE){x+=HUGE;continue;}
            if(!pte(x,false))return -12;
            x+=P;
        }
        uint64_t flags=PRESENT|(c?U:0)|(c&2?W:0)|(c&4?0:NX);
        for(uint64_t x=a;x<end;){
            uint64_t *d=pde(x);
            if(d&&(*d&PS)&&!(x&(HUGE-1))&&end-x>=HUGE){
                *d=(*d&HUGE_MASK)|PS|flags;
                __asm__ volatile("invlpg (%0)"::"r"(x):"memory");x+=HUGE;continue;
            }
            uint64_t *p=pte(x,false);*p=(*p&MASK)|flags;
            __asm__ volatile("invlpg (%0)"::"r"(x):"memory");x+=P;
        }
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
    case 218:if(a&&!mapped_range(a,4,true))return -14;tid_address=a;return (long)(1001+selected);
    case 273:if(b!=24||!mapped_range(a,24,false))return -22;robust_address=a;return 0;
    case 334:return -38; /* rseq unsupported, libc fallback */
    case 318:{
        if(c&~3u||b>4096||!mapped_range(a,(size_t)b,true))return -22;
        for(uint64_t i=0;i<b;){uint64_t v;if(!random64(&v))return i?(long)i:-5;for(unsigned j=0;j<8&&i<b;j++,i++)*user_ptr(a+i,true)=(uint8_t)(v>>(8*j));}
        return (long)b;}
    case 89:case 267:{uint64_t path=nr==89?a:b,dst=nr==89?b:c,n=nr==89?c:d;const char *s=fixture_program();size_t count=strlen(s);if(!user_eq(path,"/proc/self/exe"))return -2;if(n<count)count=(size_t)n;return copyout(dst,s,count)?(long)count:-14;}
    case 302:{if(a>1||c||!d)return -22;uint64_t limit[2]={UINT64_MAX,UINT64_MAX};if(b==3)limit[0]=limit[1]=STACK_MAX-fixture_stack_min();else if(b==7)limit[0]=limit[1]=3;else if(b==4)limit[0]=limit[1]=0;else return -22;return copyout(d,limit,16)?0:-14;}
    case 5:return guest_stat(a,b);
    case 262:{if(d==0x1000&&user_eq(b,""))return guest_stat(a,c);int file=file_for_path(b);return file>=0?stat_file(file,c):-2;}
    case 16:return -25;
    case 221:return fd_file(a)<0?-9:d>5?-22:0;
    case 39:case 186:return (long)(1001+selected);
    case 102:case 104:case 107:case 108:return 1000;
    case 105:case 106:return a==1000?0:-1;
    case 24:return 0;
    case 202:return -38;
    default:break;
    }
    str("NATIVE_DYNAMIC_UNSUPPORTED_SYSCALL ");hex(nr);put(' ');hex(a);put('\n');return result;
}
static void reset_context(void){
    pages=0;table_count=0;huge_maps=huge_splits=0;entry=phdr=heap_base=heap_end=0;mmap_next=MMAP_MIN;
    tid_address=robust_address=0;phnum=0;interp_entry=interp_base=0;output_len=0;
    zero(fdtable,sizeof fdtable);zero(descriptor_flags,sizeof descriptor_flags);zero(file_flags,sizeof file_flags);
    for(unsigned i=0;i<3;i++)stdio_open[i]=true;
    file_flags[1]=file_flags[2]=1;
    const char *name=fixture_program()+9;zero(process_name,sizeof process_name);for(unsigned i=0;i<sizeof(process_name)-1&&name[i];i++)process_name[i]=(uint8_t)name[i];
}
static bool prepare_fixture(struct native_fixture_task *task){
    pool=native_fixture_allocate(fixture_pool_bytes);
    if(!pool){print("Native ELF probe: temporary memory unavailable.\n");return false;}
    print("NATIVE_FIXTURE_TEMP_ALLOC_KIB ");number((uint32_t)(fixture_pool_bytes/1024));print("\n");
    reset_context();
    if(!install_page_root()||!load_elf(modules[0].data,modules[0].n,ELF_MIN,ELF_MAX,true)){print("Native ELF probe: main ELF mapping failed.\n");return false;}
    interp_base=INTERP_MIN;interp_entry=load_elf(modules[1].data,modules[1].n,interp_base,INTERP_MAX,false);
    uint64_t sp=interp_entry?init_stack():0;
    if(!sp){print("Native ELF probe: loader or stack mapping failed.\n");return false;}
    *task=(struct native_fixture_task){root,interp_entry,sp};
    return true;
}
static bool check_output(void){
    const char *expected=fixture_expected();
    size_t n=strlen(expected);
    return output_len==n+1&&output[n]=='\n'&&!memcmp(output,expected,n);
}
static void release_fixture(void){
    if(pool){
        print("NATIVE_FIXTURE_COMMITTED_KIB ");number(pages*4);print("\n");
        zero(pool,(size_t)pages*P);native_fixture_release(pool,fixture_pool_bytes);pool=NULL;
        print("NATIVE_FIXTURE_TEMP_RELEASE_KIB ");number((uint32_t)(fixture_pool_bytes/1024));print("\n");
    }
    zero(&states[selected],sizeof(states[selected]));
}
static bool probe_mode(bool pair){
    if(states[0].m_pool||states[1].m_pool||module_memory)return false;
    tool=TOOL_ECHO;parallel=pair;selected=0;fixture_pool_bytes=pair?POOL_BYTES/2:POOL_BYTES;
    int boot=load_boot_modules();
    if(boot<0||(boot==0&&!load_disk_modules())){
        release_modules();print("Native ELF probe requires the three exact verified Debian files.\n");return false;
    }
    struct native_fixture_task tasks[2]={0};
    struct native_fixture_report report={0};
    unsigned count=pair?2:1;bool ok=true;
    for(unsigned i=0;i<count;i++){selected=i;if(!prepare_fixture(&tasks[i])){ok=false;break;}}
    if(ok){
        selected=0;
        long status=pair?native_user_fixture_run_pair(tasks,fixture_dispatch,&report):
                         native_user_fixture_run(root,tasks[0].ip,tasks[0].stack,fixture_dispatch);
        ok=status==0;
        if(ok&&pair){
            uintptr_t tls[2]={0};
            for(unsigned i=0;i<2;i++){
                selected=i;
                tls[i]=(uintptr_t)user_ptr(report.fs[i],false);
                if(report.result[i]||!report.ticks[i]||!tls[i]||!check_output())ok=false;
                print("NATIVE_FIXTURE_PAIR_TASK ");number(i+1);print(" TICKS ");number(report.ticks[i]);print("\n");
            }
            if(tls[0]==tls[1])ok=false;
        }else if(ok)ok=check_output();
    }
    for(unsigned i=count;i>0;i--){selected=i-1;release_fixture();}
    selected=0;release_modules();parallel=false;
    if(ok)print(pair?"NATIVE_REAL_KERNEL_DYNAMIC_PAIR_OK\n":"NATIVE_REAL_KERNEL_DYNAMIC_ELF_OK\n");
    return ok;
}
/* Exact original no_std high-address Rust ELF; a constrained diagnostic. */
static bool load_rust_module(void){
    struct exfat_node n;
    if(!disk_system_file("/usr/bin/rust-native-probe",&n)||n.length!=5112)return false;
    module_memory_bytes=(5112+4095)&~(size_t)4095;
    module_memory=native_fixture_allocate(module_memory_bytes);
    if(!module_memory){module_memory_bytes=0;return false;}
    char hash[65];
    if(!exfat_read(&n,0,module_memory,5112)){release_modules();return false;}
    package_digest_hex(module_memory,5112,hash);
    if(!eq(hash,"a066086f08f9fb37612260c20b024e340980210c4c6eba79e85a88024962bff3")){release_modules();return false;}
    print("NATIVE_RUST_VERIFIED_INSTALLED_ELF\n");return true;
}
static uint64_t load_static_rust(const uint8_t *e,size_t n){
    if(n<64||fixture_le32(e)!=0x464c457f||e[4]!=2||e[5]!=1||
       fixture_le16(e+16)!=2||fixture_le16(e+18)!=62||fixture_le16(e+54)!=56)return 0;
    uint64_t ep=fixture_le64(e+24),off=fixture_le64(e+32);unsigned count=fixture_le16(e+56);
    if(!count||count>4||off<64||off>n||count>(n-off)/56)return 0;
    bool entered=false;
    for(unsigned i=0;i<count;i++){
        const uint8_t*p=e+off+i*56;unsigned type=fixture_le32(p),flags=fixture_le32(p+4);
        if(type!=1)return 0;
        uint64_t foff=fixture_le64(p+8),va=fixture_le64(p+16),files=fixture_le64(p+32),mem=fixture_le64(p+40);
        if(va<ELF_MIN||va>=ELF_MAX||!(flags&4)||(flags&~7u)||(flags&3)==3||
           !mem||files>mem||foff>n||files>n-foff||mem>ELF_MAX-va||(foff&4095)!=(va&4095))return 0;
        unsigned prot=1|(flags&2?2:0)|(flags&1?4:0);
        for(uint64_t a=va&~(uint64_t)(P-1);a<va+mem;a+=P)if(!map_page(a,prot))return 0;
        if(!load_copy(va,e+foff,(size_t)files))return 0;
        if((flags&1)&&ep>=va&&ep-va<files)entered=true;
    }
    return entered?ep:0;
}
static long rust_dispatch(uint64_t nr,uint64_t a,uint64_t b,uint64_t c,uint64_t d,uint64_t e,uint64_t f){
    (void)d;(void)e;(void)f;
    return nr==1?console_write(a,b,c):-38;
}
bool native_rust_probe(void){
    if(states[0].m_pool||states[1].m_pool||module_memory)return false;
    selected=0;parallel=false;tool=TOOL_ECHO;fixture_pool_bytes=64u*1024u;
    if(!load_rust_module()){print("Native Rust probe requires the exact installed test ELF.\n");return false;}
    pool=native_fixture_allocate(fixture_pool_bytes);
    if(!pool){release_modules();return false;}
    print("NATIVE_FIXTURE_TEMP_ALLOC_KIB ");number((uint32_t)(fixture_pool_bytes/1024));print("\n");
    reset_context();bool ok=false;
    if(install_page_root()){
        uint64_t ip=load_static_rust(module_memory,5112);
        if(ip&&map_page(STACK_MAX-P,3)){
            long status=native_user_fixture_run(root,ip,STACK_MAX-16,rust_dispatch);
            const char expected[]="BASICOS_NATIVE_RUST_CHECKSUM_OK\n";
            ok=status==0&&output_len==sizeof expected-1&&!memcmp(output,expected,output_len);
        }
    }
    release_fixture();release_modules();
    if(ok)print("NATIVE_REAL_KERNEL_RUST_ELF_OK\n");
    return ok;
}
bool native_tools_probe(void){
    if(states[0].m_pool||states[1].m_pool||module_memory)return false;
    parallel=false;selected=0;fixture_pool_bytes=POOL_BYTES/2;
    bool all=true;
    for(tool=TOOL_WC;tool<=TOOL_OD;tool++){
        struct native_fixture_task t={0};bool ok=false;
        if(load_tool_modules()&&prepare_fixture(&t)){
            long status=native_user_fixture_run(root,t.ip,t.stack,fixture_dispatch);
            ok=status==0&&check_output();
        }
        release_fixture();release_modules();
        print(ok?"NATIVE_REAL_KERNEL_READONLY_TOOL_OK ":"NATIVE_REAL_KERNEL_READONLY_TOOL_FAIL ");print(fixture_program());print("\n");
        if(!ok){all=false;break;}
    }
    tool=TOOL_ECHO;return all;
}
extern const uint8_t native_huge_start[],native_huge_end[],native_huge_write_fault_start[],native_huge_write_fault_end[];
extern const uint8_t native_huge_read_fault_start[],native_huge_read_fault_end[];
bool native_huge_probe(void){
    if(states[0].m_pool||states[1].m_pool||module_memory)return false;
    tool=TOOL_ECHO;parallel=false;selected=0;fixture_pool_bytes=POOL_BYTES/2;
    /* Temporary data only: simulate a complete 2 MiB file and a tiny file.
       Both mappings go through the real private file mmap dispatch. */
    module_memory_bytes=HUGE;module_memory=native_fixture_allocate(module_memory_bytes);
    if(!module_memory)return false;
    zero(module_memory,HUGE);module_memory[0]=0x1a;module_memory[HUGE-1]=0x3c;
    static const uint8_t tiny_file[]={0x5c};
    modules[0]=(struct fixture_file){module_memory,HUGE};
    modules[1]=(struct fixture_file){tiny_file,sizeof tiny_file};
    pool=native_fixture_allocate(fixture_pool_bytes);
    if(!pool){release_modules();zero(modules,sizeof modules);return false;}
    reset_context();
    fdtable[0].used=true;fdtable[0].file=0;fdtable[1].used=true;fdtable[1].file=1;
    bool ok=false,large=false;
    if(install_page_root()&&map_page(ELF_MIN,5)&&map_page(STACK_MAX-P,3)){
        /* Align within already reserved diagnostic memory; normal mmap
           never wastes padding and falls back when not naturally aligned. */
        uintptr_t pos=(uintptr_t)pool+(size_t)pages*P;
        pages+=(unsigned)(((0-pos)&(HUGE-1))/P);
        if(load_copy(ELF_MIN,native_huge_start,(size_t)(native_huge_end-native_huge_start))){
            long status=native_user_fixture_run(root,ELF_MIN,STACK_MAX-16,fixture_dispatch);
            uint64_t first=leaf(MMAP_MIN,&large);
            bool small_first=!large&&(first&(PRESENT|U|W))==(PRESENT|U|W);
            uint64_t ro=leaf(MMAP_MIN+P,&large);
            bool readonly=!large&&(ro&(PRESENT|U|W))==(PRESENT|U);
            bool absent=!leaf(MMAP_MIN+2*P,&large);
            uint8_t *last=user_ptr(MMAP_MIN+HUGE-1,false),*small=user_ptr(MMAP_MIN+HUGE,false);
            bool small_leaf=false;uint64_t small_pte=leaf(MMAP_MIN+HUGE,&small_leaf);
            ok=status==0&&huge_maps==1&&huge_splits==1&&small_first&&readonly&&absent&&
                last&&*last==0x7b&&small&&*small==0x5c&&!small_leaf&&(small_pte&(PRESENT|U|W))==(PRESENT|U)&&
                module_memory[0]==0x1a&&module_memory[HUGE-1]==0x3c;
            if(ok&&load_copy(ELF_MIN,native_huge_write_fault_start,(size_t)(native_huge_write_fault_end-native_huge_write_fault_start)))
                ok=native_user_fixture_run(root,ELF_MIN,STACK_MAX-16,fixture_dispatch)==-11;
            else ok=false;
            if(ok&&load_copy(ELF_MIN,native_huge_read_fault_start,(size_t)(native_huge_read_fault_end-native_huge_read_fault_start)))
                ok=native_user_fixture_run(root,ELF_MIN,STACK_MAX-16,fixture_dispatch)==-11;
            else ok=false;
            if(ok)print("NATIVE_MMU_2M_FILE_MAP_SPLIT_4K_SMALL_FILE_PROTECTION_OK\n");
        }
    }
    release_fixture();release_modules();zero(modules,sizeof modules);return ok;
}
bool native_elf_probe(void){return probe_mode(false);}
bool native_elf_parallel_probe(void){return probe_mode(true);}
#else
bool native_huge_probe(void){print("Native huge pages probe requires x86-64.\n");return false;}
bool native_tools_probe(void){print("Native tools probe requires x86-64.\n");return false;}
bool native_rust_probe(void){print("Native Rust probe requires x86-64.\n");return false;}
bool native_elf_parallel_probe(void){print("Native ELF probe requires x86-64.\n");return false;}
bool native_elf_probe(void){print("Native ELF probe requires x86-64.\n");return false;}
#endif

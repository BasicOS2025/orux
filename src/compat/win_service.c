/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "win_state.h"
#include "win_service.h"

enum { MANAGER=1, OPEN, CREATE, CONFIGURE, QUERY, CONFIGURE_EXTRA, QUERY_EXTRA, DELETE, CLOSE };
enum {
    DENIED=5, BAD_HANDLE=6, NO_MEMORY=8, NOT_SUPPORTED=50, BAD_ARGUMENT=87, SMALL_BUFFER=122,
    DOES_NOT_EXIST=1060, MARKED_FOR_DELETE=1072, ALREADY_EXISTS=1073
};
enum { CONNECT=1, CREATE_SERVICE=2, QUERY_CONFIG=1, CHANGE_CONFIG=2, DELETE_ACCESS=0x10000 };
enum { MAX_SERVICES=8, MAX_HANDLES=32, SCM_BASE=0x30000, MANAGER_HANDLE=MAX_SERVICES+1 };
enum { SCM_ACCESS=0xf003f, SERVICE_ACCESS=0xf01ff };

struct service {
    bool used, deleted, delayed, noncrash;
    uint32_t type, start, control;
    uint16_t name[64], path[260], group[64], dependencies[128], account[96], display[96], description[192];
};
struct handle { unsigned object, rights; };
static struct service services[MAX_SERVICES] WIN_PROCESS_STATE;
static struct handle handles[MAX_HANDLES] WIN_PROCESS_STATE;
static const struct { const char *name; unsigned arity; } exports[]={
    [MANAGER]={"OpenSCManagerW",3}, [OPEN]={"OpenServiceW",3},
    [CREATE]={"CreateServiceW",13}, [CONFIGURE]={"ChangeServiceConfigW",11},
    [QUERY]={"QueryServiceConfigW",4}, [CONFIGURE_EXTRA]={"ChangeServiceConfig2W",3},
    [QUERY_EXTRA]={"QueryServiceConfig2W",5}, [DELETE]={"DeleteService",1},
    [CLOSE]={"CloseServiceHandle",1}
};

unsigned win_service_import(const char *name) {
    for (unsigned i=1;i<sizeof(exports)/sizeof(*exports);++i) if (eq(exports[i].name,name)) return i;
    return 0;
}
unsigned win_service_arity(unsigned id) { return exports[id].arity; }
void win_service_reset(void) {
    memset(services,0,sizeof(services));
    memset(handles,0,sizeof(handles));
}
static unsigned fail(uint32_t *error,unsigned code) { *error=code; return 0; }
static uint8_t *ptr(const struct win_guest *guest,uint64_t address,size_t bytes) {
    return address?guest->memory(guest->context,address,bytes):NULL;
}
static uint64_t read_word(const uint8_t *p,unsigned word) {
    uint64_t value=le32(p);
    if (word==8) value|=(uint64_t)le32(p+4)<<32;
    return value;
}
static void store(uint8_t *p,uint64_t value,unsigned bytes) {
    for (unsigned i=0;i<bytes;++i) p[i]=(uint8_t)(value>>(8*i));
}
static bool read_text(const struct win_guest *guest,uint64_t address,uint16_t *out,unsigned max,bool multi) {
    if (!address) { out[0]=0; if (multi) out[1]=0; return true; }
    bool previous_zero=false;
    for (unsigned i=0;i<max;++i) {
        if (address>UINT64_MAX-2*i) return false;
        const uint8_t *in=win_guest_input(guest,address+2*i,2);
        if (!in) return false;
        out[i]=le16(in);
        if (!out[i]&&(!multi||previous_zero)) return true;
        previous_zero=!out[i];
    }
    return false;
}
#define TEXT(guest,address,field) read_text(guest,address,field,sizeof(field)/sizeof(*(field)),false)
static unsigned lower(unsigned code) { return code>='A'&&code<='Z'?code+('a'-'A'):code; }
static bool same(const uint16_t *a,const uint16_t *b) {
    while (*a&&lower(*a)==lower(*b)) { ++a; ++b; }
    return lower(*a)==lower(*b);
}
static bool empty_text(const struct win_guest *guest,uint64_t address) {
    const uint8_t *text=win_guest_input(guest,address,2);
    return !address||(text&&!le16(text));
}
static struct handle *lookup(uint64_t value) {
    if (value<SCM_BASE||value>=SCM_BASE+MAX_HANDLES) return NULL;
    struct handle *entry=&handles[value-SCM_BASE];
    return entry->object?entry:NULL;
}
static unsigned available_handle(void) {
    for (unsigned i=0;i<MAX_HANDLES;++i) if (!handles[i].object) return i;
    return MAX_HANDLES;
}
static unsigned rights(uint32_t requested,unsigned allowed) {
    if (requested&0x12000000) requested=(requested&~0x12000000u)|allowed;
    if (requested&0x80000000) requested=(requested&~0x80000000u)|1;
    if (requested&0x40000000) requested=(requested&~0x40000000u)|2;
    return requested;
}
static uint64_t open_handle(unsigned object,unsigned requested,unsigned allowed,uint32_t *error) {
    if (requested&~allowed) return fail(error,DENIED);
    unsigned i=available_handle();
    if (i==MAX_HANDLES) return fail(error,NO_MEMORY);
    handles[i]=(struct handle){object,requested};
    return SCM_BASE+i;
}
static void close_handle(struct handle *entry) {
    unsigned object=entry->object;
    *entry=(struct handle){0};
    if (object==MANAGER_HANDLE||!services[object-1].deleted) return;
    for (unsigned i=0;i<MAX_HANDLES;++i) if (handles[i].object==object) return;
    services[object-1]=(struct service){0};
}
static void local_system(uint16_t account[96]) {
    static const char name[]="LocalSystem";
    for (unsigned i=0;i<sizeof(name);++i) account[i]=(uint8_t)name[i];
}
static bool valid_config(const struct service *service) {
    return (service->type==0x10||service->type==0x20||service->type==0x110||service->type==0x120)&&
        service->start>=2&&service->start<=4&&service->control<=3;
}
static uint64_t manager_call(unsigned id,const struct handle *entry,const struct win_guest *guest,
                             const uint64_t *a,uint32_t *error) {
    uint16_t name[64];
    unsigned required=id==CREATE?CREATE_SERVICE:CONNECT;
    if (!(entry->rights&required)) return fail(error,DENIED);
    if (!TEXT(guest,a[1],name)||!name[0]) return fail(error,BAD_ARGUMENT);
    unsigned free_index=MAX_SERVICES;
    for (unsigned i=0;i<MAX_SERVICES;++i) {
        if (!services[i].used) {
            if (free_index==MAX_SERVICES) free_index=i;
        } else if (same(services[i].name,name)) {
            if (services[i].deleted) return fail(error,MARKED_FOR_DELETE);
            if (id==CREATE) return fail(error,ALREADY_EXISTS);
            return open_handle(i+1,rights((uint32_t)a[2],SERVICE_ACCESS),SERVICE_ACCESS,error);
        }
    }
    if (id==OPEN) return fail(error,DOES_NOT_EXIST);
    if (free_index==MAX_SERVICES) return fail(error,NO_MEMORY);
    struct service service={.used=true,.type=(uint32_t)a[4],.start=(uint32_t)a[5],.control=(uint32_t)a[6]};
    uint8_t *tag=a[9]?ptr(guest,a[9],4):NULL;
    for (unsigned i=0;name[i];++i) if (name[i]=='\\'||name[i]=='/') return fail(error,BAD_ARGUMENT);
    if (!valid_config(&service)||(a[9]&&!tag)||!TEXT(guest,a[7],service.path)||!service.path[0]||
        !TEXT(guest,a[2],service.display)||!TEXT(guest,a[8],service.group)||
        !read_text(guest,a[10],service.dependencies,128,true)||!TEXT(guest,a[11],service.account))
        return fail(error,BAD_ARGUMENT);
    if (!empty_text(guest,a[12])) return fail(error,NOT_SUPPORTED);
    if (!service.account[0]) local_system(service.account);
    if (!service.display[0]) {
        for (unsigned i=0;name[i];++i) service.display[i]=name[i];
    }
    for (unsigned i=0;name[i];++i) service.name[i]=name[i];
    uint64_t result=open_handle(free_index+1,rights((uint32_t)a[3],SERVICE_ACCESS),SERVICE_ACCESS,error);
    if (!result) return 0;
    services[free_index]=service;
    if (tag) store(tag,0,4);
    return result;
}
static unsigned change_config(struct service *service,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    struct service next=*service;
    if ((uint32_t)a[1]!=UINT32_MAX) next.type=(uint32_t)a[1];
    if ((uint32_t)a[2]!=UINT32_MAX) next.start=(uint32_t)a[2];
    if ((uint32_t)a[3]!=UINT32_MAX) next.control=(uint32_t)a[3];
    uint8_t *tag=a[6]?ptr(guest,a[6],4):NULL;
    if (!valid_config(&next)||(a[6]&&!tag)||
        (a[4]&&(!TEXT(guest,a[4],next.path)||!next.path[0]))||
        (a[5]&&!TEXT(guest,a[5],next.group))||
        (a[7]&&!read_text(guest,a[7],next.dependencies,128,true))||
        (a[8]&&!TEXT(guest,a[8],next.account))||
        (a[10]&&(!TEXT(guest,a[10],next.display)||!next.display[0]))) return fail(error,BAD_ARGUMENT);
    if (!empty_text(guest,a[9])) return fail(error,NOT_SUPPORTED);
    if (!next.account[0]) local_system(next.account);
    *service=next;
    if (tag) store(tag,0,4);
    return 1;
}
static unsigned text_bytes(const uint16_t *text,bool multi) {
    unsigned length=0;
    for (;;) {
        if (!text[length++]&&(!multi||(length>=2&&!text[length-2]))) return 2*length;
    }
}
static void write_text(uint8_t *out,const uint16_t *text,unsigned length) {
    for (unsigned i=0;i<length/2;++i) store(out+2*i,text[i],2);
}
static uint8_t *query_output(const struct win_guest *guest,const uint64_t *a,unsigned index,
                             unsigned size,uint32_t *error) {
    uint8_t *needed=ptr(guest,a[index+2],4);
    if (!needed) { fail(error,BAD_ARGUMENT); return NULL; }
    store(needed,size,4);
    if ((uint32_t)a[index+1]<size) { fail(error,SMALL_BUFFER); return NULL; }
    uint8_t *out=ptr(guest,a[index],size);
    if (!out) fail(error,BAD_ARGUMENT);
    return out;
}
static unsigned query_config(const struct service *service,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    unsigned word=guest->word, head=word==8?64:36;
    const uint16_t *const fields[]={service->path,service->group,service->dependencies,service->account,service->display};
    unsigned offsets[]={word==8?16:12,word==8?24:16,word==8?40:24,word==8?48:28,word==8?56:32};
    unsigned sizes[5], bytes=head;
    for (unsigned i=0;i<5;++i) { sizes[i]=text_bytes(fields[i],i==2); bytes+=sizes[i]; }
    uint8_t *out=query_output(guest,a,1,bytes,error);
    if (!out) return 0;
    memset(out,0,head);
    store(out,service->type,4); store(out+4,service->start,4); store(out+8,service->control,4);
    unsigned position=head;
    for (unsigned i=0;i<5;++i) {
        store(out+offsets[i],a[1]+position,word);
        write_text(out+position,fields[i],sizes[i]);
        position+=sizes[i];
    }
    return 1;
}
static unsigned extra_config(unsigned id,struct service *service,const struct win_guest *guest,
                              const uint64_t *a,uint32_t *error) {
    unsigned level=(uint32_t)a[1], word=guest->word;
    if (level!=1&&level!=3&&level!=4) return fail(error,NOT_SUPPORTED);
    if (id==CONFIGURE_EXTRA) {
        const uint8_t *info=win_guest_input(guest,a[2],level==1?word:4);
        if (!info) return fail(error,BAD_ARGUMENT);
        if (level==1) {
            uint64_t address=read_word(info,word);
            if (!address) return 1;
            uint16_t description[192]={0};
            if (!TEXT(guest,address,description)) return fail(error,BAD_ARGUMENT);
            memcpy(service->description,description,sizeof(description));
        } else if (level==3) service->delayed=le32(info)!=0;
        else service->noncrash=le32(info)!=0;
        return 1;
    }
    unsigned size=level==1?text_bytes(service->description,false):0;
    uint8_t *out=query_output(guest,a,2,level==1?word+size:4,error);
    if (!out) return 0;
    if (level==1) {
        store(out,a[2]+word,word);
        write_text(out+word,service->description,size);
    } else store(out,level==3?service->delayed:service->noncrash,4);
    return 1;
}
uint64_t win_service_call(unsigned id,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    if (id==MANAGER) {
        static const uint16_t active[]={ 's','e','r','v','i','c','e','s','a','c','t','i','v','e',0 };
        uint16_t database[32];
        if (!empty_text(guest,a[0])) return fail(error,NOT_SUPPORTED);
        if (!TEXT(guest,a[1],database)||(*database&&!same(active,database))) return fail(error,BAD_ARGUMENT);
        return open_handle(MANAGER_HANDLE,rights((uint32_t)a[2],SCM_ACCESS)|CONNECT,SCM_ACCESS,error);
    }
    struct handle *entry=lookup(a[0]);
    if (!entry) return fail(error,BAD_HANDLE);
    if (id==CLOSE) { close_handle(entry); return 1; }
    bool manager=entry->object==MANAGER_HANDLE;
    if ((id==CREATE||id==OPEN)!=manager) return fail(error,BAD_HANDLE);
    if (manager) return manager_call(id,entry,guest,a,error);
    struct service *service=&services[entry->object-1];
    unsigned required=id==DELETE?DELETE_ACCESS:id==QUERY||id==QUERY_EXTRA?QUERY_CONFIG:CHANGE_CONFIG;
    if (!(entry->rights&required)) return fail(error,DENIED);
    if (service->deleted&&required!=QUERY_CONFIG) return fail(error,MARKED_FOR_DELETE);
    if (id==DELETE) { service->deleted=true; return 1; }
    if (id==CONFIGURE) return change_config(service,guest,a,error);
    if (id==QUERY) return query_config(service,guest,a,error);
    return extra_config(id,service,guest,a,error);
}

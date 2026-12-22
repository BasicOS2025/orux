/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "win_state.h"
#include "win_iocp.h"
#include "win_job.h"

enum { CREATE_JOB=1, OPEN_JOB, ASSIGN_JOB, IS_IN_JOB, QUERY_JOB, SET_JOB, TERMINATE_JOB };
enum { MISSING=2, DENIED=5, BAD_HANDLE=6, NO_MEMORY=8, UNSUPPORTED=50, BAD_ARGUMENT=87,
       BAD_LENGTH=24, ALREADY_EXISTS=183 };
enum { BASIC_LIMITS=2, PROCESS_IDS=3, ASSOCIATE_PORT=7, EXTENDED_LIMITS=9 };
enum { ACTIVE_PROCESS=0x8, KILL_ON_CLOSE=0x2000, MSG_NEW_PROCESS=6 };
enum { ASSIGN_ACCESS=1, SET_ACCESS=2, QUERY_ACCESS=4, TERMINATE_ACCESS=8,
       WAIT_ACCESS=0x100000, ALL_ACCESS=0x1f003f };
enum { JOBS=16, HANDLES=32, HANDLE_BASE=0x54000000, NAME_UNITS=260 };
static const struct { const char *name; unsigned arity; } imports[]={
    [CREATE_JOB]={"CreateJobObjectW",2},[OPEN_JOB]={"OpenJobObjectW",3},
    [ASSIGN_JOB]={"AssignProcessToJobObject",2},[IS_IN_JOB]={"IsProcessInJob",3},
    [QUERY_JOB]={"QueryInformationJobObject",5},[SET_JOB]={"SetInformationJobObject",4},
    [TERMINATE_JOB]={"TerminateJobObject",2}
};

struct job {
    unsigned references, limit_flags, process_limit;
    uint64_t port, port_key;
    bool signaled;
    uint16_t name[NAME_UNITS];
};
struct job_handle {
    uint64_t handle;
    unsigned job, access;
};
static struct job jobs[JOBS] WIN_PROCESS_STATE;
static struct job_handle handles[HANDLES] WIN_PROCESS_STATE;
static unsigned membership WIN_PROCESS_STATE;
static uint32_t next_handle WIN_PROCESS_STATE;

unsigned win_job_import(const char *name) {
    for (unsigned i=1;i<sizeof(imports)/sizeof(*imports);++i)
        if (eq(name,imports[i].name)) return i;
    return 0;
}
unsigned win_job_arity(unsigned id) { return imports[id].arity; }
void win_job_reset(void) {
    memset(jobs,0,sizeof(jobs));
    memset(handles,0,sizeof(handles));
    membership=0;
    next_handle=HANDLE_BASE;
}
static uint64_t fail(uint32_t *error,unsigned code) { *error=code; return 0; }
static uint8_t *ptr(const struct win_guest *guest,uint64_t address,size_t size) {
    return address?guest->memory(guest->context,address,size):NULL;
}
static void put(uint8_t *p,uint64_t value,unsigned size) {
    for (unsigned i=0;i<size;++i) p[i]=(uint8_t)(value>>(8*i));
}
static uint64_t get(const uint8_t *p,unsigned size) {
    return le32(p)|(size==8?(uint64_t)le32(p+4)<<32:0);
}
static bool read_name(const struct win_guest *guest,uint64_t address,uint16_t name[NAME_UNITS]) {
    if (!address) return true;
    unsigned length=0;
    for (;length<NAME_UNITS;++length) {
        unsigned offset=length*2;
        if (address>UINT64_MAX-offset) return false;
        const uint8_t *p=win_guest_input(guest,address+offset,2);
        if (!p) return false;
        name[length]=le16(p);
        if (!name[length]) break;
        if (name[length]<32) return false;
    }
    if (!length||length==NAME_UNITS) return false;
    static const uint16_t local[]={'L','o','c','a','l','\\'};
    unsigned prefix=length>=6&&!memcmp(name,local,sizeof(local))?6:0;
    if (prefix==length) return false;
    for (unsigned i=prefix;i<length;++i)
        if (name[i]=='\\'||name[i]=='/') return false;
    if (prefix) {
        length-=prefix;
        memmove(name,name+prefix,length*2);
        memset(name+length,0,(NAME_UNITS-length)*2);
    }
    return true;
}
static bool live(unsigned index) { return jobs[index-1].references||membership==index; }
static unsigned find_job(const uint16_t name[NAME_UNITS]) {
    if (!name[0]) return 0;
    for (unsigned i=1;i<=JOBS;++i)
        if (live(i)&&!memcmp(jobs[i-1].name,name,sizeof(jobs[0].name))) return i;
    return 0;
}
static struct job_handle *find_handle(uint64_t handle) {
    if (handle<HANDLE_BASE||handle>=next_handle) return NULL;
    for (unsigned i=0;i<HANDLES;++i)
        if (handles[i].handle==handle) return &handles[i];
    return NULL;
}
static struct job_handle *free_handle(void) {
    if (next_handle==INT32_MAX) return NULL;
    for (unsigned i=0;i<HANDLES;++i)
        if (!handles[i].handle) return &handles[i];
    return NULL;
}
static uint64_t add_handle(struct job_handle *handle,unsigned job,unsigned access) {
    ++jobs[job-1].references;
    *handle=(struct job_handle){next_handle++,job,access};
    return handle->handle;
}
static void end_job(unsigned index,uint32_t code,struct win_job_exit *exit) {
    struct job *job=&jobs[index-1];
    job->signaled=true;
    if (index==membership) {
        membership=0;
        *exit=(struct win_job_exit){true,code};
    }
}
bool win_job_close(uint64_t value,struct win_job_exit *exit) {
    struct job_handle *handle=find_handle(value);
    if (!handle) return false;
    unsigned index=handle->job;
    *handle=(struct job_handle){0};
    struct job *job=&jobs[index-1];
    if (!--job->references) {
        if (job->limit_flags&KILL_ON_CLOSE) end_job(index,0xc000013au,exit);
        if (!live(index)) *job=(struct job){0};
    }
    return true;
}
unsigned win_job_waitable(uint64_t value,bool *ready,uint32_t *error) {
    const struct job_handle *handle=find_handle(value);
    if (!handle) { *error=BAD_HANDLE; return 0; }
    if (!(handle->access&WAIT_ACCESS)) { *error=DENIED; return 0; }
    *ready=jobs[handle->job-1].signaled;
    return handle->job;
}
static uint64_t create(const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    if (a[0]) return fail(error,UNSUPPORTED);
    uint16_t name[NAME_UNITS]={0};
    if (!read_name(guest,a[1],name)) return fail(error,BAD_ARGUMENT);
    struct job_handle *handle=free_handle();
    if (!handle) return fail(error,NO_MEMORY);
    unsigned index=find_job(name);
    if (index) {
        *error=ALREADY_EXISTS;
        return add_handle(handle,index,ALL_ACCESS);
    }
    for (index=1;index<=JOBS&&live(index);++index) {}
    if (index>JOBS) return fail(error,NO_MEMORY);
    jobs[index-1]=(struct job){0};
    memcpy(jobs[index-1].name,name,sizeof(jobs[0].name));
    *error=0;
    return add_handle(handle,index,ALL_ACCESS);
}
static uint64_t open_named(const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    uint16_t name[NAME_UNITS]={0};
    if (!a[2]||!read_name(guest,a[2],name)) return fail(error,BAD_ARGUMENT);
    unsigned index=find_job(name);
    if (!index) return fail(error,MISSING);
    unsigned access=(uint32_t)a[0];
    if (access&0x10000000u) access=(access&~0x10000000u)|ALL_ACCESS;
    if (access&0x80000000u) access=(access&~0x80000000u)|0x20000u|QUERY_ACCESS;
    if (access&0x40000000u) access=(access&~0x40000000u)|0x20000u|ASSIGN_ACCESS|SET_ACCESS|TERMINATE_ACCESS;
    if (access&0x20000000u) access=(access&~0x20000000u)|0x20000u|WAIT_ACCESS;
    if (access&~ALL_ACCESS) return fail(error,DENIED);
    struct job_handle *handle=free_handle();
    return handle?add_handle(handle,index,access):fail(error,NO_MEMORY);
}
static bool own_process(const struct win_guest *guest,uint64_t handle) {
    return handle==(guest->word==8?UINT64_MAX:UINT32_MAX);
}
static uint64_t is_member(const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    if (!own_process(guest,a[0])) return fail(error,BAD_HANDLE);
    const struct job_handle *handle=a[1]?find_handle(a[1]):NULL;
    if (a[1]&&!handle) return fail(error,BAD_HANDLE);
    if (handle&&!(handle->access&QUERY_ACCESS)) return fail(error,DENIED);
    uint8_t *output=ptr(guest,a[2],4);
    if (!output) return fail(error,BAD_ARGUMENT);
    put(output,handle?membership==handle->job:membership!=0,4);
    return 1;
}
static uint64_t assign(const struct win_guest *guest,unsigned index,uint64_t process,uint32_t *error) {
    if (!own_process(guest,process)) return fail(error,BAD_HANDLE);
    if (membership) return fail(error,DENIED);
    struct job *job=&jobs[index-1];
    unsigned ticket;
    if (!win_iocp_reserve(job->port,job->port_key,guest->pid,&ticket)) return fail(error,NO_MEMORY);
    membership=index;
    win_iocp_finish(job->port,ticket,0,MSG_NEW_PROCESS,true);
    return 1;
}
static unsigned limits_size(const struct win_guest *guest,unsigned type) {
    if (type==BASIC_LIMITS) return guest->word==8?64:48;
    if (type==EXTENDED_LIMITS) return guest->word==8?144:112;
    return 0;
}
static uint64_t query(const struct win_guest *guest,unsigned index,const uint64_t *a,uint32_t *error) {
    unsigned type=(uint32_t)a[1], size=limits_size(guest,type);
    const struct job *job=&jobs[index-1];
    if (type==PROCESS_IDS) size=8+guest->word;
    if (!size) return fail(error,UNSUPPORTED);
    if ((uint32_t)a[3]<size) return fail(error,BAD_LENGTH);
    uint8_t *output=ptr(guest,a[2],size);
    uint8_t *returned=a[4]?ptr(guest,a[4],4):NULL;
    if (!output||(a[4]&&!returned)) return fail(error,BAD_ARGUMENT);
    memset(output,0,size);
    if (type==PROCESS_IDS) {
        if (membership==index) {
            put(output,1,4); put(output+4,1,4); put(output+8,guest->pid,guest->word);
        }
    } else {
        put(output+16,job->limit_flags,4);
        put(output+(guest->word==8?40:28),job->process_limit,4);
    }
    if (returned) put(returned,size,4);
    return 1;
}
static uint64_t set(const struct win_guest *guest,unsigned index,const uint64_t *a,uint32_t *error) {
    struct job *job=&jobs[index-1];
    unsigned type=(uint32_t)a[1], size=limits_size(guest,type);
    if (type==ASSOCIATE_PORT) size=2*guest->word;
    if (!size) return fail(error,UNSUPPORTED);
    if ((uint32_t)a[3]!=size) return fail(error,BAD_LENGTH);
    const uint8_t *input=win_guest_input(guest,a[2],size);
    if (!input) return fail(error,BAD_ARGUMENT);
    if (type==ASSOCIATE_PORT) {
        uint64_t handle=get(input+guest->word,guest->word);
        if (!win_iocp_valid(handle)) return fail(error,BAD_HANDLE);
        if (job->port) return fail(error,BAD_ARGUMENT);
        uint64_t key=get(input,guest->word);
        unsigned ticket=0;
        if (membership==index&&!win_iocp_reserve(handle,key,guest->pid,&ticket)) return fail(error,NO_MEMORY);
        job->port=handle;
        job->port_key=key;
        win_iocp_finish(handle,ticket,0,MSG_NEW_PROCESS,true);
        return 1;
    }
    unsigned flags=le32(input+16);
    if (flags&~(ACTIVE_PROCESS|(type==EXTENDED_LIMITS?KILL_ON_CLOSE:0)))
        return fail(error,UNSUPPORTED);
    unsigned limit=flags&ACTIVE_PROCESS?le32(input+(guest->word==8?40:28)):0;
    if ((flags&ACTIVE_PROCESS)&&!limit) return fail(error,BAD_ARGUMENT);
    if (type==BASIC_LIMITS) flags|=job->limit_flags&KILL_ON_CLOSE;
    job->limit_flags=flags;
    job->process_limit=limit;
    return 1;
}
uint64_t win_job_call(unsigned id,const struct win_guest *guest,const uint64_t *a,
                      uint32_t *error,struct win_job_exit *exit) {
    if (id==CREATE_JOB) return create(guest,a,error);
    if (id==OPEN_JOB) return open_named(guest,a,error);
    if (id==IS_IN_JOB) return is_member(guest,a,error);
    if (id==QUERY_JOB&&!a[0]) return membership?query(guest,membership,a,error):fail(error,DENIED);
    const struct job_handle *handle=find_handle(a[0]);
    if (!handle) return fail(error,BAD_HANDLE);
    unsigned required=id==ASSIGN_JOB?ASSIGN_ACCESS:id==QUERY_JOB?QUERY_ACCESS:id==SET_JOB?SET_ACCESS:TERMINATE_ACCESS;
    if (!(handle->access&required)) return fail(error,DENIED);
    unsigned index=handle->job;
    if (id==ASSIGN_JOB) return assign(guest,index,a[1],error);
    if (id==QUERY_JOB) return query(guest,index,a,error);
    if (id==SET_JOB) return set(guest,index,a,error);
    end_job(index,(uint32_t)a[1],exit);
    return 1;
}

unsigned win_job_handle_count(void) {
    unsigned count=0;
    for (unsigned i=0;i<sizeof(handles)/sizeof(*handles);i++) {
        count+=handles[i].handle!=0;
    }
    return count;
}

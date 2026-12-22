/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "win_state.h"
#include "win_sync.h"
#include "win_job.h"
#include "win_map.h"

enum {
    SRW_INIT=1, SRW_EXCLUSIVE, SRW_SHARED, SRW_TRY_EXCLUSIVE, SRW_TRY_SHARED, SRW_RELEASE_EXCLUSIVE,
    SRW_RELEASE_SHARED, CS_INIT, CS_SPIN, CS_INIT_EX, CS_ENTER, CS_TRY, CS_LEAVE, CS_DELETE,
    EVENT_CREATE, EVENT_SET, EVENT_RESET, SEM_CREATE, SEM_RELEASE, WAIT_ONE, WAIT_MANY, SLEEP, SLEEP_EX,
    MUTEX_CREATE, MUTEX_OPEN, MUTEX_RELEASE, DUPLICATE
};
enum { MISSING=2, DENIED=5, BAD_HANDLE=6, NO_MEMORY=8, NOT_SUPPORTED=50, BAD_ARGS=87,
       EXISTS=183, NOT_OWNER=288, TOO_MANY_POSTS=298 };
enum { MUTEX_MODIFY=1, SYNCHRONIZE=0x100000, MODIFY_STATE=2, MUTEX_ALL=0x1f0001, EVENT_ALL=0x1f0003 };
enum sync_kind { EVENT_OBJECT, SEMAPHORE_OBJECT, MUTEX_OBJECT };
enum { OBJECTS=32, HANDLES=64, BASE=0x40000, HANDLE_STRIDE=4, NAME_WORDS=64 };
enum { MAX_WAIT_MS=2000 };
enum { WAIT_TIMEOUT=258, WAIT_ABANDONED=0x80 };

static const struct { const char *name; unsigned arity; } apis[]={
    [SRW_INIT]={"InitializeSRWLock",1}, [SRW_EXCLUSIVE]={"AcquireSRWLockExclusive",1},
    [SRW_SHARED]={"AcquireSRWLockShared",1}, [SRW_TRY_EXCLUSIVE]={"TryAcquireSRWLockExclusive",1},
    [SRW_TRY_SHARED]={"TryAcquireSRWLockShared",1}, [SRW_RELEASE_EXCLUSIVE]={"ReleaseSRWLockExclusive",1},
    [SRW_RELEASE_SHARED]={"ReleaseSRWLockShared",1}, [CS_INIT]={"InitializeCriticalSection",1},
    [CS_SPIN]={"InitializeCriticalSectionAndSpinCount",2}, [CS_INIT_EX]={"InitializeCriticalSectionEx",3},
    [CS_ENTER]={"EnterCriticalSection",1}, [CS_TRY]={"TryEnterCriticalSection",1},
    [CS_LEAVE]={"LeaveCriticalSection",1}, [CS_DELETE]={"DeleteCriticalSection",1},
    [EVENT_CREATE]={"CreateEventW",4}, [EVENT_SET]={"SetEvent",1}, [EVENT_RESET]={"ResetEvent",1},
    [SEM_CREATE]={"CreateSemaphoreW",4}, [SEM_RELEASE]={"ReleaseSemaphore",3},
    [WAIT_ONE]={"WaitForSingleObject",2}, [WAIT_MANY]={"WaitForMultipleObjects",4},
    [SLEEP]={"Sleep",1}, [SLEEP_EX]={"SleepEx",2},
    [DUPLICATE]={"DuplicateHandle",7}, [MUTEX_CREATE]={"CreateMutexW",3}, [MUTEX_OPEN]={"OpenMutexW",3}, [MUTEX_RELEASE]={"ReleaseMutex",1}
};
static struct sync_object {
    unsigned refs, count, limit;
    uint32_t owner;
    enum sync_kind kind;
    bool manual,abandoned;
    uint16_t name[NAME_WORDS];
} objects[OBJECTS] WIN_PROCESS_STATE;
static struct sync_handle { unsigned object, access; } handles[HANDLES] WIN_PROCESS_STATE;

unsigned win_sync_import(const char *name) {
    for (unsigned i=1;i<sizeof(apis)/sizeof(*apis);++i) if (eq(name,apis[i].name)) return i;
    return 0;
}
unsigned win_sync_arity(unsigned id) { return apis[id].arity; }
void win_sync_reset(void) {
    memset(objects,0,sizeof(objects));
    memset(handles,0,sizeof(handles));
}
void win_sync_thread_exit(uint32_t tid) {
    for (unsigned i=0;i<OBJECTS;++i) {
        struct sync_object *entry=&objects[i];
        if (entry->kind!=MUTEX_OBJECT||entry->owner!=tid) continue;
        entry->count=0;
        entry->owner=0;
        entry->abandoned=true;
    }
}
static uint8_t *ptr(const struct win_guest *guest,uint64_t address,size_t length) {
    return address?guest->memory(guest->context,address,length):NULL;
}
static uint64_t read_word(const uint8_t *data,unsigned word) {
    return le32(data)|(word==8?(uint64_t)le32(data+4)<<32:0);
}
static void store(uint8_t *data,uint64_t value,unsigned bytes) {
    for (unsigned i=0;i<bytes;++i) data[i]=(uint8_t)(value>>(8*i));
}
static bool lock_call(unsigned id,const struct win_guest *guest,uint64_t address,uint64_t *result) {
    unsigned word=guest->word;
    uint8_t *data=ptr(guest,address,word);
    if (!data||(address&(word-1))) return false;
    if (id==SRW_INIT) { store(data,0,word); return true; }
    uint64_t count=read_word(data,word);
    if (id==SRW_RELEASE_EXCLUSIVE) {
        if (count!=1) return false;
        store(data,0,word);
        return true;
    }
    if (id==SRW_RELEASE_SHARED) {
        if (count<2||(count&1)) return false;
        store(data,count-2,word);
        return true;
    }
    bool shared=id==SRW_SHARED||id==SRW_TRY_SHARED;
    bool try=id==SRW_TRY_SHARED||id==SRW_TRY_EXCLUSIVE;
    uint64_t max=word==8?UINT64_MAX:UINT32_MAX;
    bool available=shared?!(count&1)&&count<max-1:count==0;
    if (!available) return try; /* Lock acquisition cannot park and resume interpreted contexts yet. */
    store(data,shared?count+2:1,word);
    *result=1;
    return true;
}
bool win_sync_srw(const struct win_guest *guest,uint64_t address,bool shared,bool acquire) {
    unsigned id=acquire?(shared?SRW_SHARED:SRW_EXCLUSIVE):
                        (shared?SRW_RELEASE_SHARED:SRW_RELEASE_EXCLUSIVE);
    uint64_t result=0;
    return lock_call(id,guest,address,&result);
}
static bool critical_call(unsigned id,const struct win_guest *guest,const uint64_t *a,uint64_t *result,uint32_t *error) {
    unsigned word=guest->word, size=word==8?40:24;
    uint8_t *data=ptr(guest,a[0],size);
    if (!data||(a[0]&(word-1))) return false;
    uint8_t *recursion=data+word+4, *owner=data+(word==8?16:12);
    if (id<=CS_INIT_EX) {
        if (id==CS_INIT_EX&&(uint32_t)a[2]&~0x01000000u) { *error=BAD_ARGS; return true; }
        memset(data,0,size);
        store(data+word,UINT32_MAX,4);
        if (id!=CS_INIT) store(data+size-word,(uint32_t)a[1],word);
        *result=1;
        return true;
    }
    uint32_t depth=le32(recursion);
    if (id==CS_DELETE) {
        if (depth) return false;
        memset(data,0,size);
        return true;
    }
    if (id==CS_LEAVE) {
        if (!depth||read_word(owner,word)!=guest->tid) return false;
        --depth;
    } else {
        if ((depth&&read_word(owner,word)!=guest->tid)||depth==INT32_MAX) return id==CS_TRY;
        ++depth;
        *result=1;
    }
    store(data+word,depth-1u,4);
    store(recursion,depth,4);
    store(owner,depth?guest->tid:0,word);
    return true;
}
static struct sync_handle *sync_handle(uint64_t handle) {
    if (handle<BASE||handle>=BASE+HANDLES*HANDLE_STRIDE||(handle-BASE)%HANDLE_STRIDE) return NULL;
    unsigned slot=(unsigned)(handle-BASE)/HANDLE_STRIDE;
    return handles[slot].object?&handles[slot]:NULL;
}
static struct sync_object *object(uint64_t handle) {
    const struct sync_handle *slot=sync_handle(handle);
    return slot?&objects[slot->object-1]:NULL;
}
unsigned win_sync_event_acquire(uint64_t handle) {
    struct sync_object *entry=object(handle);
    if (!entry||entry->kind!=EVENT_OBJECT) return 0;
    ++entry->refs;
    entry->count=0;
    return (unsigned)(entry-objects)+1;
}
static void release(struct sync_object *entry) {
    if (!--entry->refs) memset(entry,0,sizeof(*entry));
}
void win_sync_event_complete(unsigned reference) {
    struct sync_object *entry=&objects[reference-1];
    entry->count=1;
    release(entry);
}
bool win_sync_close(uint64_t handle) {
    struct sync_object *entry=object(handle);
    if (!entry) return false;
    handles[(handle-BASE)/HANDLE_STRIDE]=(struct sync_handle){0};
    release(entry);
    return true;
}
static bool read_name(const struct win_guest *guest,uint64_t address,uint16_t name[NAME_WORDS]) {
    if (!address) return true;
    for (unsigned i=0;i<NAME_WORDS;++i) {
        if (address>UINT64_MAX-2*i) return false;
        const uint8_t *ch=win_guest_input(guest,address+2*i,2);
        if (!ch) return false;
        name[i]=le16(ch);
        if (!name[i]) return true;
    }
    return false;
}
static bool names_match(const uint16_t *a,const uint16_t *b) {
    while (*a&&*a==*b) { ++a; ++b; }
    return *a==*b;
}
static uint64_t add_handle(unsigned object_index,unsigned access,uint32_t *error) {
    for (unsigned slot=0;slot<HANDLES;++slot) {
        if (handles[slot].object) continue;
        handles[slot]=(struct sync_handle){object_index+1,access};
        ++objects[object_index].refs;
        return BASE+slot*HANDLE_STRIDE;
    }
    *error=NO_MEMORY;
    return 0;
}
static uint64_t duplicate(const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    uint64_t self=guest->word==8?UINT64_MAX:UINT32_MAX;
    if (a[0]!=self) { *error=NOT_SUPPORTED; return 0; }
    const struct sync_handle *source=sync_handle(a[1]);
    unsigned flags=(uint32_t)a[6], access=(source&&(flags&2))?source->access:(uint32_t)a[4];
    uint64_t result=0;
    uint8_t *out=ptr(guest,a[3],guest->word);
    if (flags&~3u) *error=BAD_ARGS;
    else if (a[2]!=self||(uint32_t)a[5]) *error=NOT_SUPPORTED;
    else if (!out) *error=BAD_ARGS;
    else if (!source) result=win_map_duplicate(a[1],access,(flags&2)!=0,error);
    else if (access&~source->access) *error=DENIED;
    else result=add_handle(source->object-1,access,error);
    if (flags&1) {
        if (source) win_sync_close(a[1]);
        else win_map_close(a[1]);
    }
    if (result) store(out,result,guest->word);
    return result!=0;
}
static uint64_t create(unsigned id,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    uint16_t name[NAME_WORDS]={0};
    enum sync_kind kind=id==SEM_CREATE?SEMAPHORE_OBJECT:id==MUTEX_CREATE?MUTEX_OBJECT:EVENT_OBJECT;
    unsigned access=kind==MUTEX_OBJECT?MUTEX_ALL:EVENT_ALL;
    if (!read_name(guest,a[kind==MUTEX_OBJECT?2:3],name)) { *error=BAD_ARGS; return 0; }
    if (a[0]) { *error=NOT_SUPPORTED; return 0; }
    unsigned count=kind==SEMAPHORE_OBJECT?(uint32_t)a[1]:a[kind==MUTEX_OBJECT?1:2]!=0;
    unsigned limit=kind==SEMAPHORE_OBJECT?(uint32_t)a[2]:kind==MUTEX_OBJECT?INT32_MAX:1;
    if (!limit||limit>INT32_MAX||count>limit) { *error=BAD_ARGS; return 0; }
    unsigned i=0;
    if (name[0]) {
        for (;i<OBJECTS;++i) {
            if (!objects[i].refs||!names_match(name,objects[i].name)) continue;
            if (objects[i].kind!=kind) { *error=BAD_HANDLE; return 0; }
            *error=EXISTS;
            return add_handle(i,access,error);
        }
    }
    for (i=0;i<OBJECTS&&objects[i].refs;++i) {}
    if (i==OBJECTS) { *error=NO_MEMORY; return 0; }
    objects[i]=(struct sync_object){.count=count,.limit=limit,.kind=kind,.manual=kind==EVENT_OBJECT&&a[1]};
    if (kind==MUTEX_OBJECT&&count) objects[i].owner=guest->tid;
    memcpy(objects[i].name,name,sizeof(name));
    *error=0;
    return add_handle(i,access,error);
}
static uint64_t open_mutex(const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    uint16_t name[NAME_WORDS]={0};
    if (!read_name(guest,a[2],name)||!name[0]) { *error=BAD_ARGS; return 0; }
    unsigned access=(uint32_t)a[0];
    if (access&0x10000000u) access=(access&~0x10000000u)|MUTEX_ALL;
    if (access&~MUTEX_ALL) { *error=DENIED; return 0; }
    for (unsigned i=0;i<OBJECTS;++i) {
        if (!objects[i].refs||!names_match(name,objects[i].name)) continue;
        if (objects[i].kind!=MUTEX_OBJECT) { *error=BAD_HANDLE; return 0; }
        return add_handle(i,access,error);
    }
    *error=MISSING;
    return 0;
}
static bool consume(struct sync_object *entry,uint32_t tid) {
    if (entry->kind!=MUTEX_OBJECT) {
        if (!entry->manual) --entry->count;
        return false;
    }
    bool abandoned=entry->abandoned;
    entry->abandoned=false;
    entry->owner=tid;
    ++entry->count;
    return abandoned;
}
static uint32_t wait_objects(bool peek,unsigned id,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    struct wait_target { struct sync_object *object; uint64_t external; unsigned job; bool ready; };
    struct wait_target targets[64];
    unsigned count=1;
    bool all=id==WAIT_MANY&&a[2];
    unsigned timeout=(uint32_t)a[id==WAIT_MANY?3:1];
    const uint8_t *values=NULL;
    if (id==WAIT_MANY) {
        count=(uint32_t)a[0];
        if (!count||count>sizeof(targets)/sizeof(*targets)) { *error=BAD_ARGS; return UINT32_MAX; }
        values=win_guest_input(guest,a[1],count*guest->word);
        if (!values) { *error=BAD_ARGS; return UINT32_MAX; }
    }
    for (unsigned i=0;i<count;++i) {
        uint64_t handle=values?read_word(values+i*guest->word,guest->word):a[0];
        struct wait_target *target=&targets[i];
        const struct sync_handle *slot=sync_handle(handle);
        *target=(struct wait_target){.object=slot?&objects[slot->object-1]:NULL};
        if (target->object) {
            if (!(slot->access&SYNCHRONIZE)) { *error=DENIED; return UINT32_MAX; }
            target->ready=target->object->kind==MUTEX_OBJECT?
                          (!target->object->count||target->object->owner==guest->tid)&&
                          target->object->count<target->object->limit:target->object->count!=0;
        } else if (guest->waitable&&guest->waitable(guest->context,handle,&target->ready)) {
            target->external=handle;
        } else {
            target->job=win_job_waitable(handle,&target->ready,error);
            if (!target->job) return UINT32_MAX;
        }
        if (all) {
            for (unsigned j=0;j<i;++j) {
                if (targets[j].object!=target->object||targets[j].job!=target->job||
                    targets[j].external!=target->external) continue;
                *error=BAD_ARGS; return UINT32_MAX;
            }
        }
    }
    unsigned ready=0;
    for (unsigned i=0;i<count;++i) {
        if (!targets[i].ready) continue;
        ++ready;
        if (!all) {
            return i+(!peek&&targets[i].object&&consume(targets[i].object,guest->tid)?WAIT_ABANDONED:0);
        }
    }
    if (all&&ready==count) {
        unsigned result=0;
        for (unsigned i=0;i<count;++i) {
            bool abandoned=targets[i].object&&consume(targets[i].object,guest->tid);
            if (abandoned&&!result) result=WAIT_ABANDONED+i;
        }
        return result;
    }
    if (timeout>MAX_WAIT_MS) { *error=NOT_SUPPORTED; return UINT32_MAX; }
    if (timeout) hardware_delay(timeout);
    return WAIT_TIMEOUT;
}
uint32_t win_sync_peek(const struct win_guest *guest,uint64_t handle,uint32_t *error) {
    uint64_t args[]={handle,0};
    return wait_objects(true,WAIT_ONE,guest,args,error);
}
bool win_sync_call(unsigned id,const struct win_guest *guest,const uint64_t *a,uint64_t *value,uint32_t *error) {
    *value=0;
    if (id==DUPLICATE) { *value=duplicate(guest,a,error); return true; }
    if (id<=SRW_RELEASE_SHARED) return lock_call(id,guest,a[0],value);
    if (id<=CS_DELETE) return critical_call(id,guest,a,value,error);
    if (id==EVENT_CREATE||id==SEM_CREATE||id==MUTEX_CREATE) { *value=create(id,guest,a,error); return true; }
    if (id==MUTEX_OPEN) { *value=open_mutex(guest,a,error); return true; }
    if (id==WAIT_ONE||id==WAIT_MANY) { *value=wait_objects(false,id,guest,a,error); return true; }
    if (id==SLEEP||id==SLEEP_EX) {
        unsigned timeout=(uint32_t)a[0];
        if (timeout>MAX_WAIT_MS) return false;
        if (timeout) hardware_delay(timeout);
        return true;
    }
    const struct sync_handle *slot=sync_handle(a[0]);
    struct sync_object *entry=slot?&objects[slot->object-1]:NULL;
    enum sync_kind expected=id==SEM_RELEASE?SEMAPHORE_OBJECT:id==MUTEX_RELEASE?MUTEX_OBJECT:EVENT_OBJECT;
    if (!entry||entry->kind!=expected) { *error=BAD_HANDLE; return true; }
    if (id!=MUTEX_RELEASE&&!(slot->access&MODIFY_STATE)) { *error=DENIED; return true; }
    if (id==MUTEX_RELEASE) {
        if (!(slot->access&MUTEX_MODIFY)) { *error=DENIED; return true; }
        if (!entry->count||entry->owner!=guest->tid) { *error=NOT_OWNER; return true; }
        if (!--entry->count) entry->owner=0;
    } else if (id==SEM_RELEASE) {
        unsigned add=(uint32_t)a[1];
        uint8_t *previous=a[2]?ptr(guest,a[2],4):NULL;
        if ((a[2]&&!previous)||!add||add>INT32_MAX) { *error=BAD_ARGS; return true; }
        if (add>entry->limit-entry->count) { *error=TOO_MANY_POSTS; return true; }
        if (previous) store(previous,entry->count,4);
        entry->count+=add;
    } else entry->count=id==EVENT_SET;
    *value=1;
    return true;
}

unsigned win_sync_handle_count(void) {
    unsigned count=0;
    for (unsigned i=0;i<sizeof(handles)/sizeof(*handles);i++) {
        count+=handles[i].object!=0;
    }
    return count;
}
const char *win_sync_type(uint64_t h,unsigned *access,unsigned *refs) {
    struct sync_object *o=object(h);
    if (!o) return NULL;
    *access=sync_handle(h)->access;
    *refs=o->refs;
    return o->kind==EVENT_OBJECT?"Event":o->kind==SEMAPHORE_OBJECT?"Semaphore":"Mutant";
}

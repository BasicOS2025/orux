/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "win_attr.h"

enum { INIT=1, UPDATE, DELETE };
enum { BAD_HANDLE=6, BAD_LENGTH=24, FULL=31, UNSUPPORTED=50, BAD_ARGS=87, SMALL_BUFFER=122, EXISTS=698 };
enum { ATTR_PARENT=0x20000, ATTR_HANDLES=0x20002, LIST_TAG=0x4f415454 };
static const struct {const char *name; unsigned arity;} exports[]={
    [INIT]={"InitializeProcThreadAttributeList",4}, [UPDATE]={"UpdateProcThreadAttribute",7},
    [DELETE]={"DeleteProcThreadAttributeList",1}
};
struct list_layout { unsigned capacity,count; size_t length; };

unsigned win_attr_import(const char *name) {
    for (unsigned i=1;i<sizeof(exports)/sizeof(*exports);++i)
        if (eq(name,exports[i].name)) return i;
    return 0;
}
unsigned win_attr_arity(unsigned id) { return exports[id].arity; }
static uint64_t get(const uint8_t *p,unsigned bytes) {
    return le32(p)|(bytes==8?(uint64_t)le32(p+4)<<32:0);
}
static void put(uint8_t *p,uint64_t value,unsigned bytes) {
    for (unsigned i=0;i<bytes;++i) p[i]=(uint8_t)(value>>(8*i));
}
static uint64_t fail(uint32_t *error,unsigned value) { *error=value; return 0; }
static unsigned header(unsigned word) { return 16+word; }
static bool length_for(unsigned count,unsigned word,size_t *size) {
    uint64_t needed=header(word)+(uint64_t)count*3*word;
    if (needed>SIZE_MAX||(word==4&&needed>UINT32_MAX)) return false;
    *size=(size_t)needed;
    return true;
}
static bool list_at(const struct win_guest *guest,uint64_t address,struct list_layout *list) {
    unsigned word=guest->word;
    const uint8_t *p=win_guest_input(guest,address,header(word));
    if (!p||get(p+16,word)!=LIST_TAG) return false;
    list->capacity=le32(p+4);
    list->count=le32(p+8);
    return list->count<=list->capacity&&length_for(list->capacity,word,&list->length)&&
           win_guest_input(guest,address,list->length);
}
static unsigned validate(const struct win_guest *guest,uint64_t attribute,uint64_t value,uint64_t size) {
    if (attribute==ATTR_PARENT) {
        if (size!=guest->word) return BAD_LENGTH;
    } else if (attribute==ATTR_HANDLES) {
        if (!size||(size&(guest->word-1))) return BAD_LENGTH;
    } else return UNSUPPORTED;
    if (size>SIZE_MAX||!win_guest_input(guest,value,(size_t)size)) return BAD_ARGS;
    return 0;
}
static uint64_t initialize(const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    unsigned word=guest->word,count=(uint32_t)a[1];
    size_t needed;
    if ((uint32_t)a[2]||!length_for(count,word,&needed))
        return fail(error,BAD_ARGS);
    uint8_t *size=a[3]?guest->memory(guest->context,a[3],word):NULL;
    if (!size) return fail(error,BAD_ARGS);
    uint64_t provided=get(size,word);
    put(size,needed,word);
    if (!a[0]||provided<needed) return fail(error,SMALL_BUFFER);
    uint8_t *list=guest->memory(guest->context,a[0],needed);
    if (!list) return fail(error,BAD_ARGS);
    memset(list,0,needed);
    put(list+4,count,4);
    put(list+16,LIST_TAG,word);
    return 1;
}
uint64_t win_attr_call(unsigned id,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    if (id==INIT) return initialize(guest,a,error);
    struct list_layout layout;
    if (!list_at(guest,a[0],&layout)) return id==DELETE?0:fail(error,BAD_ARGS);
    uint8_t *list=guest->memory(guest->context,a[0],layout.length);
    if (!list) return id==DELETE?0:fail(error,BAD_ARGS);
    if (id==DELETE) {
        memset(list,0,layout.length);
        return 0;
    }
    if ((uint32_t)a[1]||a[5]||a[6]) return fail(error,BAD_ARGS);
    unsigned status=validate(guest,a[2],a[3],a[4]);
    if (status) return fail(error,status);
    unsigned bit=1u<<(a[2]&15), mask=le32(list);
    if (mask&bit) return fail(error,EXISTS);
    if (layout.count==layout.capacity) return fail(error,FULL);
    unsigned word=guest->word;
    uint8_t *entry=list+header(word)+(size_t)layout.count*3*word;
    put(entry,a[2],word);
    put(entry+word,a[4],word);
    put(entry+2*word,a[3],word);
    put(list,mask|bit,4);
    put(list+8,layout.count+1,4);
    return 1;
}
uint32_t win_attr_startup(const struct win_guest *guest,uint64_t address,struct win_start_attributes *out) {
    if (!address) return 0;
    struct list_layout layout;
    if (!list_at(guest,address,&layout)) return BAD_ARGS;
    const uint8_t *list=win_guest_input(guest,address,layout.length);
    unsigned word=guest->word, seen=0;
    for (unsigned i=0;i<layout.count;++i) {
        const uint8_t *entry=list+header(word)+(size_t)i*3*word;
        uint64_t type=get(entry,word),size=get(entry+word,word),value=get(entry+2*word,word);
        unsigned status=validate(guest,type,value,size);
        if (status) return status;
        unsigned bit=1u<<(type&15);
        if (seen&bit) return BAD_ARGS;
        seen|=bit;
        if (type==ATTR_HANDLES) {
            out->handles=value;
            out->handles_size=(size_t)size;
        } else {
            const uint8_t *parent=win_guest_input(guest,value,word);
            if (get(parent,word)!=(word==8?UINT64_MAX:UINT32_MAX)) return BAD_HANDLE;
        }
    }
    return seen==le32(list)?0:BAD_ARGS;
}

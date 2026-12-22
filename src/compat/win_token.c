/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "win_state.h"
#include "win_token.h"

/* These tokens describe only the program in the PE interpreter. */
enum { OPEN_PROCESS=1, OPEN_THREAD, DUPLICATE, TOKEN_INFO, LOOKUP, ADJUST, MEMBER, IMPERSONATE, REVERT, TRUSTEE };
enum { TOKEN_DUPLICATE=2, TOKEN_IMPERSONATE=4, QUERY=8, ADJUST_PRIVILEGES=32 };
enum { HANDLE_BASE=0x20000, ACCESS_MASK=0x000f01ff, COUNT=32 };
enum {
    ACCESS_DENIED=5, INVALID_HANDLE=6, NO_MEMORY=8, INVALID_PARAMETER=87, INSUFFICIENT_BUFFER=122,
    NOT_ALL_ASSIGNED=1300, NO_SUCH_PRIVILEGE=1313, NO_TOKEN=1008, BAD_TOKEN_TYPE=1349
};
enum { ENABLED=2, REMOVED=4 };
static const struct { const char *name; unsigned luid; } privileges[]={
    {"SeChangeNotifyPrivilege",23}, {"SeIncreaseWorkingSetPrivilege",33}
};
static const uint8_t user_sid[]={1,4,0,0,0,0,0,5,21,0,0,0,1,0,0,0,1,0,0,0,233,3,0,0};
static const uint8_t world_sid[]={1,1,0,0,0,0,0,1,0,0,0,0};
static const uint8_t authenticated_sid[]={1,1,0,0,0,0,0,5,11,0,0,0};

struct token { unsigned refs, type, level, present, enabled; };
struct handle { unsigned index, access; };
static struct token tokens[COUNT] WIN_PROCESS_STATE;
static struct handle handles[COUNT] WIN_PROCESS_STATE;
static unsigned thread_token WIN_PROCESS_STATE;

static const struct { const char *name; unsigned args; } exports[]={
    [OPEN_PROCESS]={"OpenProcessToken",3}, [OPEN_THREAD]={"OpenThreadToken",4},
    [DUPLICATE]={"DuplicateTokenEx",6}, [TOKEN_INFO]={"GetTokenInformation",5},
    [LOOKUP]={"LookupPrivilegeValueW",3}, [ADJUST]={"AdjustTokenPrivileges",6},
    [MEMBER]={"CheckTokenMembership",3}, [IMPERSONATE]={"ImpersonateLoggedOnUser",1},
    [REVERT]={"RevertToSelf",0}, [TRUSTEE]={"BuildTrusteeWithSidW",2}
};
unsigned win_token_import(const char *name) {
    for (unsigned i=1;i<sizeof(exports)/sizeof(*exports);++i) if (eq(exports[i].name,name)) return i;
    return 0;
}
unsigned win_token_arity(unsigned id) { return exports[id].args; }
void win_token_reset(void) {
    memset(tokens,0,sizeof(tokens));
    memset(handles,0,sizeof(handles));
    tokens[0]=(struct token){.refs=1,.type=1,.present=3,.enabled=1};
    thread_token=0;
}
static unsigned fail(uint32_t *error,unsigned code) { *error=code; return 0; }
static uint8_t *ptr(const struct win_guest *guest,uint64_t address,size_t size) {
    return address?guest->memory(guest->context,address,size):NULL;
}
static void store(uint8_t *out,uint64_t value,unsigned size) {
    for (unsigned i=0;i<size;++i) out[i]=(uint8_t)(value>>(i*8));
}
static struct handle *token_handle(uint64_t value) {
    if (value<HANDLE_BASE||value>=HANDLE_BASE+COUNT) return NULL;
    struct handle *h=&handles[value-HANDLE_BASE];
    return h->index?h:NULL;
}
bool win_token_close(uint64_t value) {
    struct handle *h=token_handle(value);
    if (!h) return false;
    --tokens[h->index-1].refs;
    *h=(struct handle){0};
    return true;
}
static unsigned new_handle(unsigned index,unsigned access,const struct win_guest *guest,uint64_t address,uint32_t *error) {
    uint8_t *out=ptr(guest,address,guest->word);
    if (!out) return fail(error,INVALID_PARAMETER);
    for (unsigned i=0;i<COUNT;++i) {
        if (handles[i].index) continue;
        handles[i]=(struct handle){index+1,access};
        ++tokens[index].refs;
        store(out,HANDLE_BASE+i,guest->word);
        return 1;
    }
    return fail(error,NO_MEMORY);
}
static unsigned access_mask(uint32_t mask) {
    if (mask&0x12000000) return ACCESS_MASK;
    if (mask&0x80000000) mask|=QUERY;
    if (mask&0x40000000) mask|=ADJUST_PRIVILEGES;
    return mask&0x00ffffffu;
}
static bool wide_name(const struct win_guest *guest,uint64_t address,const char *name) {
    size_t length=strlen(name);
    const uint8_t *text=win_guest_input(guest,address,2*(length+1));
    if (!text||le16(text+2*length)) return false;
    for (size_t i=0;i<length;++i) {
        unsigned left=le16(text+2*i), right=(uint8_t)name[i];
        if (left>='A'&&left<='Z') left+='a'-'A';
        if (right>='A'&&right<='Z') right+='a'-'A';
        if (left!=right) return false;
    }
    return true;
}
static unsigned lookup(const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    const uint8_t *system=a[0]?win_guest_input(guest,a[0],2):NULL;
    uint8_t *out=ptr(guest,a[2],8);
    if (!out||(a[0]&&(!system||le16(system)))) return fail(error,INVALID_PARAMETER);
    for (unsigned i=0;i<sizeof(privileges)/sizeof(*privileges);++i) {
        if (!wide_name(guest,a[1],privileges[i].name)) continue;
        store(out,privileges[i].luid,8);
        return 1;
    }
    return fail(error,NO_SUCH_PRIVILEGE);
}
static unsigned privilege_count(unsigned bits) { return (bits&1)+((bits>>1)&1); }
static void store_privileges(uint8_t *out,unsigned present,unsigned enabled) {
    store(out,privilege_count(present),4);
    out+=4;
    for (unsigned i=0;i<sizeof(privileges)/sizeof(*privileges);++i) {
        if (!(present&(1u<<i))) continue;
        store(out,privileges[i].luid,8);
        store(out+8,enabled&(1u<<i)?ENABLED:0,4);
        out+=12;
    }
}
static unsigned adjust(struct token *token,const struct handle *h,const struct win_guest *guest,
                       const uint64_t *a,uint32_t *error) {
    if (!(h->access&ADJUST_PRIVILEGES)||(a[4]&&!(h->access&QUERY))) return fail(error,ACCESS_DENIED);
    unsigned present=token->present, enabled=token->enabled, missing=0;
    if (a[1]) enabled=0;
    else {
        const uint8_t *list=win_guest_input(guest,a[2],4);
        if (!list) return fail(error,INVALID_PARAMETER);
        uint32_t count=le32(list);
        if (count>(UINT32_MAX-4)/12) return fail(error,INVALID_PARAMETER);
        list=win_guest_input(guest,a[2],4+(size_t)count*12);
        if (!list) return fail(error,INVALID_PARAMETER);
        for (uint32_t i=0;i<count;++i) {
            const uint8_t *entry=list+4+(size_t)i*12;
            unsigned bit=0;
            for (unsigned n=0;n<sizeof(privileges)/sizeof(*privileges);++n)
                if (!le32(entry+4)&&le32(entry)==privileges[n].luid) bit=1u<<n;
            if (!(present&bit)) { missing=NOT_ALL_ASSIGNED; continue; }
            uint32_t attributes=le32(entry+8);
            if (attributes&REMOVED) { present&=~bit; enabled&=~bit; }
            else if (attributes&ENABLED) enabled|=bit;
            else enabled&=~bit;
        }
    }
    if (a[4]) {
        unsigned changed=(token->enabled^enabled)&present;
        unsigned needed=4+12*privilege_count(changed);
        uint8_t *returned=ptr(guest,a[5],4);
        if (!returned) return fail(error,INVALID_PARAMETER);
        if ((uint32_t)a[3]<needed) { store(returned,needed,4); return fail(error,INSUFFICIENT_BUFFER); }
        uint8_t *previous=ptr(guest,a[4],needed);
        if (!previous) return fail(error,INVALID_PARAMETER);
        store_privileges(previous,changed,token->enabled);
        store(returned,needed,4);
    }
    token->present=present; token->enabled=enabled;
    *error=missing;
    return 1;
}
static unsigned information(const struct token *token,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    unsigned kind=(uint32_t)a[1], value=0, need=4, word=guest->word, entry=2*word;
    switch (kind) {
        case 1: need=entry+sizeof(user_sid); break;
        case 2: need=word+2*entry+sizeof(world_sid)+sizeof(authenticated_sid); break;
        case 3: need=4+12*privilege_count(token->present); break;
        case 8: value=token->type; break;
        case 9:
            if (token->type!=2) return fail(error,BAD_TOKEN_TYPE);
            value=token->level;
            break;
        case 18: value=1; break; /* TokenElevationTypeDefault */
        case 20: case 31: break; /* This guest is neither elevated nor an app container. */
        default: return fail(error,INVALID_PARAMETER);
    }
    uint8_t *returned=ptr(guest,a[4],4);
    if (!returned) return fail(error,INVALID_PARAMETER);
    if ((uint32_t)a[3]<need) { store(returned,need,4); return fail(error,INSUFFICIENT_BUFFER); }
    uint8_t *out=ptr(guest,a[2],need);
    if (!out) return fail(error,INVALID_PARAMETER);
    memset(out,0,need);
    if (kind==1) {
        store(out,a[2]+entry,word);
        memcpy(out+entry,user_sid,sizeof(user_sid));
    } else if (kind==2) {
        unsigned offset=word+2*entry;
        store(out,2,4);
        store(out+word,a[2]+offset,word);
        store(out+2*word,7,4);
        memcpy(out+offset,world_sid,sizeof(world_sid));
        offset+=sizeof(world_sid);
        store(out+word+entry,a[2]+offset,word);
        store(out+2*word+entry,7,4);
        memcpy(out+offset,authenticated_sid,sizeof(authenticated_sid));
    } else if (kind==3) store_privileges(out,token->present,token->enabled);
    else store(out,value,4);
    store(returned,need,4);
    return 1;
}
static bool is_sid(const struct win_guest *guest,uint64_t addr,const uint8_t *sid,size_t size) {
    const uint8_t *bytes=win_guest_input(guest,addr,size);
    return bytes&&!memcmp(bytes,sid,size);
}
static void set_thread(unsigned id) {
    if (thread_token) --tokens[thread_token-1].refs;
    thread_token=id;
    if (thread_token) ++tokens[thread_token-1].refs;
}
unsigned win_token_park_thread(void) {
    unsigned token=thread_token;
    thread_token=0;
    return token;
}
void win_token_restore_thread(unsigned token) {
    set_thread(0);
    thread_token=token;
}
uint64_t win_token_call(unsigned id,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    if (id==LOOKUP) return lookup(guest,a,error);
    if (id==REVERT) { set_thread(0); return 1; }
    if (id==TRUSTEE) {
        unsigned length=guest->word==8?32:20;
        uint8_t *out=ptr(guest,a[0],length);
        if (out) { memset(out,0,length); store(out+length-guest->word,a[1],guest->word); }
        return 0;
    }
    if (id==OPEN_PROCESS||id==OPEN_THREAD) {
        bool process=id==OPEN_PROCESS;
        if ((uint32_t)a[0]!=(process?UINT32_MAX:UINT32_MAX-1u)) return fail(error,INVALID_HANDLE);
        if (!process&&!thread_token) return fail(error,NO_TOKEN);
        unsigned access=access_mask((uint32_t)a[1]);
        if (access&~ACCESS_MASK) return fail(error,ACCESS_DENIED);
        return new_handle(process?0:thread_token-1,access,guest,a[process?2:3],error);
    }
    struct handle *h=token_handle(a[0]);
    if (id==MEMBER) {
        if (a[0]&&(!h||!(h->access&QUERY))) return fail(error,h?ACCESS_DENIED:INVALID_HANDLE);
        if (h&&tokens[h->index-1].type!=2) return fail(error,BAD_TOKEN_TYPE);
        uint8_t *out=ptr(guest,a[2],4);
        const uint8_t *header=win_guest_input(guest,a[1],8);
        if (!out||!header||header[0]!=1||header[1]>15||!win_guest_input(guest,a[1],8+4*header[1]))
            return fail(error,INVALID_PARAMETER);
        bool member=is_sid(guest,a[1],user_sid,sizeof(user_sid))||
            is_sid(guest,a[1],world_sid,sizeof(world_sid))||
            is_sid(guest,a[1],authenticated_sid,sizeof(authenticated_sid));
        store(out,member,4);
        return 1;
    }
    if (!h) return fail(error,INVALID_HANDLE);
    struct token *token=&tokens[h->index-1];
    if (id==ADJUST) return adjust(token,h,guest,a,error);
    if (id==TOKEN_INFO) {
        if (!(h->access&QUERY)) return fail(error,ACCESS_DENIED);
        return information(token,guest,a,error);
    }
    if (id==IMPERSONATE) {
        unsigned needed=QUERY|(token->type==1?TOKEN_DUPLICATE:TOKEN_IMPERSONATE);
        if ((h->access&needed)!=needed||(token->type==2&&token->level<2)) return fail(error,ACCESS_DENIED);
        if (token->type==2) set_thread(h->index);
        else {
            unsigned index=1;
            for (;index<COUNT&&tokens[index].refs;++index) {}
            if (index==COUNT) return fail(error,NO_MEMORY);
            tokens[index]=(struct token){.type=2,.level=2,.present=token->present,.enabled=token->enabled};
            set_thread(index+1);
        }
        return 1;
    }
    if (!(h->access&TOKEN_DUPLICATE)) return fail(error,ACCESS_DENIED);
    unsigned level=(uint32_t)a[3], type=(uint32_t)a[4];
    unsigned access=a[1]&&!(a[1]&0x02000000u)?access_mask((uint32_t)a[1]):h->access;
    if (level>3||(type!=1&&type!=2)||a[2]) return fail(error,INVALID_PARAMETER);
    if ((access&~h->access)||(token->type==2&&level>token->level)) return fail(error,ACCESS_DENIED);
    unsigned index=1;
    for (;index<COUNT&&tokens[index].refs;++index) {}
    if (index==COUNT) return fail(error,NO_MEMORY);
    tokens[index]=(struct token){.type=type,.level=level,.present=token->present,.enabled=token->enabled};
    return new_handle(index,access,guest,a[5],error);
}

unsigned win_token_handle_count(void) {
    unsigned count=0;
    for (unsigned i=0;i<sizeof(handles)/sizeof(*handles);i++) {
        count+=handles[i].index!=0;
    }
    return count;
}

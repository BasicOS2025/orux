/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "win_state.h"
#include "win_security.h"

enum {
    SID_SIZE=1, SID_VALID, SID_LENGTH, SID_INIT, SID_COPY, SID_EQUAL, SID_AUTHORITY, SID_COUNT, SID_SUB,
    ACL_INIT, ACL_VALID, ACL_ADD, ACL_GET, ACL_QUERY,
    REG_CLOSE, REG_OPEN, REG_CREATE, REG_QUERY, REG_SET, REG_DELETE, RANDOM_BYTES, SD_INIT, SD_OWNER, SD_GROUP, SD_DACL, SD_SACL, ACCESS_NAME_W, TRUSTEE_SID_W
};
enum { OK=0, NOT_FOUND=2, BAD_HANDLE=6, NO_MEMORY=8, BAD_PARAMETER=87, MORE_DATA=234, BAD_ACL=1336, BAD_SID=1337, ACL_FULL=1344 };
enum { ROOT=0x80000000u, HANDLE=0x10000u, KEY_COUNT=64, VALUE_COUNT=64, NAME_MAX=96, DATA_MAX=1024 };
static struct {
    unsigned parent;
    uint16_t name[NAME_MAX];
} keys[KEY_COUNT] WIN_PROCESS_STATE;
static struct {
    unsigned key;
    uint16_t name[NAME_MAX];
    uint32_t type, size;
    uint8_t data[DATA_MAX];
} values[VALUE_COUNT] WIN_PROCESS_STATE;
static unsigned key_count WIN_PROCESS_STATE, handles[64] WIN_PROCESS_STATE;

static const struct { const char *name; unsigned arity; } exports[]={
    [SID_SIZE]={"GetSidLengthRequired",1}, [SID_VALID]={"IsValidSid",1}, [SID_LENGTH]={"GetLengthSid",1},
    [SID_INIT]={"InitializeSid",3}, [SID_COPY]={"CopySid",3}, [SID_EQUAL]={"EqualSid",2},
    [SID_AUTHORITY]={"GetSidIdentifierAuthority",1}, [SID_COUNT]={"GetSidSubAuthorityCount",1},
    [SID_SUB]={"GetSidSubAuthority",2}, [ACL_INIT]={"InitializeAcl",3}, [ACL_VALID]={"IsValidAcl",1},
    [ACL_ADD]={"AddAce",5}, [ACL_GET]={"GetAce",3}, [ACL_QUERY]={"GetAclInformation",4},
    [REG_CLOSE]={"RegCloseKey",1}, [REG_OPEN]={"RegOpenKeyExW",5},
    [REG_CREATE]={"RegCreateKeyExW",9}, [REG_QUERY]={"RegQueryValueExW",6}, [REG_SET]={"RegSetValueExW",6},
    [REG_DELETE]={"RegDeleteValueW",2}, [RANDOM_BYTES]={"SystemFunction036",2},
    [SD_INIT]={"InitializeSecurityDescriptor",2},[SD_OWNER]={"SetSecurityDescriptorOwner",3},
    [SD_GROUP]={"SetSecurityDescriptorGroup",3},[SD_DACL]={"SetSecurityDescriptorDacl",4},
    [SD_SACL]={"SetSecurityDescriptorSacl",4},
    [ACCESS_NAME_W]={"BuildExplicitAccessWithNameW",5},
    [TRUSTEE_SID_W]={"BuildTrusteeWithSidW",2}
};

unsigned win_security_import(const char *name) {
    for (unsigned i=1;i<sizeof(exports)/sizeof(*exports);++i) if (eq(exports[i].name,name)) return i;
    return 0;
}
unsigned win_security_arity(unsigned id) { return exports[id].arity; }
void win_security_reset(void) {
    memset(values,0,sizeof(values));
    memset(handles,0,sizeof(handles));
    key_count=4;
}
static uint8_t *ptr(const struct win_guest *guest,uint64_t address,size_t bytes) {
    return address?guest->memory(guest->context,address,bytes):NULL;
}
static void store(uint8_t *p,uint64_t value,unsigned bytes) {
    for (unsigned i=0;i<bytes;++i) p[i]=(uint8_t)(value>>(8*i));
}

/*
 * SID layout and operations adapted from Wine 10.0 dlls/ntdll/sec.c.
 * Copyright 1996-1998 Marcus Meissner
 * Copyright 2003 CodeWeavers Inc. (Ulrich Czekalla)
 * Distributed under the GNU General Public License version 2 under section 3
 * of the original GNU Lesser General Public License version 2.1.
 * https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/sec.c
 */
static unsigned sid_bytes(const struct win_guest *guest,uint64_t address) {
    const uint8_t *sid=win_guest_input(guest,address,8);
    if (!sid||sid[0]!=1||sid[1]>15) return 0;
    unsigned bytes=8+4u*sid[1];
    return win_guest_input(guest,address,bytes)?bytes:0;
}
static uint64_t sid_call(unsigned id,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    if (id==SID_SIZE) return 8+4u*(uint8_t)a[0];
    if (id==SID_INIT) {
        unsigned count=(uint8_t)a[2], length=8+4*count;
        uint8_t *dest=ptr(guest,a[0],length);
        const uint8_t *authority=win_guest_input(guest,a[1],6);
        if (count>15||!dest||!authority) { *error=BAD_PARAMETER; return 0; }
        uint8_t copied[6];
        memcpy(copied,authority,sizeof(copied));
        dest[0]=1; dest[1]=(uint8_t)count;
        memcpy(dest+2,copied,sizeof(copied));
        memset(dest+8,0,length-8);
        return 1;
    }
    if (id==SID_COPY) {
        unsigned bytes=sid_bytes(guest,a[2]);
        if (!bytes) { *error=BAD_SID; return 0; }
        uint8_t *dest=ptr(guest,a[1],bytes);
        if ((uint32_t)a[0]<bytes||!dest) { *error=BAD_PARAMETER; return 0; }
        memmove(dest,win_guest_input(guest,a[2],bytes),bytes);
        return 1;
    }
    unsigned bytes=sid_bytes(guest,a[0]);
    if (id==SID_VALID) return bytes!=0;
    if (id==SID_EQUAL) return bytes&&bytes==sid_bytes(guest,a[1])&&
        !memcmp(win_guest_input(guest,a[0],bytes),win_guest_input(guest,a[1],bytes),bytes);
    if (!bytes) { *error=BAD_SID; return 0; }
    if (id==SID_LENGTH) return bytes;
    if (id==SID_AUTHORITY) return a[0]+2;
    if (id==SID_COUNT) return a[0]+1;
    return a[1]<(bytes-8)/4?a[0]+8+4*a[1]:0;
}

/* An ACL is an eight-byte header followed by variable-length ACE records. */
static unsigned ace_size(const uint8_t *entry,unsigned remaining) {
    if (remaining<4) return 0;
    unsigned bytes=le16(entry+2);
    return bytes>=4&&bytes<=remaining&&!(bytes&3)?bytes:0;
}
static bool acl_revision(unsigned value) { return value>=2&&value<=4; }
static unsigned acl_used(const uint8_t *acl,unsigned length,unsigned count) {
    if (!acl_revision(acl[0])||length<8) return 0;
    unsigned used=8;
    for (unsigned i=0;i<count;++i) {
        unsigned size=ace_size(acl+used,length-used);
        if (!size) return 0;
        used+=size;
    }
    return used;
}
static uint64_t acl_call(unsigned id,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    if (id==ACL_INIT) {
        unsigned length=(uint32_t)a[1], revision=(uint32_t)a[2];
        uint8_t *acl=length>=8&&length<=UINT16_MAX&&acl_revision(revision)?ptr(guest,a[0],length):NULL;
        if (!acl) { *error=BAD_PARAMETER; return 0; }
        memset(acl,0,8);
        acl[0]=(uint8_t)revision;
        store(acl+2,length,2);
        return 1;
    }
    const uint8_t *header=win_guest_input(guest,a[0],8);
    unsigned length=header?le16(header+2):0, count=header?le16(header+4):0;
    const uint8_t *acl=length>=8?win_guest_input(guest,a[0],length):NULL;
    unsigned used=acl?acl_used(acl,length,count):0;
    if (!used) {
        if (id!=ACL_VALID) *error=BAD_ACL;
        return 0;
    }
    if (id==ACL_VALID) return 1;
    if (id==ACL_QUERY) {
        unsigned type=(uint32_t)a[3], required=type==1?4:type==2?12:0;
        uint8_t *info=required&&(uint32_t)a[2]>=required?ptr(guest,a[1],required):NULL;
        if (!info) { *error=BAD_PARAMETER; return 0; }
        store(info,type==1?acl[0]:count,4);
        if (type==2) { store(info+4,used,4); store(info+8,length-used,4); }
        return 1;
    }
    uint32_t index=(uint32_t)a[id==ACL_GET?1:2];
    unsigned offset=8;
    for (unsigned i=0;i<count&&i<index;++i) offset+=le16(acl+offset+2);
    if (id==ACL_GET) {
        uint8_t *out=ptr(guest,a[2],guest->word);
        if (!out||index>=count) { *error=BAD_PARAMETER; return 0; }
        store(out,a[0]+offset,guest->word);
        return 1;
    }
    unsigned revision=(uint32_t)a[1], length_new=(uint32_t)a[4];
    if (!acl_revision(revision)) { *error=BAD_PARAMETER; return 0; }
    if (length_new>length-used) { *error=ACL_FULL; return 0; }
    if (!length_new) return 1;
    const uint8_t *entries=win_guest_input(guest,a[3],length_new);
    uint8_t *dest=ptr(guest,a[0],length);
    if (!dest||!entries||((uintptr_t)entries<(uintptr_t)acl+length&&
                   (uintptr_t)acl<(uintptr_t)entries+length_new)) {
        *error=BAD_PARAMETER;
        return 0;
    }
    for (unsigned read=0;read<length_new;++count) {
        unsigned size=ace_size(entries+read,length_new-read);
        if (!size) { *error=BAD_PARAMETER; return 0; }
        read+=size;
    }
    memmove(dest+offset+length_new,dest+offset,used-offset);
    memcpy(dest+offset,entries,length_new);
    if (revision>dest[0]) dest[0]=(uint8_t)revision;
    store(dest+4,count,2);
    return 1;
}

static unsigned registry_key(uint64_t handle) {
    uint32_t id=(uint32_t)handle;
    if (id>=ROOT&&id<ROOT+4) return id-ROOT+1;
    if (id>=HANDLE&&id<HANDLE+sizeof(handles)/sizeof(*handles)) return handles[id-HANDLE];
    return 0;
}
static bool read_name(const struct win_guest *guest,uint64_t address,uint16_t out[NAME_MAX]) {
    if (!address) { out[0]=0; return true; }
    for (unsigned i=0;i<NAME_MAX;++i) {
        if (address>UINT64_MAX-2*i) return false;
        const uint8_t *p=win_guest_input(guest,address+2*i,2);
        if (!p) return false;
        unsigned ch=le16(p);
        out[i]=(uint16_t)(ch>='A'&&ch<='Z'?ch+('a'-'A'):ch);
        if (!ch) return true;
    }
    return false;
}
static bool same_name(const uint16_t *a,const uint16_t *b) {
    while (*a&&*a==*b) ++a,++b;
    return *a==*b;
}
static unsigned descend(unsigned parent,uint16_t path[NAME_MAX],bool create,bool *made) {
    unsigned checkpoint=key_count;
    for (uint16_t *component=path;*component;) {
        uint16_t *end=component;
        while (*end&&*end!='\\') ++end;
        uint16_t separator=*end;
        *end=0;
        unsigned i=4;
        while (i<key_count&&(keys[i].parent!=parent||!same_name(keys[i].name,component))) ++i;
        if (i==key_count) {
            if (!create||!*component||i==KEY_COUNT) { key_count=checkpoint; return 0; }
            keys[i].parent=parent;
            memcpy(keys[i].name,component,(size_t)(end-component+1)*sizeof(*component));
            ++key_count;
            *made=true;
        } else *made=false;
        parent=i+1;
        if (!separator) break;
        component=end+1;
    }
    return parent;
}
static uint32_t registry_open(unsigned id,const struct win_guest *guest,const uint64_t *a,unsigned key) {
    bool create=id==REG_CREATE, made=false;
    uint16_t path[NAME_MAX];
    uint8_t *result=ptr(guest,a[create?7:4],guest->word);
    uint8_t *disposition=create&&a[8]?ptr(guest,a[8],4):NULL;
    if (!result||(create&&a[8]&&!disposition)||!read_name(guest,a[1],path)||(create&&a[2])) return BAD_PARAMETER;
    unsigned slot=0;
    while (slot<sizeof(handles)/sizeof(*handles)&&handles[slot]) ++slot;
    if (slot==sizeof(handles)/sizeof(*handles)) return NO_MEMORY;
    key=descend(key,path,create,&made);
    if (!key) return create?NO_MEMORY:NOT_FOUND;
    handles[slot]=key;
    store(result,HANDLE+slot,guest->word);
    if (disposition) store(disposition,made?1:2,4);
    return OK;
}
static uint32_t registry_value(unsigned id,const struct win_guest *guest,const uint64_t *a,unsigned key) {
    uint16_t name[NAME_MAX]={0};
    if (!read_name(guest,a[1],name)||(id!=REG_DELETE&&a[2])) return BAD_PARAMETER;
    unsigned pos=VALUE_COUNT, empty=VALUE_COUNT;
    for (unsigned i=0;i<VALUE_COUNT;++i) {
        if (values[i].key==key&&same_name(values[i].name,name)) { pos=i; break; }
        if (!values[i].key&&empty==VALUE_COUNT) empty=i;
    }
    if (id==REG_SET) {
        if (pos==VALUE_COUNT) pos=empty;
        uint32_t size=(uint32_t)a[5];
        if (pos==VALUE_COUNT||size>DATA_MAX) return NO_MEMORY;
        const uint8_t *data=win_guest_input(guest,a[4],size);
        if (size&&!data) return BAD_PARAMETER;
        values[pos].key=key;
        values[pos].type=(uint32_t)a[3];
        values[pos].size=size;
        memcpy(values[pos].name,name,sizeof(name));
        if (size) memcpy(values[pos].data,data,size);
        return OK;
    }
    if (pos==VALUE_COUNT) return NOT_FOUND;
    if (id==REG_DELETE) { values[pos].key=0; return OK; }
    uint8_t *type=a[3]?ptr(guest,a[3],4):NULL;
    uint8_t *length=a[5]?ptr(guest,a[5],4):NULL;
    if ((a[3]&&!type)||(a[5]&&!length)||(a[4]&&!length)) return BAD_PARAMETER;
    uint32_t capacity=length?le32(length):0, size=values[pos].size;
    if (type) store(type,values[pos].type,4);
    if (length) store(length,size,4);
    if (a[4]&&capacity<size) return MORE_DATA;
    if (a[4]&&size) {
        uint8_t *data=ptr(guest,a[4],size);
        if (!data) return BAD_PARAMETER;
        memcpy(data,values[pos].data,size);
    }
    return OK;
}
uint64_t win_security_call(unsigned id,const struct win_guest *guest,const uint64_t *a,uint32_t *last_error) {
    if (id<=SID_SUB) return sid_call(id,guest,a,last_error);
    if (id<=ACL_QUERY) return acl_call(id,guest,a,last_error);
    if (id==ACCESS_NAME_W||id==TRUSTEE_SID_W) {
        unsigned word=guest->word;
        unsigned offset=id==ACCESS_NAME_W?(word==8?16:12):0;
        uint8_t *out=ptr(guest,a[0],offset+2*word+12+(word==8?4:0));
        if (!out) return 0;
        memset(out,0,offset+2*word+12+(word==8?4:0));
        if (offset) {
            for (unsigned i=0;i<3;i++) store(out+4*i,a[2+i],4);
            store(out+offset+word+4,1,4); /* TRUSTEE_IS_NAME */
        }
        store(out+offset+(word==8?24:16),a[1],word);
        return 0;
    }
    if (id>=SD_INIT&&id<=SD_SACL) {
        unsigned word=guest->word;
        uint8_t *sd=ptr(guest,a[0],5*word);
        if (!sd) { *last_error=BAD_PARAMETER; return 0; }
        if (id==SD_INIT) {
            if ((uint32_t)a[1]!=1) { *last_error=1305; return 0; }
            memset(sd,0,word*5);
            sd[0]=1;
            return 1;
        }
        unsigned flags=le16(sd+2);
        if (sd[0]!=1||(flags&0x8000)) { *last_error=1338; return 0; }
        if (id==SD_OWNER||id==SD_GROUP) {
            unsigned bit=id==SD_OWNER?1:2;
            if (a[1]&&!sid_bytes(guest,a[1])) { *last_error=BAD_SID; return 0; }
            store(sd+word*bit,a[1],word);
            flags=(flags&~bit)|(a[2]?bit:0);
        } else {
            unsigned bit=id==SD_DACL?4:16;
            if (a[1]&&a[2]&&!acl_call(ACL_VALID,guest,a+2,last_error)) { *last_error=BAD_ACL; return 0; }
            store(sd+word*(id==SD_DACL?4:3),a[1]?a[2]:0,word);
            flags=(flags&~(bit*3))|(a[1]?bit:0)|(a[1]&&a[3]?bit*2:0);
        }
        store(sd+2,flags,2);
        return 1;
    }
    if (id==RANDOM_BYTES) {
        unsigned length=(uint32_t)a[1];
        if (!length) return 1;
        uint8_t *p=ptr(guest,a[0],length);
        return p&&rng_read(p,length);
    }
    unsigned key=registry_key(a[0]);
    if (!key) return BAD_HANDLE;
    if (id==REG_CLOSE) {
        uint32_t number=(uint32_t)a[0];
        if (number>=HANDLE&&number<HANDLE+sizeof(handles)/sizeof(*handles)) handles[number-HANDLE]=0;
        return OK;
    }
    if (id==REG_OPEN||id==REG_CREATE) return registry_open(id,guest,a,key);
    return registry_value(id,guest,a,key);
}

unsigned win_security_handle_count(void) {
    unsigned count=0;
    for (unsigned i=0;i<sizeof(handles)/sizeof(*handles);i++) {
        count+=handles[i]!=0;
    }
    return count;
}
#include "win_nt_registry.inc"

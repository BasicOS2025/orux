/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "win_state.h"
#include "guest_disk.h"
#include "win_file.h"
#include "win_pipe.h"
#include "win_sync.h"

enum { MAKE_DIR=1, ATTRIBUTES, FILE_SIZE, FILE_TYPE, SEEK, GET_CWD, SET_CWD, FULL_NAME, DELETE_FILE, REMOVE_DIR,
       GET_HANDLE_INFO, SET_HANDLE_INFO, FIND_FIRST, FIND_EX, FIND_NEXT, FIND_CLOSE, HANDLE_INFO, HANDLE_INFO_EX, FILE_TIME, LONG_NAME, LOCK_RANGE, UNLOCK_RANGE, SET_ATTRIBUTES, MOVE_FILE, REPLACE_FILE };
enum { NO_FILE=2, NO_PATH=3, DENIED=5, BAD_HANDLE=6, IO_FAILURE=29, NO_SUPPORT=50,
       SHARING_VIOLATION=32, BAD_ARGS=87, NEGATIVE_SEEK=131, BAD_NAME=123, EXISTS=183,
       NAME_TOO_LONG=206, TOO_MANY_FILES=4, CURRENT_DIRECTORY=16, DIR_NOT_EMPTY=145, NOT_DIRECTORY=267 };
enum { HANDLE_BASE=0x51000000, FILE_HANDLES=32, MAX_GUEST_UNITS=32768 };
struct inherited_file;
struct open_file {
    struct exfat_node node;
    uint64_t handle, cursor;
    uint32_t parent_cluster;
    bool read, share_read, inheritable;
    struct inherited_file *inherited;
    char path[GUEST_PATH_MAX];
};
struct inherited_file {
    struct open_file original;
    uint64_t cursor;
    bool parent_live,child_live;
};
/* Inherited file objects outlive either process's copy of the handle table. */
static struct inherited_file inherited[FILE_HANDLES];
static unsigned inherited_count;
static bool inherit_child WIN_PROCESS_STATE;
/* Locks are shared across the parent and its live child, unlike handle tables. */
struct file_lock {
    uint64_t handle,entry,start,last;
    uint32_t parent;
    bool child,exclusive;
};
static struct file_lock locks[FILE_HANDLES*4];
#define LOCK_COUNT (sizeof(locks)/sizeof(*locks))
void win_file_clear_locks(void) { memset(locks,0,sizeof(locks)); }
static bool lock_matches(const struct file_lock *lock,const struct open_file *file) {
    return lock->handle&&lock->entry==file->node.entry&&lock->parent==file->parent_cluster;
}
static bool lock_owned(const struct file_lock *lock,const struct open_file *file) {
    return lock->child==inherit_child&&lock->handle==file->handle;
}
struct file_search {
    struct exfat_node dir;
    uint64_t cursor;
    uint16_t pattern[260];
    bool active,exact,dirs;
};
static struct file_search searches[FILE_HANDLES] WIN_PROCESS_STATE;
static struct open_file files[FILE_HANDLES] WIN_PROCESS_STATE;
static uint32_t next_handle WIN_PROCESS_STATE;
static char cwd[GUEST_PATH_MAX] WIN_PROCESS_STATE, module_directory[GUEST_PATH_MAX] WIN_PROCESS_STATE;

static const struct { const char *name; unsigned words; } apis[]={
    [MAKE_DIR]={"CreateDirectoryW",2}, [ATTRIBUTES]={"GetFileAttributesW",1},
    [FILE_SIZE]={"GetFileSizeEx",2}, [FILE_TYPE]={"GetFileType",1}, [SEEK]={"SetFilePointerEx",4},
    [GET_CWD]={"GetCurrentDirectoryW",2}, [SET_CWD]={"SetCurrentDirectoryW",1},
    [LOCK_RANGE]={"LockFileEx",6}, [UNLOCK_RANGE]={"UnlockFileEx",5},
    [SET_ATTRIBUTES]={"SetFileAttributesW",2}, [MOVE_FILE]={"MoveFileW",2}, [REPLACE_FILE]={"ReplaceFileW",6},
    [LONG_NAME]={"GetLongPathNameW",3}, [FULL_NAME]={"GetFullPathNameW",4}, [DELETE_FILE]={"DeleteFileW",1}, [REMOVE_DIR]={"RemoveDirectoryW",1},
    [HANDLE_INFO]={"GetFileInformationByHandle",2}, [HANDLE_INFO_EX]={"GetFileInformationByHandleEx",4},
    [FILE_TIME]={"GetFileTime",4},
    [FIND_FIRST]={"FindFirstFileW",2}, [FIND_EX]={"FindFirstFileExW",6},
    [FIND_NEXT]={"FindNextFileW",2}, [FIND_CLOSE]={"FindClose",1},
    [GET_HANDLE_INFO]={"GetHandleInformation",2}, [SET_HANDLE_INFO]={"SetHandleInformation",3}
};
unsigned win_file_import(const char *name) {
    for (unsigned i=1;i<sizeof(apis)/sizeof(*apis);++i)
        if (eq(name,apis[i].name)) return i;
    return 0;
}
unsigned win_file_arity(unsigned id,unsigned word) { return apis[id].words+(id==SEEK&&word==4); }
void win_file_reset(void) {
    memset(searches,0,sizeof(searches));
    memset(files,0,sizeof(files));
    next_handle=HANDLE_BASE;
    inherit_child=false;
    if (!disk_guest_cwd(cwd,sizeof(cwd))) cwd[0]=0;
    strcopy(module_directory,cwd,sizeof(module_directory));
}
static uint8_t *ptr(const struct win_guest *guest,uint64_t address,size_t length) {
    return address?guest->memory(guest->context,address,length):NULL;
}
static void put(uint8_t *p,uint64_t value,unsigned size) {
    for (unsigned i=0;i<size;++i) p[i]=(uint8_t)(value>>(8*i));
}
static uint64_t get(const uint8_t *p,unsigned size) {
    return le32(p)|(size==8?(uint64_t)le32(p+4)<<32:0);
}
static uint64_t fail(uint32_t *error,unsigned code,uint64_t value) {
    *error=code;
    return value;
}
static unsigned disk_error(enum guest_disk_result status) {
    switch (status) {
    case GUEST_DISK_UNAVAILABLE: return NO_SUPPORT;
    case GUEST_DISK_BAD_PATH: return BAD_NAME;
    case GUEST_DISK_MISSING_PARENT: return NO_PATH;
    case GUEST_DISK_MISSING: return NO_FILE;
    case GUEST_DISK_EXISTS: return EXISTS;
    case GUEST_DISK_IO: return IO_FAILURE;
    case GUEST_DISK_DENIED: return DENIED;
    case GUEST_DISK_NOT_EMPTY: return DIR_NOT_EMPTY;
    case GUEST_DISK_BUSY: return CURRENT_DIRECTORY;
    case GUEST_DISK_NOT_DIRECTORY: return NOT_DIRECTORY;
    default: return 0;
    }
}
static struct open_file *file_handle(uint64_t handle) {
    if (handle<HANDLE_BASE||handle>=next_handle) return NULL;
    for (unsigned i=0;i<FILE_HANDLES;++i)
        if (files[i].handle==handle) return &files[i];
    return NULL;
}
static uint64_t *file_cursor(struct open_file *file) {
    return file->inherited?&file->inherited->cursor:&file->cursor;
}
static void drop_file(struct open_file *file) {
    for (unsigned i=0;i<LOCK_COUNT;i++)
        if (lock_owned(&locks[i],file)) locks[i].handle=0;
    if (file->inherited) {
        if (inherit_child) file->inherited->child_live=false;
        else file->inherited->parent_live=false;
    }
    *file=(struct open_file){0};
}
bool win_file_close(uint64_t handle) {
    struct open_file *file=file_handle(handle);
    if (!file) return false;
    drop_file(file);
    return true;
}
unsigned win_file_prepare_inheritance(const struct win_guest *guest,bool enabled,uint64_t address,size_t size) {
    inherited_count=0;
    if (!enabled) return address?BAD_ARGS:0;
    if (!address) {
        for (unsigned i=0;i<FILE_HANDLES;++i)
            if (files[i].handle&&files[i].inheritable)
                inherited[inherited_count++].original=files[i];
        return 0;
    }
    unsigned word=guest->word;
    if (!size||size%word||size/word>FILE_HANDLES) return BAD_ARGS;
    const uint8_t *values=win_guest_input(guest,address,size);
    if (!values) return BAD_ARGS;
    for (size_t i=0;i<size;i+=word) {
        const struct open_file *file=file_handle(get(values+i,word));
        if (!file) return BAD_HANDLE;
        if (!file->inheritable) return BAD_ARGS;
        unsigned index=0;
        while (index<inherited_count&&inherited[index].original.handle!=file->handle) ++index;
        if (index==inherited_count) inherited[inherited_count++].original=*file;
    }
    return 0;
}
void win_file_commit_inheritance(void) {
    for (unsigned i=0;i<inherited_count;++i) {
        struct inherited_file *entry=&inherited[i];
        struct open_file *file=file_handle(entry->original.handle);
        entry->cursor=file->cursor;
        entry->parent_live=true;
        entry->child_live=true;
        file->inherited=entry;
    }
}
void win_file_apply_inheritance(void) {
    inherit_child=true;
    for (unsigned i=0;i<inherited_count;++i) {
        files[i]=inherited[i].original;
        files[i].inherited=&inherited[i];
        if (next_handle<=files[i].handle) next_handle=(uint32_t)files[i].handle+1;
    }
}
void win_file_finish_inheritance(void) {
    for (unsigned i=0;i<LOCK_COUNT;i++) if (locks[i].child) locks[i].handle=0;
    for (unsigned i=0;i<FILE_HANDLES;++i) {
        struct open_file *file=&files[i];
        if (!file->inherited) continue;
        file->cursor=*file_cursor(file);
        file->inherited=NULL;
    }
    memset(inherited,0,sizeof(inherited));
    inherited_count=0;
}
bool win_file_valid(uint64_t handle) { return file_handle(handle)!=NULL; }
bool win_file_mapping_source(uint64_t handle,struct exfat_node *node,const char **path) {
    const struct open_file *file=file_handle(handle);
    if (!file||!file->read) return false;
    *path=file->path;
    *node=file->node;
    return true;
}
/* The legacy installer writer can replace a file without going through these handles. */
void win_file_refresh(void) {
    for (unsigned i=0;i<FILE_HANDLES;++i) {
        struct open_file *file=&files[i];
        if (!file->handle) continue;
        struct exfat_node node;
        uint32_t parent;
        if (disk_guest_stat(file->path,&node,&parent)!=GUEST_DISK_OK||
            parent!=file->parent_cluster||node.entry!=file->node.entry||
            node.cluster!=file->node.cluster||node.length!=file->node.length||node.directory)
            drop_file(file);
        else file->node=node;
    }
}
static bool path_separator(unsigned unit) { return unit=='/'||unit=='\\'; }
static bool utf16_unit(const struct win_guest *guest,uint64_t base,unsigned offset,unsigned units,unsigned *unit) {
    if (units&&offset>=units) { *unit=0; return true; }
    uint64_t delta=(uint64_t)offset*2;
    if (offset>=MAX_GUEST_UNITS||base>UINT64_MAX-delta) return false;
    const uint8_t *p=win_guest_input(guest,base+delta,2);
    if (!p) return false;
    *unit=le16(p);
    return true;
}
static bool append_utf8(char *out,unsigned *length,unsigned scalar) {
    unsigned count=scalar<0x80?1:scalar<0x800?2:scalar<0x10000?3:4;
    if (*length+count>=64) return false;
    char *bytes=out+*length;
    if (count==1) *bytes=(char)scalar;
    else {
        for (unsigned i=count-1;i>0;--i) {
            bytes[i]=(char)(0x80|(scalar&63));
            scalar>>=6;
        }
        bytes[0]=(char)((0xffu<<(8-count))|scalar);
    }
    *length+=count;
    return true;
}
static bool invalid_unit(unsigned unit) {
    return unit<32||unit==127||unit=='"'||unit=='*'||unit==':'||unit=='<'||
           unit=='>'||unit=='?'||unit=='|';
}
unsigned win_file_resolve(const struct win_guest *guest,uint64_t address,unsigned units,char path[GUEST_PATH_MAX]) {
    unsigned index=0,unit,next;
    if (!utf16_unit(guest,address,0,units,&unit)||!unit||!utf16_unit(guest,address,1,units,&next)) return BAD_NAME;
    if (next==':') {
        if (unit!='C'&&unit!='c') return 15; /* ERROR_INVALID_DRIVE */
        index=2;
        if (!utf16_unit(guest,address,index,units,&unit)) return BAD_NAME;
    } else if (path_separator(unit)&&path_separator(next)) return NO_SUPPORT; /* UNC/device namespace */
    size_t used=0;
    if (!path_separator(unit)) {
        used=strlen(cwd);
        memcpy(path,cwd,used);
    }
    while (unit) {
        if (path_separator(unit)) {
            if (!utf16_unit(guest,address,++index,units,&unit)) return BAD_NAME;
            continue;
        }
        char part[64];
        unsigned length=0;
        do {
            unsigned scalar=unit;
            if (invalid_unit(unit)||(unit>=0xdc00&&unit<=0xdfff)) return BAD_NAME;
            if (unit>=0xd800&&unit<=0xdbff) {
                if (!utf16_unit(guest,address,++index,units,&next)||next<0xdc00||next>0xdfff) return BAD_NAME;
                scalar=0x10000+((unit-0xd800)<<10)+(next-0xdc00);
            }
            if (!append_utf8(part,&length,scalar)) return NAME_TOO_LONG;
            if (!utf16_unit(guest,address,++index,units,&unit)) return BAD_NAME;
        } while (unit&&!path_separator(unit));
        part[length]=0;
        if (eq(part,".")) continue;
        if (eq(part,"..")) {
            while (used&&path[used-1]!='/') --used;
            if (used) --used;
            continue;
        }
        while (length&&(part[length-1]==' '||part[length-1]=='.')) --length;
        if (!length) return BAD_NAME;
        if (used+length+(used!=0)>=GUEST_PATH_MAX) return NAME_TOO_LONG;
        if (used) path[used++]='/';
        memcpy(path+used,part,length);
        used+=length;
    }
    path[used]=0;
    return 0;
}
static unsigned utf16_windows_path(const char *path,uint16_t wide[GUEST_PATH_MAX+4],unsigned *leaf) {
    unsigned used=3;
    wide[0]='C'; wide[1]=':'; wide[2]='\\';
    *leaf=3;
    while (*path) {
        unsigned scalar=(uint8_t)*path++;
        unsigned tail=scalar<0x80?0:scalar<0xe0?1:scalar<0xf0?2:3;
        if (tail) {
            if (scalar<0xc2||scalar>0xf4) return 0;
            scalar&=(1u<<(6-tail))-1;
            for (unsigned i=0;i<tail;++i) {
                unsigned next=(uint8_t)*path;
                if ((next&0xc0)!=0x80) return 0;
                scalar=(scalar<<6)|(next&63);
                ++path;
            }
            if (scalar<(tail==1?0x80u:tail==2?0x800u:0x10000u)||
                scalar>0x10ffff||(scalar>=0xd800&&scalar<=0xdfff)) return 0;
        }
        if (scalar=='/') {
            wide[used++]='\\';
            *leaf=used;
        } else if (scalar>0xffff) {
            scalar-=0x10000;
            wide[used++]=(uint16_t)(0xd800|(scalar>>10));
            wide[used++]=(uint16_t)(0xdc00|(scalar&1023));
        } else wide[used++]=(uint16_t)scalar;
    }
    wide[used]=0;
    return used;
}
static uint64_t output_path(const struct win_guest *guest,const char *path,uint64_t buffer,unsigned units,
                            uint64_t leaf_pointer,uint32_t *error) {
    uint16_t wide[GUEST_PATH_MAX+4];
    unsigned leaf,length=utf16_windows_path(path,wide,&leaf);
    if (!length) return fail(error,BAD_NAME,0);
    if (units<=length) return length+1;
    uint8_t *out=ptr(guest,buffer,(length+1)*2);
    uint8_t *part=leaf_pointer?ptr(guest,leaf_pointer,guest->word):NULL;
    if (!out||(leaf_pointer&&!part)) return fail(error,BAD_ARGS,0);
    for (unsigned i=0;i<=length;++i) put(out+2*i,wide[i],2);
    if (part) put(part,leaf<length?buffer+2*leaf:0,guest->word);
    return length;
}
const char *win_file_cwd(void) { return cwd; }
void win_file_child_paths(const char *directory,const char *image_directory) {
    strcopy(cwd,directory,sizeof(cwd));
    strcopy(module_directory,image_directory,sizeof(module_directory));
}
static bool module_path(const char *name,char path[GUEST_PATH_MAX]) {
    size_t directory=strlen(module_directory), name_length=strlen(name);
    if (directory+(directory!=0)+name_length>=GUEST_PATH_MAX) return false;
    memcpy(path,module_directory,directory);
    if (directory) path[directory++]='/';
    memcpy(path+directory,name,name_length+1);
    return true;
}
bool win_file_default_command(const char *name,uint16_t *line,unsigned units) {
    char path[GUEST_PATH_MAX];
    uint16_t wide[GUEST_PATH_MAX+4];
    unsigned leaf;
    unsigned length=module_path(name,path)?utf16_windows_path(path,wide,&leaf):0;
    if (!length||units<length+3) return false;
    line[0]='"';
    memcpy(line+1,wide,length*2);
    line[length+1]='"';
    line[length+2]=0;
    return true;
}
uint64_t win_file_module_name(const struct win_guest *guest,const char *name,uint64_t buffer,unsigned units,uint32_t *error) {
    if (!name) return fail(error,BAD_HANDLE,0);
    if (!units) return fail(error,122,0); /* ERROR_INSUFFICIENT_BUFFER */
    char path[GUEST_PATH_MAX];
    if (!module_path(name,path)) return fail(error,NAME_TOO_LONG,0);
    uint16_t wide[GUEST_PATH_MAX+4];
    unsigned leaf,length=utf16_windows_path(path,wide,&leaf);
    if (!length) return fail(error,BAD_NAME,0);
    unsigned copy=units<=length?units-1:length;
    uint8_t *out=ptr(guest,buffer,(copy+1)*2);
    if (!out) return fail(error,BAD_ARGS,0);
    for (unsigned i=0;i<copy;++i) put(out+2*i,wide[i],2);
    put(out+2*copy,0,2);
    return copy<length?fail(error,122,units):length;
}
uint64_t win_file_open(const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    enum { GENERIC_READ=0x80000000u, FILE_READ_DATA=1, FILE_READ_ATTRIBUTES=0x80, OPEN_EXISTING=3,
           ATTRIBUTE_NORMAL=0x80, RANDOM_ACCESS=0x10000000, SEQUENTIAL_SCAN=0x08000000 };
    unsigned access=(uint32_t)a[1], flags=(uint32_t)a[5];
    if ((uint32_t)a[4]!=OPEN_EXISTING||(access&~(GENERIC_READ|FILE_READ_DATA|FILE_READ_ATTRIBUTES))||
        (flags&~(ATTRIBUTE_NORMAL|RANDOM_ACCESS|SEQUENTIAL_SCAN))||(uint32_t)a[2]>7||a[6])
        return fail(error,NO_SUPPORT,UINT64_MAX);
    bool inheritable=false;
    if (a[3]) {
        unsigned word=guest->word, bytes=word==8?24:12;
        const uint8_t *attributes=win_guest_input(guest,a[3],bytes);
        if (!attributes||le32(attributes)!=bytes) return fail(error,BAD_ARGS,UINT64_MAX);
        if (get(attributes+word,word)) return fail(error,NO_SUPPORT,UINT64_MAX);
        inheritable=le32(attributes+2*word)!=0;
    }
    char path[GUEST_PATH_MAX];
    unsigned status=win_file_resolve(guest,a[0],0,path);
    if (status) return fail(error,status,UINT64_MAX);
    struct exfat_node node;
    uint32_t parent_cluster;
    status=disk_error(disk_guest_stat(path,&node,&parent_cluster));
    if (status) return fail(error,status,UINT64_MAX);
    if (node.directory) return fail(error,DENIED,UINT64_MAX);
    bool read=(access&(GENERIC_READ|FILE_READ_DATA))!=0, share_read=(a[2]&1)!=0;
    for (unsigned i=0;i<inherited_count;++i) {
        const struct inherited_file *entry=&inherited[i];
        const struct open_file *file=&entry->original;
        if ((entry->parent_live||entry->child_live)&&file->parent_cluster==parent_cluster&&file->node.entry==node.entry&&
            ((read&&!file->share_read)||(file->read&&!share_read)))
            return fail(error,SHARING_VIOLATION,UINT64_MAX);
    }
    if (next_handle>=INT32_MAX) return fail(error,TOO_MANY_FILES,UINT64_MAX);
    struct open_file *free_slot=NULL;
    for (unsigned i=0;i<FILE_HANDLES;++i) {
        struct open_file *file=&files[i];
        if (!file->handle) {
            if (!free_slot) free_slot=file;
            continue;
        }
        if (file->parent_cluster==parent_cluster&&file->node.entry==node.entry&&
            ((read&&!file->share_read)||(file->read&&!share_read)))
            return fail(error,SHARING_VIOLATION,UINT64_MAX);
    }
    if (!free_slot) return fail(error,TOO_MANY_FILES,UINT64_MAX);
    *free_slot=(struct open_file){.node=node,.handle=next_handle++,.parent_cluster=parent_cluster,
                                 .read=read,.share_read=share_read,.inheritable=inheritable};
    strcopy(free_slot->path,path,sizeof(free_slot->path));
    return free_slot->handle;
}
bool win_file_read(const struct win_guest *guest,const uint64_t *a,uint64_t *value,uint32_t *error) {
    struct open_file *file=file_handle(a[0]);
    if (!file) return false;
    *value=0;
    if (!file->read) { *error=DENIED; return true; }
    if (a[4]) { *error=NO_SUPPORT; return true; }
    unsigned count=(uint32_t)a[2];
    uint8_t *buffer=count?ptr(guest,a[1],count):NULL, *read=ptr(guest,a[3],4);
    if ((count&&!buffer)||!read) { *error=BAD_ARGS; return true; }
    put(read,0,4);
    uint64_t *cursor=file_cursor(file);
    uint64_t left=*cursor<file->node.length?file->node.length-*cursor:0;
    if (count>left) count=(unsigned)left;
    for (unsigned i=0;count&&i<LOCK_COUNT;i++) {
        const struct file_lock *lock=&locks[i];
        if (lock_matches(lock,file)&&lock->exclusive&&!lock_owned(lock,file)&&
            *cursor<=lock->last&&*cursor+count>lock->start) {
            *error=33;
            return true;
        }
    }
    if (count&&!exfat_read(&file->node,*cursor,buffer,count)) { *error=IO_FAILURE; return true; }
    *cursor+=count;
    put(read,count,4);
    *value=1;
    return true;
}
static uint64_t seek(const struct win_guest *guest,struct open_file *file,const uint64_t *a,uint32_t *error) {
    unsigned result_arg=guest->word==4?3:2;
    uint64_t move=guest->word==4?(uint32_t)a[1]|((uint64_t)(uint32_t)a[2]<<32):a[1];
    unsigned method=(uint32_t)a[result_arg+1];
    if (method>2) return fail(error,BAD_ARGS,0);
    uint8_t *result=a[result_arg]?ptr(guest,a[result_arg],8):NULL;
    if (a[result_arg]&&!result) return fail(error,BAD_ARGS,0);
    uint64_t *cursor=file_cursor(file);
    uint64_t base=method==0?0:method==1?*cursor:file->node.length;
    if (move>>63) {
        uint64_t magnitude=0-move;
        if (magnitude>base) return fail(error,NEGATIVE_SEEK,0);
        base-=magnitude;
    } else {
        if (move>INT64_MAX||base>INT64_MAX-move) return fail(error,BAD_ARGS,0);
        base+=move;
    }
    *cursor=base;
    if (result) put(result,base,8);
    return 1;
}
static unsigned remove_path_check(const char *path,bool directory) {
    if (!*path) return DENIED;
    struct exfat_node node;
    uint32_t parent;
    unsigned status=disk_error(disk_guest_stat(path,&node,&parent));
    if (status) return directory&&status==NO_FILE?NO_PATH:status;
    if (directory!=node.directory) return directory?NOT_DIRECTORY:DENIED;
    if (directory) {
        struct exfat_node current;
        if (disk_guest_stat(cwd,&current,NULL)==GUEST_DISK_OK&&current.cluster==node.cluster)
            return CURRENT_DIRECTORY;
    } else {
        for (unsigned i=0;i<inherited_count;++i) {
            const struct inherited_file *entry=&inherited[i];
            if ((entry->parent_live||entry->child_live)&&entry->original.parent_cluster==parent&&
                entry->original.node.entry==node.entry) return SHARING_VIOLATION;
        }
        for (unsigned i=0;i<FILE_HANDLES;++i) {
            const struct open_file *file=&files[i];
            if (file->handle&&file->parent_cluster==parent&&file->node.entry==node.entry)
                return SHARING_VIOLATION;
        }
    }
    for (unsigned i=0;i<LOCK_COUNT;i++)
        if (locks[i].handle&&locks[i].parent==parent&&locks[i].entry==node.entry) return SHARING_VIOLATION;
    return 0;
}
static unsigned remove_path(const char *path,bool directory) {
    unsigned status=remove_path_check(path,directory);
    return status?status:disk_error(disk_guest_remove(path,directory));
}
static unsigned fold_name(unsigned c,bool exact) {
    return !exact&&c>='A'&&c<='Z'?c+32:c;
}
static bool search_matches(const uint16_t *p,const uint16_t *name,bool exact) {
    const uint16_t *star=NULL,*retry=NULL;
    while (*name) {
        if (*p=='*') { star=++p; retry=name; }
        else if (*p=='?'||fold_name(*p,exact)==fold_name(*name,exact)) { ++p; ++name; }
        else if (star) { p=star; name=++retry; }
        else return false;
    }
    while (*p=='*') ++p;
    return !*p||(p[0]=='.'&&p[1]=='*'&&!p[2]);
}
static unsigned begin_search(struct file_search *s,const struct win_guest *guest,uint64_t address) {
    unsigned n=0,start=0,c;
    for (;;++n) {
        if (!utf16_unit(guest,address,n,0,&c)) return BAD_NAME;
        if (!c) break;
        if (path_separator(c)||(n==1&&c==':')) start=n+1;
    }
    if (n==start) return NO_FILE;
    if (n-start>=260) return NAME_TOO_LONG;
    char path[GUEST_PATH_MAX];
    if (start) {
        unsigned status=win_file_resolve(guest,address,start,path);
        if (status) return status;
    } else strcopy(path,cwd,sizeof(path));
    for (unsigned i=start;i<n;i++) {
        if (!utf16_unit(guest,address,i,0,&c)||(invalid_unit(c)&&c!='*'&&c!='?')) return BAD_NAME;
        s->pattern[i-start]=c;
    }
    s->pattern[n-start]=0;
    unsigned status=disk_error(disk_guest_stat(path,&s->dir,NULL));
    if (status) return status==NO_FILE?NO_PATH:status;
    if (!s->dir.directory) return NO_PATH;
    s->cursor=0;
    return 0;
}
static uint64_t search_call(unsigned id,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    const unsigned base=0x5f000000;
    bool first=id==FIND_FIRST||id==FIND_EX;
    uint64_t invalid=guest->word==8?UINT64_MAX:UINT32_MAX;
    unsigned index=0;
    if (first) {
        if (id==FIND_EX&&(a[1]>1||a[3]>1||(a[5]&~3ull))) return fail(error,BAD_ARGS,invalid);
        while (index<FILE_HANDLES&&searches[index].active) ++index;
        if (index==FILE_HANDLES) return fail(error,TOO_MANY_FILES,invalid);
    } else {
        if (a[0]-base>=FILE_HANDLES) return fail(error,BAD_HANDLE,0);
        index=a[0]-base;
        if (!searches[index].active) return fail(error,BAD_HANDLE,0);
    }
    struct file_search *s=&searches[index];
    if (id==FIND_CLOSE) { s->active=false; return 1; }
    uint8_t *out=ptr(guest,a[id==FIND_EX?2:1],592);
    if (!out) return fail(error,BAD_ARGS,first?invalid:0);
    if (first) {
        unsigned status=begin_search(s,guest,a[0]);
        if (status) return fail(error,status,invalid);
        s->exact=id==FIND_EX&&(a[5]&1);
        s->dirs=id==FIND_EX&&a[3]==1;
    }
    struct exfat_node node;
    char name[64];
    while (exfat_entry(&s->dir,&s->cursor,&node,name)) {
        if (s->dirs&&!node.directory) continue;
        uint16_t wide[GUEST_PATH_MAX+4];
        unsigned leaf,len=utf16_windows_path(name,wide,&leaf);
        if (!len||len<leaf||len-leaf>=260||!search_matches(s->pattern,wide+leaf,s->exact)) continue;
        memset(out,0,592);
        put(out,node.directory?node.attributes|16u:node.attributes?node.attributes:128,4);
        put(out+4,node.created,8);
        put(out+12,node.accessed,8);
        put(out+20,node.modified,8);
        if (!node.directory) {
            put(out+28,node.length>>32,4);
            put(out+32,(uint32_t)node.length,4);
        }
        memcpy(out+44,wide+leaf,2*(len-leaf));
        s->active=true;
        return first?base+index:1;
    }
    return fail(error,first?NO_FILE:18,first?invalid:0);
}
static uint64_t file_information(unsigned id,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    const struct open_file *file=file_handle(a[0]);
    if (!file) return fail(error,BAD_HANDLE,0);
    const struct exfat_node *n=&file->node;
    uint32_t attr=n->attributes?n->attributes:128;
    uint64_t key=((uint64_t)file->parent_cluster<<32)|(uint32_t)(n->entry/32);
    if (id==FILE_TIME) {
        uint8_t *dest[3]={0};
        for (unsigned i=0;i<3;i++)
            if (a[i+1]&&!(dest[i]=ptr(guest,a[i+1],8))) return fail(error,BAD_ARGS,0);
        if (dest[0]) put(dest[0],n->created,8);
        if (dest[1]) put(dest[1],n->accessed,8);
        if (dest[2]) put(dest[2],n->modified,8);
        return 1;
    }
    if (id==HANDLE_INFO) {
        uint8_t *out=ptr(guest,a[1],52);
        if (!out) return fail(error,BAD_ARGS,0);
        put(out,attr,4);
        put(out+4,n->created,8);
        put(out+12,n->accessed,8);
        put(out+20,n->modified,8);
        put(out+28,exfat_serial(),4);
        put(out+32,n->length>>32,4);
        put(out+36,n->length,4);
        put(out+40,1,4);
        put(out+44,key>>32,4);
        put(out+48,key,4);
        return 1;
    }
    unsigned kind=(uint32_t)a[1];
    unsigned size=kind==0?40:kind==1||kind==18?24:kind==9?8:0;
    if (!size) return fail(error,BAD_ARGS,0);
    if ((uint32_t)a[3]<size) return fail(error,122,0);
    uint8_t *out=ptr(guest,a[2],size);
    if (!out) return fail(error,BAD_ARGS,0);
    memset(out,0,size);
    if (kind==0) { /* FileBasicInfo */
        put(out,n->created,8);
        put(out+8,n->accessed,8);
        put(out+16,n->modified,8);
        put(out+24,n->modified,8);
        put(out+32,attr,4);
    } else if (kind==1) { /* FileStandardInfo */
        uint64_t mask=exfat_cluster_bytes()-1;
        put(out,(n->length+mask)&~mask,8);
        put(out+8,n->length,8);
        put(out+16,1,4);
        out[21]=n->directory;
    } else if (kind==9) put(out,attr,4); /* FileAttributeTagInfo */
    else { /* FileIdInfo */
        put(out,exfat_serial(),8);
        put(out+8,key,8);
    }
    return 1;
}
static uint64_t range_lock(const struct win_guest *guest,const uint64_t *a,bool unlock,uint32_t *error) {
    struct open_file *file=file_handle(a[0]);
    if (!file) return fail(error,BAD_HANDLE,0);
    if (!file->read) return fail(error,DENIED,0);
    unsigned word=guest->word,flags=unlock?0:(uint32_t)a[1],arg=unlock?2:3;
    if ((flags&~3u)||(uint32_t)a[arg-1]) return fail(error,BAD_ARGS,0);
    uint8_t *ov=ptr(guest,a[arg+2],3*word+8);
    if (!ov) return fail(error,BAD_ARGS,0);
    uint64_t start=disk_le64(ov+2*word),length=(uint32_t)a[arg]|(a[arg+1]<<32);
    if (!length||length-1>UINT64_MAX-start) return fail(error,BAD_ARGS,0);
    uint64_t last=start+length-1;
    bool exclusive=flags&2;
    struct file_lock *slot=NULL;
    for (unsigned i=0;i<LOCK_COUNT;i++) {
        struct file_lock *lock=&locks[i];
        if (!lock->handle&&!unlock&&!slot) slot=lock;
        if (!lock_matches(lock,file)||start>lock->last||last<lock->start) continue;
        if (unlock) {
            if (lock_owned(lock,file)&&lock->start==start&&lock->last==last) { slot=lock; break; }
        } else if (exclusive||(lock->exclusive&&!lock_owned(lock,file))) {
            return fail(error,33,0);
        }
    }
    if (!slot) return fail(error,unlock?158:36,0);
    uint64_t event=get(ov+2*word+8,word)&~UINT64_C(1);
    unsigned ref=event?win_sync_event_acquire(event):0;
    if (event&&!ref) return fail(error,BAD_HANDLE,0);
    if (unlock) slot->handle=0;
    else *slot=(struct file_lock){file->handle,file->node.entry,start,last,file->parent_cluster,inherit_child,exclusive};
    put(ov,0,word);
    put(ov+word,0,word);
    if (ref) win_sync_event_complete(ref);
    return 1;
}
uint64_t win_file_call(unsigned id,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    if (id==LOCK_RANGE||id==UNLOCK_RANGE) return range_lock(guest,a,id==UNLOCK_RANGE,error);
    if (id>=HANDLE_INFO&&id<=FILE_TIME) return file_information(id,guest,a,error);
    if (id>=FIND_FIRST&&id<=FIND_CLOSE) return search_call(id,guest,a,error);
    if (id==GET_CWD) return output_path(guest,cwd,a[1],(uint32_t)a[0],0,error);
    if (id==FILE_TYPE) {
        if (file_handle(a[0])) return 1; /* FILE_TYPE_DISK */
        if (a[0]==1||a[0]==2) return 2; /* FILE_TYPE_CHAR */
        if (win_pipe_handle(a[0])) return 3; /* FILE_TYPE_PIPE */
        return fail(error,BAD_HANDLE,0);
    }
    if (id==GET_HANDLE_INFO||id==SET_HANDLE_INFO) {
        struct open_file *file=file_handle(a[0]);
        if (!file) return fail(error,BAD_HANDLE,0);
        if (id==GET_HANDLE_INFO) {
            uint8_t *flags=ptr(guest,a[1],4);
            if (!flags) return fail(error,BAD_ARGS,0);
            put(flags,file->inheritable,4);
        } else {
            if ((uint32_t)a[1]&~1u) return fail(error,NO_SUPPORT,0);
            if (a[1]&1) file->inheritable=(a[2]&1)!=0;
        }
        return 1;
    }
    if (id==FILE_SIZE||id==SEEK) {
        struct open_file *file=file_handle(a[0]);
        if (!file) return fail(error,BAD_HANDLE,0);
        if (id==SEEK) return seek(guest,file,a,error);
        uint8_t *size=ptr(guest,a[1],8);
        if (!size) return fail(error,BAD_ARGS,0);
        put(size,file->node.length,8);
        return 1;
    }
    char path[GUEST_PATH_MAX];
    unsigned status=win_file_resolve(guest,a[0],0,path);
    uint64_t failure=id==ATTRIBUTES?UINT32_MAX:0;
    if (status) return fail(error,status,failure);
    if (id==FULL_NAME) return output_path(guest,path,a[2],(uint32_t)a[1],a[3],error);
    if (id==MAKE_DIR) {
        if (a[1]) return fail(error,NO_SUPPORT,0);
        status=disk_error(disk_guest_mkdir(path));
        return status?fail(error,status,0):1;
    }
    if (id==DELETE_FILE||id==REMOVE_DIR) {
        status=remove_path(path,id==REMOVE_DIR);
        return status?fail(error,status,0):1;
    }
    struct exfat_node node;
    status=disk_error(disk_guest_stat(path,&node,NULL));
    if (status) return fail(error,id==SET_CWD&&status==NO_FILE?NO_PATH:status,failure);
    if (id==SET_ATTRIBUTES) {
        unsigned attrs=a[1];
        if ((attrs&~0xb7u)||((attrs&128)&&attrs!=128)) return fail(error,BAD_ARGS,0);
        status=disk_error(disk_guest_attributes(path,attrs&0x27));
        if (status) return fail(error,status,0);
        win_file_refresh();
        return 1;
    }
    if (id==REPLACE_FILE) {
        char source[GUEST_PATH_MAX],backup[GUEST_PATH_MAX];
        if (a[4]||a[5]||((uint32_t)a[3]&~7u)) return fail(error,BAD_ARGS,0);
        status=win_file_resolve(guest,a[1],0,source);
        if (!status) status=remove_path_check(path,false);
        if (!status) status=remove_path_check(source,false);
        if (!status&&(node.attributes&1)) status=DENIED;
        struct exfat_node original,replacement;
        uint32_t left,right;
        if (!status) status=disk_error(disk_guest_stat(path,&original,&left));
        if (!status) status=disk_error(disk_guest_stat(source,&replacement,&right));
        if (!status&&left==right&&original.entry==replacement.entry) status=BAD_ARGS;
        if (status) return fail(error,status,0);
        /* Stage the old file in the same directory unless a backup was requested.
           MoveFile refuses collisions, including aliases of the source. */
        if (a[2]) {
            status=win_file_resolve(guest,a[2],0,backup);
            if (status) return fail(error,status,0);
            status=disk_error(disk_guest_move(path,backup));
        } else {
            unsigned base=0;
            for (unsigned i=0;path[i];++i) if (path[i]=='/') base=i+1;
            if (base+sizeof(".orux0000.tmp")>sizeof(backup)) return fail(error,NAME_TOO_LONG,0);
            memcpy(backup,path,base);
            memcpy(backup+base,".orux0000.tmp",sizeof(".orux0000.tmp"));
            for (unsigned i=0;i<65536;++i) {
                for (unsigned j=0;j<4;++j) backup[base+8-j]="0123456789abcdef"[(i>>(4*j))&15];
                status=disk_error(disk_guest_move(path,backup));
                if (status!=EXISTS) break;
            }
        }
        if (status) return fail(error,status,0);
        status=disk_error(disk_guest_move(source,path));
        if (status) {
            if (disk_guest_move(backup,path)!=GUEST_DISK_OK) status=1177;
            return fail(error,status,0);
        }
        if (!a[2]) {
            status=disk_error(disk_guest_remove(backup,false));
            if (status) return fail(error,status,0);
        }
        return 1;
    }
    if (id==MOVE_FILE) {
        char target[GUEST_PATH_MAX];
        status=win_file_resolve(guest,a[1],0,target);
        if (status) return fail(error,status,0);
        status=remove_path_check(path,false);
        if (status) return fail(error,status,0);
        status=disk_error(disk_guest_move(path,target));
        return status?fail(error,status,0):1;
    }
    if (id==LONG_NAME) {
        /* exFAT has no 8.3 aliases. Preserve the caller's relative path and case
           after validating that the full path exists. In-place use is legal. */
        unsigned n=0,unit;
        do {
            if (!utf16_unit(guest,a[0],n,0,&unit)) return fail(error,BAD_NAME,0);
            ++n;
        } while (unit);
        if ((uint32_t)a[2]<n) return n;
        const uint8_t *src=win_guest_input(guest,a[0],2*n);
        uint8_t *out=ptr(guest,a[1],2*n);
        if (!src||!out) return fail(error,BAD_ARGS,0);
        if ((uintptr_t)out>(uintptr_t)src) {
            for (unsigned i=2*n;i>0;i--) out[i-1]=src[i-1];
        } else if (out!=src) {
            for (unsigned i=0;i<2*n;i++) out[i]=src[i];
        }
        return n-1;
    }
    if (id==ATTRIBUTES) return node.directory?(node.attributes|16u):node.attributes?node.attributes:128;
    if (!node.directory) return fail(error,NOT_DIRECTORY,0);
    strcopy(cwd,path,sizeof(cwd));
    return 1;
}

unsigned win_file_handle_count(void) {
    unsigned count=0;
    for (unsigned i=0;i<sizeof(files)/sizeof(*files);i++) {
        count+=files[i].handle!=0;
        count+=searches[i].active;
    }
    return count;
}

unsigned win_mapped_name(const struct win_guest *g,const char *name,bool module,uint64_t dest,unsigned cap,uint32_t *error) {
    char path[GUEST_PATH_MAX];
    if (!name||!cap) return fail(error,BAD_ARGS,0);
    if (module&&!module_path(name,path)) return fail(error,NAME_TOO_LONG,0);
    uint16_t wide[GUEST_PATH_MAX+4];
    unsigned leaf,length=utf16_windows_path(module?path:name,wide,&leaf);
    if (length<3) return fail(error,BAD_NAME,0);
    static const uint16_t prefix[]=u"\\Device\\HarddiskVolume1";
    unsigned n=sizeof(prefix)/2-1,total=n+length-2;
    unsigned copy=total<cap?total+1:cap;
    uint8_t *out=ptr(g,dest,2*copy);
    if (!out) return fail(error,BAD_ARGS,0);
    memcpy(out,prefix,2*(copy<n?copy:n));
    if (copy>n) memcpy(out+2*n,wide+2,2*(copy-n));
    if (cap<=total) { *error=122; return cap; }
    return total;
}

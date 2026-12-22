/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "win_state.h"
#include "win_map.h"
#include "win_file.h"
#include "win_nls.h"
#include "exfat.h"

enum { CREATE_MAP=1, CREATE_MAP_A, OPEN_MAP, OPEN_MAP_A, MAP_VIEW, MAP_VIEW_EX, UNMAP_VIEW, FLUSH_VIEW,
       PROCESS_HEAP, PROCESS_HEAPS, CREATE_HEAP, DESTROY_HEAP, LOCK_HEAP, UNLOCK_HEAP, WALK_HEAP, HEAP_INFO, ALLOC_HEAP, FREE_HEAP, SIZE_HEAP, REALLOC_HEAP, VALIDATE_HEAP };
enum { BAD_HANDLE=6, NO_ENTRY=2, ACCESS_DENIED=5, NO_MEMORY=8, BAD_ARGUMENT=87,
       READ_FAULT=30, UNSUPPORTED=50, ALREADY_EXISTS=183, BAD_ADDRESS=487, MISALIGNED=1132 };
enum { PAGE_READONLY=2, PAGE_READWRITE=4, SEC_COMMIT=0x08000000, MAP_WRITE=2, MAP_READ=4,
       MAP_ALL=0x000f001f, GRANULARITY=65536, PAGE=4096 };
enum { OBJECTS=256, HANDLES=48, VIEWS=128, NAME_UNITS=260, HANDLE_BASE=0x52000000 };
static const struct { const char *name; unsigned arity; } imports[]={
    [CREATE_MAP]={"CreateFileMappingW",6},[CREATE_MAP_A]={"CreateFileMappingA",6},
    [OPEN_MAP]={"OpenFileMappingW",3},[OPEN_MAP_A]={"OpenFileMappingA",3},
    [MAP_VIEW]={"MapViewOfFile",5},[MAP_VIEW_EX]={"MapViewOfFileEx",6},
    [UNMAP_VIEW]={"UnmapViewOfFile",1},[FLUSH_VIEW]={"FlushViewOfFile",2},
    [PROCESS_HEAP]={"GetProcessHeap",0},
    [PROCESS_HEAPS]={"GetProcessHeaps",2},
    [CREATE_HEAP]={"HeapCreate",3},
    [DESTROY_HEAP]={"HeapDestroy",1},
    [LOCK_HEAP]={"HeapLock",1},
    [UNLOCK_HEAP]={"HeapUnlock",1},
    [WALK_HEAP]={"HeapWalk",2},
    [HEAP_INFO]={"HeapSetInformation",4},
    [ALLOC_HEAP]={"HeapAlloc",3},
    [FREE_HEAP]={"HeapFree",3},
    [SIZE_HEAP]={"HeapSize",3},
    [REALLOC_HEAP]={"HeapReAlloc",4},
    [VALIDATE_HEAP]={"HeapValidate",3},

};
struct mapping {
    unsigned refs;
    unsigned owner;
    size_t first;
    bool sparse;
    bool writable;
    size_t offset, size, reserved;
    uint16_t name[NAME_UNITS];
    char path[GUEST_PATH_MAX];
};
struct map_handle {
    uint64_t handle;
    unsigned object;
    uint32_t rights;
};
struct view {
    uint64_t address, end;
    size_t offset, size;
    unsigned object;
    bool writable;
    enum win_view_kind kind;
};
static struct mapping objects[OBJECTS] WIN_PROCESS_STATE;
static struct map_handle handles[HANDLES] WIN_PROCESS_STATE;
static struct view views[VIEWS] WIN_PROCESS_STATE;
static uint8_t *backing WIN_PROCESS_STATE;
static const size_t *image_used WIN_PROCESS_STATE;
static size_t backing_capacity WIN_PROCESS_STATE;
static uint64_t image_base WIN_PROCESS_STATE, virtual_top WIN_PROCESS_STATE;
static uint32_t next_handle WIN_PROCESS_STATE;
static bool guest_wide WIN_PROCESS_STATE;
static size_t child_floor WIN_PROCESS_STATE, child_bytes WIN_PROCESS_STATE;

struct heap_state {
    uint64_t handle,maximum;
    unsigned owner,depth;
};
static struct heap_state heaps[OBJECTS] WIN_PROCESS_STATE;
static unsigned heap_owner[VIEWS] WIN_PROCESS_STATE;
static unsigned heap_serial WIN_PROCESS_STATE;

void win_map_reset(uint8_t *arena,size_t capacity,const size_t *occupied,uint64_t base,bool wide) {
    memset(heaps,0,sizeof(heaps));
    memset(heap_owner,0,sizeof(heap_owner));
    heap_serial=0x58000000;
    heaps[0].handle=heap_serial++;
    memset(objects,0,sizeof(objects));
    memset(handles,0,sizeof(handles));
    memset(views,0,sizeof(views));
    backing=arena;
    backing_capacity=capacity;
    image_used=occupied;
    image_base=base;
    virtual_top=wide?0x00007fff00000000ull:0xffff0000u;
    guest_wide=wide;
    child_floor=0;
    child_bytes=0;
    next_handle=HANDLE_BASE;
}
size_t win_map_backing_floor(void) {
    size_t limit=child_bytes?child_floor:backing_capacity;
    for (unsigned i=0;i<OBJECTS;++i)
        if (objects[i].refs&&objects[i].offset<limit) limit=objects[i].offset;
    return limit;
}
size_t win_map_image_limit(void) {
    size_t limit=win_map_backing_floor();
    if (image_base<virtual_top&&virtual_top-image_base<limit) limit=(size_t)(virtual_top-image_base);
    for (unsigned i=0;i<VIEWS;++i)
        if (views[i].object&&views[i].address-image_base<limit) limit=(size_t)(views[i].address-image_base);
    return limit;
}
void win_map_child_reservation(size_t offset,size_t bytes) {
    child_floor=offset;
    child_bytes=bytes;
}
size_t win_map_child_workspace(void) {
    size_t low=*image_used;
    for (unsigned i=0;i<OBJECTS;++i) {
        const struct mapping *map=&objects[i];
        if (map->refs&&map->offset<child_floor&&map->offset+map->reserved>low)
            low=map->offset+map->reserved;
    }
    return low;
}
/* One byte per page after the private backing, followed by AllocationProtect. */
static uint8_t *page_modes(const struct view *v) {
    const struct mapping *obj=&objects[v->object-1];
    return backing+obj->offset+(obj->sparse?0:v->size);
}
uint8_t *win_map_memory(uint64_t address,size_t size,bool write,size_t *available) {
    for (unsigned i=0;i<VIEWS;++i) {
        const struct view *view=&views[i];
        if (!view->object||address<view->address||address-view->address>=view->size) continue;
        size_t offset=(size_t)(address-view->address), left=view->size-offset;
        if (size>left||(write&&!view->writable)) return NULL;
        if (view->kind==VIEW_VIRTUAL) {
            uint8_t *modes=page_modes(view);
            size_t end=offset/PAGE;
            while (end<view->size/PAGE) {
                unsigned mode=modes[end];
                if (mode<=1||(write&&mode!=4&&mode!=64)) break;
                ++end;
                if (!available&&end*PAGE>=offset+size) break;
            }
            if (end*PAGE<=offset||end*PAGE-offset<size) return NULL;
            left=end*PAGE-offset;
            if (objects[view->object-1].sparse) {
                for (unsigned j=0;j<OBJECTS;++j) {
                    const struct mapping *part=&objects[j];
                    if (part->owner!=view->object||offset<part->first||offset-part->first>=part->size) continue;
                    size_t local=offset-part->first;
                    if (size>part->size-local) return NULL;
                    if (available) *available=left<part->size-local?left:part->size-local;
                    return backing+part->offset+local;
                }
                return NULL;
            }
        }
        if (available) *available=left;
        return backing+objects[view->object-1].offset+view->offset+offset;
    }
    return NULL;
}
unsigned win_map_import(const char *name) {
    for (unsigned i=1;i<sizeof(imports)/sizeof(*imports);++i)
        if (eq(name,imports[i].name)) return i;
    return 0;
}
unsigned win_map_arity(unsigned id) { return imports[id].arity; }

static uint64_t fail(uint32_t *error,unsigned code) { *error=code; return 0; }
static bool room(uint64_t offset,uint64_t length,uint64_t maximum) {
    return offset<=maximum&&length<=maximum-offset;
}
static bool allocate_backing(size_t size,size_t *offset,size_t *reserved) {
    if (size>SIZE_MAX-(PAGE-1)) return false;
    size=(size+PAGE-1)&~(size_t)(PAGE-1);
    size_t high=backing_capacity&~(size_t)(PAGE-1);
    while (high>=size&&high-size>=*image_used) {
        size_t start=high-size, limit=high;
        if (child_bytes&&child_floor<limit&&child_floor+child_bytes>start) limit=child_floor;
        for (unsigned i=0;i<OBJECTS;++i) {
            const struct mapping *map=&objects[i];
            if (map->refs&&map->offset<limit&&map->offset+map->reserved>start) limit=map->offset;
        }
        if (limit==high) { *offset=start; *reserved=size; return true; }
        high=limit;
    }
    return false;
}
static bool mapping_name(const struct win_guest *guest,uint64_t address,bool wide,uint16_t name[NAME_UNITS]) {
    if (!address) return true;
    unsigned used=0, word=wide?2:1;
    for (;used<NAME_UNITS;++used) {
        unsigned offset=used*word;
        if (address>UINT64_MAX-offset) return false;
        const uint8_t *p=win_guest_input(guest,address+offset,word);
        if (!p) return false;
        name[used]=wide?le16(p):win_ansi_decode(*p);
        if (!name[used]) break;
        if (name[used]<32) return false;
    }
    if (!used||used==NAME_UNITS) return false;
    static const uint16_t local[]={'L','o','c','a','l','\\'};
    unsigned start=used>=6&&!memcmp(name,local,sizeof(local))?6:0;
    if (start==used) return false;
    for (unsigned i=start;i<used;++i)
        if (name[i]=='\\'||name[i]=='/') return false;
    if (start) {
        memmove(name,name+start,(used-start)*2);
        memset(name+used-start,0,(NAME_UNITS-used+start)*2);
    }
    return true;
}
static unsigned named_object(const uint16_t name[NAME_UNITS]) {
    if (!name[0]) return 0;
    for (unsigned i=0;i<OBJECTS;++i)
        if (objects[i].refs&&!memcmp(objects[i].name,name,sizeof(objects[i].name))) return i+1;
    return 0;
}
static struct map_handle *find_handle(uint64_t value) {
    if (value<HANDLE_BASE||value>=next_handle) return NULL;
    for (unsigned i=0;i<HANDLES;++i)
        if (handles[i].handle==value) return &handles[i];
    return NULL;
}
static struct map_handle *free_handle(void) {
    if (next_handle==INT32_MAX) return NULL;
    for (unsigned i=0;i<HANDLES;++i)
        if (!handles[i].handle) return &handles[i];
    return NULL;
}
static uint64_t add_handle(struct map_handle *handle,unsigned object,uint32_t rights) {
    ++objects[object-1].refs;
    *handle=(struct map_handle){next_handle++,object,rights};
    return handle->handle;
}
uint64_t win_map_duplicate(uint64_t value,uint32_t rights,bool same,uint32_t *error) {
    struct map_handle *source=find_handle(value);
    if (!source) return fail(error,UNSUPPORTED);
    if (same) rights=source->rights;
    if (rights&~source->rights) return fail(error,ACCESS_DENIED);
    struct map_handle *target=free_handle();
    return target?add_handle(target,source->object,rights):fail(error,NO_MEMORY);
}
static void release(unsigned object) {
    struct mapping *map=&objects[object-1];
    if (!--map->refs) *map=(struct mapping){0};
}
bool win_map_close(uint64_t value) {
    struct map_handle *handle=find_handle(value);
    if (!handle) return false;
    release(handle->object);
    *handle=(struct map_handle){0};
    return true;
}
/* Only the creator can use an unnamed, non-inheritable mapping. Its
 * initial handle carries the requested rights. There is no name to reopen
 * with different rights. Reject descriptors outside this limited model. */
static unsigned private_attributes(const struct win_guest *guest,uint64_t address) {
    unsigned word=guest->word;
    const uint8_t *sa=win_guest_input(guest,address,3*word);
    if (!sa||le32(sa)!=3*word) return BAD_ARGUMENT;
    if (le32(sa+2*word)) return UNSUPPORTED;
    uint64_t descriptor=word==8?disk_le64(sa+word):le32(sa+word);
    if (!descriptor) return 0;
    const uint8_t *sd=win_guest_input(guest,descriptor,5*word);
    if (!sd||sd[0]!=1) return BAD_ARGUMENT;
    if (le16(sd+2)!=4) return UNSUPPORTED; /* absolute, DACL present */
    for (unsigned i=word;i<4*word;i++) if (sd[i]) return UNSUPPORTED;
    uint64_t ptr=word==8?disk_le64(sd+4*word):le32(sd+4*word);
    if (!ptr) return 0;
    const uint8_t *acl=win_guest_input(guest,ptr,8);
    if (!acl||acl[0]!=2) return BAD_ARGUMENT;
    unsigned size=le16(acl+2),count=le16(acl+4),pos=8;
    if (size<8||size%4||!(acl=win_guest_input(guest,ptr,size))) return BAD_ARGUMENT;
    while (count--) {
        if (size-pos<16) return BAD_ARGUMENT;
        const uint8_t *ace=acl+pos;
        unsigned bytes=le16(ace+2);
        if (ace[0]>1||ace[1]) return UNSUPPORTED;
        if (bytes>size-pos||ace[8]!=1||ace[9]>15||bytes!=16u+4u*ace[9]) return BAD_ARGUMENT;
        pos+=bytes;
    }
    return 0;
}
static uint64_t create(const struct win_guest *guest,const uint64_t *a,bool wide,uint32_t *error) {
    uint16_t name[NAME_UNITS]={0};
    if (!mapping_name(guest,a[5],wide,name)) return fail(error,BAD_ARGUMENT);
    if (a[1]) {
        if (a[5]) return fail(error,UNSUPPORTED);
        unsigned result=private_attributes(guest,a[1]);
        if (result) return fail(error,result);
    }
    struct map_handle *handle=free_handle();
    if (!handle) return fail(error,NO_MEMORY);
    unsigned existing=named_object(name);
    if (existing) {
        *error=ALREADY_EXISTS;
        return add_handle(handle,existing,objects[existing-1].writable?MAP_ALL:MAP_READ);
    }
    uint32_t protect=(uint32_t)a[2]&~SEC_COMMIT;
    if (protect!=PAGE_READONLY&&protect!=PAGE_READWRITE) return fail(error,UNSUPPORTED);
    const char *path=NULL;
    bool pagefile=a[0]==(guest_wide?UINT64_MAX:UINT32_MAX);
    uint64_t bytes=((uint64_t)(uint32_t)a[3]<<32)|(uint32_t)a[4];
    struct exfat_node node;
    if (!pagefile) {
        if (!win_file_mapping_source(a[0],&node,&path)) return fail(error,BAD_HANDLE);
        if (protect!=PAGE_READONLY) return fail(error,ACCESS_DENIED);
        if (!bytes) bytes=node.length;
        if (bytes>node.length) return fail(error,ACCESS_DENIED);
        if (!bytes) return fail(error,1006); /* ERROR_FILE_INVALID */
    }
    if (!bytes) return fail(error,BAD_ARGUMENT);
    if (bytes>SIZE_MAX) return fail(error,NO_MEMORY);
    unsigned object=0;
    while (object<OBJECTS&&objects[object].refs) ++object;
    size_t offset,reserved;
    if (object==OBJECTS||!allocate_backing((size_t)bytes,&offset,&reserved)) return fail(error,NO_MEMORY);
    if (pagefile) memset(backing+offset,0,(size_t)bytes);
    else if (!exfat_read(&node,0,backing+offset,(size_t)bytes)) return fail(error,READ_FAULT);
    struct mapping *map=&objects[object];
    *map=(struct mapping){.writable=protect==PAGE_READWRITE,.offset=offset,.size=(size_t)bytes,.reserved=reserved};
    if (path) strcopy(map->path,path,sizeof(map->path));
    memcpy(map->name,name,sizeof(name));
    *error=0;
    return add_handle(handle,object+1,map->writable?MAP_ALL:MAP_READ);
}
static bool access(uint32_t flags,bool *writable) {
    if (flags!=MAP_READ&&flags!=MAP_WRITE&&flags!=(MAP_READ|MAP_WRITE)&&flags!=MAP_ALL) return false;
    *writable=(flags&MAP_WRITE)!=0;
    return true;
}
static uint64_t open_named(const struct win_guest *guest,const uint64_t *a,bool wide,uint32_t *error) {
    uint16_t name[NAME_UNITS]={0};
    bool writable;
    if (!access((uint32_t)a[0],&writable)) return fail(error,UNSUPPORTED);
    if (!a[2]||!mapping_name(guest,a[2],wide,name)) return fail(error,BAD_ARGUMENT);
    unsigned object=named_object(name);
    if (!object) return fail(error,NO_ENTRY);
    if (writable&&!objects[object-1].writable) return fail(error,ACCESS_DENIED);
    struct map_handle *handle=free_handle();
    return handle?add_handle(handle,object,(uint32_t)a[0]):fail(error,NO_MEMORY);
}
static bool view_address(uint64_t size,uint64_t requested,uint64_t *out) {
    uint64_t lowest=image_base+*image_used;
    if (requested) {
        if (requested%GRANULARITY||!room(requested,size,virtual_top)||
            (requested<lowest&&requested+size>image_base)) return false;
        for (unsigned i=0;i<VIEWS;++i)
            if (views[i].object&&requested<views[i].end&&requested+size>views[i].address) return false;
        *out=requested;
        return true;
    }
    uint64_t high=virtual_top;
    while (high>=size) {
        uint64_t start=(high-size)&~(uint64_t)(GRANULARITY-1), limit=high;
        if (start<lowest) return false;
        for (unsigned i=0;i<VIEWS;++i)
            if (views[i].object&&views[i].address<limit&&views[i].end>start) limit=views[i].address;
        if (limit==high) { *out=start; return true; }
        high=limit;
    }
    return false;
}
static uint64_t attach_view(unsigned object,bool writable,uint64_t offset,uint64_t size,
                            uint64_t requested,enum win_view_kind kind,uint32_t *error) {
    uint64_t span=(size+PAGE-1)&~(uint64_t)(PAGE-1), address;
    if (requested%GRANULARITY) return fail(error,MISALIGNED);
    if (!view_address(span,requested,&address)) return fail(error,requested?BAD_ADDRESS:NO_MEMORY);
    for (unsigned i=0;i<VIEWS;++i) {
        if (views[i].object) continue;
        views[i]=(struct view){address,address+span,(size_t)offset,(size_t)size,object,writable,kind};
        ++objects[object-1].refs;
        return address;
    }
    return fail(error,NO_MEMORY);
}
uint64_t win_map_stack(size_t size) {
    return win_map_private(size,VIEW_STACK);
}
uint64_t win_map_private(size_t size,enum win_view_kind kind) {
    if (size>SIZE_MAX-(PAGE-1)) return 0;
    size=(size+PAGE-1)&~(size_t)(PAGE-1);
    unsigned index=0;
    while (index<OBJECTS&&objects[index].refs) ++index;
    size_t offset,reserved;
    if (!size||index==OBJECTS||!allocate_backing(size,&offset,&reserved)) return 0;
    objects[index]=(struct mapping){.offset=offset,.size=size,.reserved=reserved,.writable=true};
    uint32_t error;
    uint64_t address=attach_view(index+1,true,0,size,0,kind,&error);
    if (address) memset(backing+offset,0,size);
    return address;
}
static uint64_t map_view(unsigned id,const uint64_t *a,uint32_t *error) {
    struct map_handle *handle=find_handle(a[0]);
    if (!handle) return fail(error,BAD_HANDLE);
    bool writable;
    if (!access((uint32_t)a[1],&writable)) return fail(error,UNSUPPORTED);
    if ((uint32_t)a[1]&~handle->rights) return fail(error,ACCESS_DENIED);
    uint64_t offset=((uint64_t)(uint32_t)a[2]<<32)|(uint32_t)a[3];
    if (offset%GRANULARITY) return fail(error,MISALIGNED);
    struct mapping *map=&objects[handle->object-1];
    if (offset>=map->size) return fail(error,BAD_ARGUMENT);
    uint64_t size=a[4]?a[4]:map->size-offset;
    if (!room(offset,size,map->size)||size>UINT64_MAX-(PAGE-1)) return fail(error,BAD_ARGUMENT);
    return attach_view(handle->object,writable,offset,size,id==MAP_VIEW_EX?a[5]:0,VIEW_SECTION,error);
}
bool win_map_release(uint64_t address,enum win_view_kind kind) {
    for (unsigned i=0;i<VIEWS;++i) {
        struct view *view=&views[i];
        if (!view->object||view->address!=address||view->kind!=kind) continue;
        if (objects[view->object-1].sparse)
            for (unsigned j=0;j<OBJECTS;++j)
                if (objects[j].owner==view->object) objects[j]=(struct mapping){0};
        release(view->object);
        *view=(struct view){0};
        return true;
    }
    return false;
}
void win_map_stack_release(uint64_t address) {
    (void)win_map_release(address,VIEW_STACK);
}
#include "win_virtual.inc"
#include "win_heap.inc"

uint64_t win_map_call(unsigned id,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    if (id>=PROCESS_HEAP) return heap_call(id,guest,a,error);
    if (id==CREATE_MAP||id==CREATE_MAP_A) return create(guest,a,id==CREATE_MAP,error);
    if (id==OPEN_MAP||id==OPEN_MAP_A) return open_named(guest,a,id==OPEN_MAP,error);
    if (id==MAP_VIEW||id==MAP_VIEW_EX) return map_view(id,a,error);
    if (id==FLUSH_VIEW) {
        /* Writable sections are pagefile-backed, so a valid view has no disk write to flush. */
        if (a[1]>SIZE_MAX||!win_map_memory(a[0],(size_t)a[1],false,NULL)) return fail(error,BAD_ADDRESS);
        return 1;
    }
    return win_map_release(a[0],VIEW_SECTION)?1:fail(error,BAD_ADDRESS);
}

unsigned win_map_handle_count(void) {
    unsigned count=0;
    for (unsigned i=0;i<sizeof(handles)/sizeof(*handles);i++) {
        count+=handles[i].handle!=0;
    }
    return count;
}

const char *win_map_path(uint64_t address) {
    for (unsigned i=0;i<VIEWS;i++) {
        const struct view *v=&views[i];
        if (v->object&&address-v->address<v->size) {
            const char *path=objects[v->object-1].path;
            return *path?path:NULL;
        }
    }
    return NULL;
}
size_t win_map_bytes(void) {
    size_t used=*image_used+child_bytes;
    for (unsigned i=0;i<OBJECTS;i++)
        if (objects[i].refs) used+=objects[i].reserved;
    return used;
}

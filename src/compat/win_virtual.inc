/* SPDX-License-Identifier: GPL-2.0-only */
static struct view *view_at(uint64_t address) {
    for (unsigned i=0;i<VIEWS;++i)
        if (views[i].object&&address>=views[i].address&&address<views[i].end) return &views[i];
    return NULL;
}
bool win_virtual_code(uint64_t address,size_t length) {
    struct view *v=view_at(address);
    if (!v||v->kind!=VIEW_VIRTUAL||!length||length>v->end-address) return false;
    size_t first=(address-v->address)/PAGE,last=(address-v->address+length-1)/PAGE;
    for (size_t i=first;i<=last;++i) if (page_modes(v)[i]<16) return false;
    return true;
}
static uint64_t query_pages(const struct win_guest *g,const uint64_t *a,uint32_t *error) {
    unsigned word=g->word,bytes=word==8?48:28;
    uint64_t page=a[0]&~4095ull,base=0,end=virtual_top;
    unsigned state=0x10000,type=0,mode=0,initial=0;
    if (page>=end||a[2]<bytes) return fail(error,BAD_ARGUMENT);
    uint8_t *out=g->memory(g->context,a[1],bytes);
    if (!out) return fail(error,BAD_ADDRESS);
    struct view *v=view_at(page);
    if (v) {
        base=v->address;
        end=v->end;
        type=v->kind==VIEW_SECTION?0x40000:0x20000;
        mode=initial=v->writable?4:2;
        if (v->kind==VIEW_VIRTUAL) {
            uint8_t *m=page_modes(v);
            size_t i=(page-base)/PAGE;
            mode=m[i];
            initial=m[v->size/PAGE];
            while (i<v->size/PAGE&&m[i]==mode) ++i;
            end=base+i*PAGE;
        }
        state=mode?0x1000:0x2000;
    } else if (page>=image_base&&page-image_base<*image_used) {
        base=image_base;
        end=(base+*image_used+4095)&~4095ull;
        state=0x1000;
        type=0x1000000;
        mode=initial=32;
    } else {
        if (page<image_base) end=image_base;
        for (unsigned i=0;i<VIEWS;++i)
            if (views[i].object&&views[i].address>page&&views[i].address<end) end=views[i].address;
    }
    uint64_t size=end-page;
    memset(out,0,bytes);
    memcpy(out,&page,word);
    memcpy(out+word,&base,word);
    memcpy(out+2*word,&initial,4);
    memcpy(out+3*word,&size,word);
    memcpy(out+4*word,&state,4);
    memcpy(out+4*word+4,&mode,4);
    memcpy(out+4*word+8,&type,4);
    return bytes;
}
/* Reserve address space separately from physical backing. Back nearby
   commitments together, but leave untouched portions of large pools unmapped. */
static struct mapping *extent(unsigned owner,size_t at) {
    for (unsigned j=0;j<OBJECTS;++j) {
        struct mapping *m=&objects[j];
        if (m->owner==owner&&at>=m->first&&at-m->first<m->size) return m;
    }
    return NULL;
}
static bool commit_extents(const struct view *v,size_t first,size_t end) {
    unsigned created[OBJECTS],n=0;
    while (first<end) {
        struct mapping *m=extent(v->object,first);
        if (m) { first=m->first+m->size; continue; }
        size_t low=first&~(size_t)(GRANULARITY-1);
        size_t high=(end+GRANULARITY-1)&~(size_t)(GRANULARITY-1);
        if (high>v->size) high=v->size;
        unsigned slot=OBJECTS;
        for (unsigned i=0;i<OBJECTS;++i) {
            m=&objects[i];
            if (!m->refs) slot=i;
            if (m->owner==v->object&&m->first>first&&m->first<high) high=m->first;
        }
        size_t offset,reserved;
        if (slot==OBJECTS||!allocate_backing(high-low,&offset,&reserved)) {
            while (n) objects[created[--n]]=(struct mapping){0};
            return false;
        }
        objects[slot]=(struct mapping){.refs=1,.owner=v->object,.first=low,.size=high-low,
                                      .offset=offset,.reserved=reserved};
        created[n++]=slot;
        first=high;
    }
    return true;
}
uint64_t win_virtual(enum virtual_op op,const struct win_guest *g,const uint64_t *a,uint32_t *error) {
    if (op==VM_QUERY) return query_pages(g,a,error);
    uint64_t start=a[0]&~4095ull;
    unsigned flags=a[2],mode=op==VM_ALLOC?(unsigned)a[3]:flags;
    struct view *v=view_at(start);
    if (op==VM_FREE&&flags==0x8000) {
        if (a[1]) return fail(error,BAD_ARGUMENT);
        return win_map_release(a[0],VIEW_VIRTUAL)?1:fail(error,BAD_ADDRESS);
    }
    if (op==VM_FREE&&flags!=0x4000) return fail(error,BAD_ARGUMENT);
    if ((op==VM_ALLOC||op==VM_PROTECT)&&mode!=1&&mode!=2&&mode!=4&&mode!=16&&mode!=32&&mode!=64)
        return fail(error,BAD_ARGUMENT);
    if (a[0]>=virtual_top||a[1]>virtual_top-a[0]) return fail(error,BAD_ADDRESS);
    uint64_t end=(a[0]+a[1]+4095)&~4095ull;
    if (!a[1]) {
        if (op!=VM_FREE||!v||a[0]!=v->address) return fail(error,BAD_ARGUMENT);
        end=v->end;
    }
    if (op==VM_ALLOC) {
        if (!(flags&0x3000)||(flags&~0x103000u)) return fail(error,BAD_ARGUMENT);
        if (!a[0]||(flags&0x2000)) {
            start&=~65535ull;
            if (a[0]&&!start) return fail(error,BAD_ADDRESS);
            bool sparse=!(flags&0x1000);
            uint64_t size=end-start,total=(sparse?0:size)+size/PAGE+1;
            if (size>SIZE_MAX) return fail(error,NO_MEMORY);
            unsigned i=0;
            while (i<OBJECTS&&objects[i].refs) ++i;
            size_t offset,reserved;
            if (i==OBJECTS||total>SIZE_MAX||!allocate_backing(total,&offset,&reserved)) return fail(error,NO_MEMORY);
            uint64_t addr=attach_view(i+1,true,0,size,start,VIEW_VIRTUAL,error);
            if (!addr) return 0;
            objects[i]=(struct mapping){.refs=1,.offset=offset,.size=size,.reserved=reserved,.writable=true,.sparse=sparse};
            uint8_t *m=backing+offset+(sparse?0:size);
            memset(m,(flags&0x1000)?mode:0,size/PAGE);
            m[size/PAGE]=mode;
            if (flags&0x1000) memset(backing+offset,0,size);
            return addr;
        }
    }
    if (!v||v->kind!=VIEW_VIRTUAL||end>v->end) return fail(error,BAD_ADDRESS);
    size_t first=(start-v->address)/PAGE,last=(end-v->address)/PAGE;
    uint8_t *m=page_modes(v),*data=backing+objects[v->object-1].offset;
    bool sparse=objects[v->object-1].sparse;
    if (sparse&&op==VM_ALLOC&&!commit_extents(v,first*PAGE,last*PAGE)) return fail(error,NO_MEMORY);
    if (op==VM_PROTECT||op==VM_DISCARD) {
        for (size_t i=first;i<last;++i)
            if (!m[i]||(op==VM_DISCARD&&m[i]!=4&&m[i]!=64)) return fail(error,BAD_ADDRESS);
        if (op==VM_PROTECT) {
            uint8_t *out=g->memory(g->context,a[3],4);
            if (!out) return fail(error,BAD_ADDRESS);
            unsigned old=m[first];
            memcpy(out,&old,4);
        }
    }
    for (size_t i=first;i<last;++i) {
        if (op==VM_DISCARD||(op==VM_ALLOC&&!m[i])) {
            if (sparse) {
                struct mapping *part=extent(v->object,i*PAGE);
                if (!part) return fail(error,BAD_ADDRESS);
                memset(backing+part->offset+(i*PAGE-part->first),0,PAGE);
            } else memset(data+i*PAGE,0,PAGE);
        }
        if (op==VM_FREE) m[i]=0;
        else if (op==VM_PROTECT||(op==VM_ALLOC&&!m[i])) m[i]=mode;
    }
    if (sparse&&op==VM_FREE) {
        for (unsigned j=0;j<OBJECTS;++j) {
            struct mapping *part=&objects[j];
            if (part->owner!=v->object) continue;
            size_t i=part->first/PAGE,stop=i+part->size/PAGE;
            while (i<stop&&!m[i]) ++i;
            if (i==stop) *part=(struct mapping){0};
        }
    }
    return op==VM_ALLOC?start:1;
}

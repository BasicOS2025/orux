/* SPDX-License-Identifier: GPL-2.0-only */
/* Each private view is a sequence of aligned blocks. Never trust a guest
   header until the complete span has been checked against its owning view. */
struct heap_block { uint64_t span,requested; };
#define HEAP_UNUSED UINT64_MAX
static bool heap_valid_block(const struct heap_block *b,size_t left) {
    return left>=sizeof(*b)&&b->span>=32&&!(b->span&15)&&b->span<=left&&
        (b->requested==HEAP_UNUSED||b->requested<=b->span-sizeof(*b));
}
static uint64_t heap_extend(unsigned index,size_t minimum) {
    uint64_t total=0;
    for (unsigned i=0;i<VIEWS;i++) if (heap_owner[i]==index+1) total+=views[i].size;
    size_t size=minimum<GRANULARITY?GRANULARITY:minimum;
    if (heaps[index].maximum) {
        if (!room(total,minimum,heaps[index].maximum)) return 0;
        if (size>heaps[index].maximum-total) size=heaps[index].maximum-total;
    }
    uint64_t base=win_map_private(size,VIEW_HEAP);
    if (!base) return 0;
    for (unsigned i=0;i<VIEWS;i++) if (views[i].address==base) {
        heap_owner[i]=index+1;
        struct heap_block *b=(void *)win_map_memory(base,size,true,NULL);
        *b=(struct heap_block){size,HEAP_UNUSED};
        return base;
    }
    return 0;
}
static void heap_split(struct heap_block *b,size_t span,size_t requested) {
    if (b->span-span>=32) {
        struct heap_block *tail=(void *)((uint8_t *)b+span);
        *tail=(struct heap_block){b->span-span,HEAP_UNUSED};
        b->span=span;
    }
    b->requested=requested;
}
static uint64_t heap_blocks(unsigned index,unsigned id,const struct win_guest *g,
                            const uint64_t *a,uint32_t *error) {
    bool walk=id==WALK_HEAP,allocate=id==ALLOC_HEAP,resize=id==REALLOC_HEAP;
    unsigned word=g->word;
    uint8_t *entry=walk?g->memory(g->context,a[1],word==8?40:28):NULL;
    if (walk&&!entry) return fail(error,BAD_ARGUMENT);
    uint64_t target=walk?(word==8?disk_le64(entry):le32(entry)):a[2];
    uint64_t request=allocate?a[2]:resize?a[3]:0;
    if (request>SIZE_MAX-32) return fail(error,NO_MEMORY);
    size_t span=16+(((request?request:1)+15)&~UINT64_C(15));
    bool next=walk&&!target,extended=false;
    if (id==FREE_HEAP&&!target) return 1;
    for (;;) {
        for (unsigned i=0;i<VIEWS;i++) {
            if (heap_owner[i]!=index+1) continue;
            struct view *v=&views[i];
            uint8_t *data=win_map_memory(v->address,v->size,true,NULL);
            if (!data) return fail(error,BAD_ADDRESS);
            for (size_t offset=0;offset<v->size;) {
                struct heap_block *b=(void *)(data+offset);
                size_t left=v->size-offset;
                if (!heap_valid_block(b,left)) return fail(error,13);
                uint64_t address=v->address+offset+16;
                if ((allocate&&b->requested==HEAP_UNUSED)||(resize&&address==target&&b->requested!=HEAP_UNUSED)) {
                    while (b->span<span&&b->span<left) {
                        struct heap_block *tail=(void *)(data+offset+b->span);
                        if (!heap_valid_block(tail,left-b->span)) return fail(error,13);
                        if (tail->requested!=HEAP_UNUSED) break;
                        b->span+=tail->span;
                    }
                    size_t old=allocate?0:b->requested;
                    if (b->span>=span) {
                        heap_split(b,span,request);
                        if ((a[1]&8)&&request>old) memset(data+offset+16+old,0,request-old);
                        return address;
                    }
                    if (resize) {
                        if (a[1]&16) return fail(error,NO_MEMORY);
                        uint64_t args[]={a[0],a[1],request};
                        uint64_t replacement=heap_blocks(index,ALLOC_HEAP,g,args,error);
                        if (!replacement) return 0;
                        memcpy(win_map_memory(replacement,old,true,NULL),data+offset+16,old);
                        b->requested=HEAP_UNUSED;
                        return replacement;
                    }
                } else if (b->requested!=HEAP_UNUSED) {
                    if (next) {
                        memset(entry,0,word==8?40:28);
                        memcpy(entry,&address,word);
                        memcpy(entry+word,&b->requested,4);
                        entry[word+4]=16;
                        entry[word+5]=i;
                        entry[word+6]=4; /* PROCESS_HEAP_ENTRY_BUSY */
                        return 1;
                    }
                    if (target==address) {
                        if (walk) next=true;
                        if (id==SIZE_HEAP) return b->requested;
                        if (id==VALIDATE_HEAP) return 1;
                        if (id==FREE_HEAP) { b->requested=HEAP_UNUSED; return 1; }
                    }
                }
                offset+=b->span;
            }
        }
        if (!allocate) break;
        if (extended||!heap_extend(index,span)) return fail(error,NO_MEMORY);
        extended=true;
    }
    if (id==VALIDATE_HEAP&&!target) return 1;
    *error=next?259:BAD_ARGUMENT;
    return id==SIZE_HEAP?UINT64_MAX:0;
}
static uint64_t heap_call(unsigned id,const struct win_guest *g,const uint64_t *a,uint32_t *error) {
    if (id==PROCESS_HEAP) return heaps[0].handle;
    if (id==PROCESS_HEAPS) {
        unsigned count=0;
        for (unsigned i=0;i<OBJECTS;i++) count+=heaps[i].handle!=0;
        if ((uint32_t)a[0]<count) return count;
        uint8_t *out=g->memory(g->context,a[1],count*g->word);
        if (!out) return fail(error,BAD_ARGUMENT);
        for (unsigned i=0;i<OBJECTS;i++) if (heaps[i].handle) {
            memcpy(out,&heaps[i].handle,g->word);
            out+=g->word;
        }
        return count;
    }
    if (id==CREATE_HEAP) {
        if (a[0]&~1ull||a[1]>SIZE_MAX-4095||a[2]>SIZE_MAX-4095) return fail(error,BAD_ARGUMENT);
        size_t initial=(a[1]+4095)&~4095ull,maximum=(a[2]+4095)&~4095ull;
        if (maximum&&initial>maximum) return fail(error,BAD_ARGUMENT);
        for (unsigned i=1;i<OBJECTS;i++) if (!heaps[i].handle) {
            heaps[i]=(struct heap_state){.handle=heap_serial++,.maximum=maximum};
            if (!heap_extend(i,initial?initial:4096)) { heaps[i].handle=0; break; }
            return heaps[i].handle;
        }
        return fail(error,NO_MEMORY);
    }
    unsigned index=0;
    while (index<OBJECTS&&(!a[0]||heaps[index].handle!=a[0])) index++;
    if (index==OBJECTS) return fail(error,BAD_HANDLE);
    struct heap_state *heap=&heaps[index];
    if (heap->depth&&heap->owner!=g->tid) return fail(error,170);
    switch (id) {
    case LOCK_HEAP:
        heap->owner=g->tid;
        ++heap->depth;
        return 1;
    case UNLOCK_HEAP:
        if (!heap->depth) return fail(error,158);
        --heap->depth;
        return 1;
    case DESTROY_HEAP:
        if (!index) return fail(error,BAD_ARGUMENT);
        for (unsigned i=0;i<VIEWS;i++) if (heap_owner[i]==index+1) {
            win_map_release(views[i].address,VIEW_HEAP);
            heap_owner[i]=0;
        }
        *heap=(struct heap_state){0};
        return 1;
    case HEAP_INFO:
        if (a[1]==0&&a[3]==4) {
            const uint8_t *mode=win_guest_input(g,a[2],4);
            if (mode&&!le32(mode)) return 1;
        }
        return fail(error,UNSUPPORTED);
    default: return heap_blocks(index,id,g,a,error);
    }
}

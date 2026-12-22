/* SPDX-License-Identifier: GPL-2.0-only */
/* Performance counters describe the PE interpreter's resident arena. */
static unsigned live_threads(const struct vm *vm) {
    unsigned count=1;
    for (unsigned i=0;i<WORKERS;i++) {
        enum worker_phase phase=vm->workers[i].phase;
        if (phase==WORKER_RUNNING||phase==WORKER_QUEUED) count++;
    }
    return count;
}
static enum call_result pe_memory_query(struct vm *vm,unsigned fn) {
    unsigned word=vm->long_mode?8:4;
    unsigned count=fn==WIN_PERFORMANCE?2:fn==WIN_WORKING_SET?3:
        fn==WIN_MAPPED_NAME||fn==WIN_PREFETCH?4:5;
    uint64_t a[5]={0};
    for (unsigned i=0;i<count;i++) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
    if (!vm->long_mode) vm->cpu.r[SP]+=word*count;
    vm->cpu.r[AX]=0;
    if (fn==WIN_PERFORMANCE) {
        unsigned size=word==8?104:56;
        if ((uint32_t)a[1]<size) { vm->cpu.last_error=122; return CALL_CONTINUE; }
        uint8_t *out=memory(vm,a[0],size);
        if (!out) return CALL_FAIL;
        memset(out,0,size);
        put_u32(out,size);
        uint64_t total=arena_capacity/4096,used=(win_map_bytes()+4095)/4096;
        if (used>total) used=total;
        if (used>vm->peak_pages) vm->peak_pages=used;
        uint64_t fields[]={used,total,vm->peak_pages,total,total-used,0,0,0,0,4096};
        for (unsigned i=0;i<10;i++) put_pointer(out+(i+1)*word,fields[i],word);
        unsigned processes=1,threads=live_threads(vm);
        if (!vm->child&&pending_child) { processes++; threads+=live_threads(&child_vm); }
        put_u32(out+11*word,process_handle_count(vm));
        put_u32(out+11*word+4,processes);
        put_u32(out+11*word+8,threads);
    } else if (!self_access(vm,a[0],fn==WIN_READ_MEMORY?PROC_READ:fn==WIN_WRITE_MEMORY?PROC_WRITE|8:PROC_QUERY)) {
        vm->cpu.last_error=6;
        return CALL_CONTINUE;
    } else if (fn==WIN_MAPPED_NAME) {
        const char *name=win_map_path(a[1]);
        bool module=false;
        for (unsigned i=0;!name&&i<vm->image_count;i++) {
            const struct pe_image *image=&vm->images[i];
            if (a[1]-vm->base-image->offset<image->size) {
                name=image->name;
                module=true;
            }
        }
        if (!name) { vm->cpu.last_error=487; return CALL_CONTINUE; }
        const struct win_guest guest=windows_guest(vm);
        vm->cpu.r[AX]=win_mapped_name(&guest,name,module,a[2],a[3],&vm->cpu.last_error);
        return CALL_CONTINUE;
    } else if (fn==WIN_WORKING_SET) {
        unsigned bytes=a[2];
        if (!bytes||bytes%(2*word)) { vm->cpu.last_error=87; return CALL_CONTINUE; }
        uint8_t *out=memory(vm,a[1],bytes);
        if (!out) return CALL_FAIL;
        for (size_t i=0;i<bytes;i+=2*word) {
            uint64_t addr=read_pointer(out+i,word),flags=0;
            if (read_memory(vm,addr,1)) {
                unsigned protection=memory(vm,addr,1)?4:2;
                if (executable_address(vm,addr)) protection<<=4;
                flags=1|(protection<<4);
            }
            put_pointer(out+i+word,flags,word);
        }
    } else if (fn==WIN_PREFETCH) {
        /* All committed guest pages are already resident. */
        if (a[3]||!a[1]||a[1]>SIZE_MAX/(2*word)) { vm->cpu.last_error=87; return CALL_CONTINUE; }
        const uint8_t *ranges=read_memory(vm,a[2],a[1]*2*word);
        if (!ranges) return CALL_FAIL;
        for (size_t i=0;i<a[1];i++,ranges+=2*word) {
            uint64_t addr=read_pointer(ranges,word),n=read_pointer(ranges+word,word);
            if (!n||n>SIZE_MAX||!read_memory(vm,addr,n)) {
                vm->cpu.last_error=487;
                return CALL_CONTINUE;
            }
        }
    } else {
        bool write=fn==WIN_WRITE_MEMORY;
        uint8_t *done=a[4]?memory(vm,a[4],word):NULL;
        if (a[4]&&!done) return CALL_FAIL;
        if (a[3]>SIZE_MAX) { vm->cpu.last_error=87; return CALL_CONTINUE; }
        if (a[3]) {
            const uint8_t *src=read_memory(vm,a[write?2:1],a[3]);
            uint8_t *dst=memory(vm,a[write?1:2],a[3]);
            if (!src||!dst) {
                if (done) put_pointer(done,0,word);
                vm->cpu.last_error=299;
                return CALL_CONTINUE;
            }
            wine_memmove(dst,src,a[3]);
        }
        if (done) put_pointer(done,a[3],word);
    }
    vm->cpu.r[AX]=1;
    return CALL_CONTINUE;
}

static enum call_result virtual_call(struct vm *vm,unsigned fn) {
    unsigned index=fn-WIN_VIRTUALALLOC,ex=index&1;
    enum virtual_op op=index/2;
    const unsigned counts[]={4,3,4,3,2};
    unsigned n=counts[op]+ex;
    uint64_t args[5]={0};
    for (unsigned i=0;i<n;i++) if (!win_argument(vm,i,&args[i])) return CALL_FAIL;
    if (!vm->long_mode) vm->cpu.r[SP]+=4*n;
    if (ex&&!self_access(vm,args[0],op==VM_QUERY?PROC_QUERY:8)) {
        vm->cpu.last_error=6;
        vm->cpu.r[AX]=0;
    } else {
        const struct win_guest guest=windows_guest(vm);
        uint32_t error=0;
        const uint64_t *a=args+ex;
#ifdef ORUX_TRACE_PE_IMPORTS
        if (op==VM_ALLOC) { print("ALLOC "); for (unsigned i=0;i<4;i++) {print_guest_address(a[i]); print(" ");} print("\n"); }
#endif
        uint64_t offset=a[0]-vm->base;
        if ((op==VM_PROTECT||op==VM_QUERY)&&offset<arena_size&&offset<=UINT32_MAX) {
            size_t page=offset>>12;
            unsigned old=image_mode[page]?image_mode[page]:4;
            vm->cpu.r[AX]=0;
            if (op==VM_PROTECT) {
                unsigned mode=a[2];
                uint8_t *out=memory(vm,a[3],4);
                if (!out||!a[1]||a[1]>arena_size-offset||a[1]>UINT32_MAX-offset) error=487;
                else if (mode!=1&&mode!=2&&mode!=4&&mode!=16&&mode!=32&&mode!=64) error=87;
                else {
                    put_u32(out,old);
                    memset(image_mode+page,mode,((offset+a[1]-1)>>12)-page+1);
                    vm->cpu.r[AX]=1;
                }
            } else {
                vm->cpu.r[AX]=win_virtual(op,&guest,a,&error);
                if (!error) {
                    unsigned word=guest.word;
                    uint8_t *out=memory(vm,a[1],vm->cpu.r[AX]);
                    size_t end=page+1;
                    while (end<sizeof(image_mode)&&(end<<12)<arena_size&&image_mode[end]==image_mode[page]) ++end;
                    put_pointer(out+3*word,(end-page)*4096,word);
                    put_u32(out+4*word+4,old);
                    for (unsigned i=0;i<vm->image_count;++i) {
                        const struct pe_image *im=&vm->images[i];
                        if (offset-im->offset<im->size) put_pointer(out+word,vm->base+im->offset,word);
                    }
                }
            }
        } else vm->cpu.r[AX]=win_virtual(op,&guest,args+ex,&error);
        if (op==VM_DISCARD) vm->cpu.r[AX]=error;
        else if (error) vm->cpu.last_error=error;
    }
    return CALL_CONTINUE;
}

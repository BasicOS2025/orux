/* SPDX-License-Identifier: GPL-2.0-only */
static bool setup_teb(struct vm *vm) {
    size_t bytes=0x4000;
    for (unsigned i=0;i<vm->image_count;i++) {
        const struct pe_image *im=&vm->images[i];
        if (!im->tls.rva) continue;
        if (im->tls.size<40||!image_range(im,im->tls.rva,40)) return false;
        const uint8_t *t=arena+im->offset+im->tls.rva;
        uint64_t start=disk_le64(t),end=disk_le64(t+8),length=end-start;
        if (length>im->size||length+le32(t+32)+4096>SIZE_MAX-bytes) return false;
        bytes+=(length+le32(t+32)+4095)&~4095ull;
    }
    uint64_t addr=win_map_private(bytes,VIEW_TEB);
    if (!addr) return false;
    vm->cpu.teb=addr;
    uint8_t *teb=win_map_memory(addr,bytes,true,NULL);
    put_pointer(teb+8,vm->cpu.stack_high,8);
    put_pointer(teb+16,vm->cpu.stack_low,8);
    put_pointer(teb+0x30,addr,8);
    put_pointer(teb+0x40,vm->pid,8);
    put_pointer(teb+0x48,vm->cpu.tid?vm->cpu.tid:1,8);
    put_pointer(teb+0x58,addr+0x2000,8);
    if (!vm->peb) {
        vm->peb=addr+0x3000;
        put_pointer(teb+0x3010,vm->base,8);
        /* The PEB points to an RTL_CRITICAL_SECTION shared by all TEBs. */
        put_pointer(teb+0x3110,vm->peb+0x800,8);
        put_u32(teb+0x3808,UINT32_MAX);
        put_u32(teb+0x3118,10);
        put_u32(teb+0x3120,19045);
    }
    put_pointer(teb+0x60,vm->peb,8);
    size_t offset=0x4000;
    for (unsigned i=0;i<vm->image_count;i++) {
        const struct pe_image *im=&vm->images[i];
        if (!im->tls.rva) continue;
        const uint8_t *t=arena+im->offset+im->tls.rva;
        uint64_t start=disk_le64(t),length=disk_le64(t+8)-start;
        const uint8_t *src=read_memory(vm,start,length);
        uint8_t *index=memory(vm,disk_le64(t+16),4);
        if (!index||(length&&!src)||length>bytes-offset) return false;
        if (length) memcpy(teb+offset,src,length);
        put_u32(index,i);
        put_pointer(teb+0x2000+i*8,addr+offset,8);
        offset+=(length+le32(t+32)+4095)&~4095ull;
        if (offset>bytes) return false;
    }
    return true;
}
static bool attach_call(struct vm *vm,uint64_t base,uint64_t address,bool dll) {
    if (!executable_address(vm,address)) return false;
    uint64_t regs[16],ip=vm->cpu.ip;
    memcpy(regs,vm->cpu.r,sizeof(regs));
    uint64_t sp=(regs[SP]&~15ull)-40;
    uint8_t *frame=memory(vm,sp,40);
    if (!frame) return false;
    memset(frame,0,40);
    vm->cpu.r[SP]=sp;
    vm->cpu.r[CX]=base;
    vm->cpu.r[DX]=1;
    vm->cpu.r[8]=vm->peb;
    vm->cpu.ip=address;
    uint8_t *lock=memory(vm,vm->peb+0x800,40);
    if (!lock) return false;
    put_u32(lock+8,0);
    put_u32(lock+12,1);
    put_pointer(lock+16,vm->cpu.tid?vm->cpu.tid:1,8);
    vm->cpu.attaching=true;
    bool ok=interpret_loop(vm,sp);
    vm->cpu.attaching=false;
    put_pointer(lock+16,0,8);
    put_u32(lock+12,0);
    put_u32(lock+8,UINT32_MAX);
    if (!ok||vm->process_exit) return ok;
    if (dll&&!(uint32_t)vm->cpu.r[AX]) {
        status(vm,0xc0000142u);
        return true;
    }
    memcpy(vm->cpu.r,regs,sizeof(regs));
    vm->cpu.ip=ip;
    return true;
}
static bool start_program(struct vm *vm,uint64_t sp) {
    if (vm->windows&&vm->long_mode) {
        if (!setup_teb(vm)) return false;
        for (unsigned n=vm->image_count;n;n--) {
            const struct pe_image *im=&vm->images[n-1];
            uint64_t base=vm->base+im->offset;
            if (im->tls.rva) {
                uint64_t list=disk_le64(arena+im->offset+im->tls.rva+24);
                while (list) {
                    if (list<base||list-base>im->size-8) return false;
                    const uint8_t *p=read_memory(vm,list,8);
                    if (!p) return false;
                    uint64_t target=disk_le64(p);
                    if (!target) break;
                    if (!attach_call(vm,base,target,false)) return false;
                    if (vm->process_exit) return true;
                    list+=8;
                }
            }
            if (n>1&&im->entry_rva&&!attach_call(vm,base,base+im->entry_rva,true)) return false;
            if (vm->process_exit) return true;
        }
    }
    return interpret_loop(vm,sp);
}

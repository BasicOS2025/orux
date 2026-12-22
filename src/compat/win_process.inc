/* SPDX-License-Identifier: GPL-2.0-only */
/* Process IDs and handles refer only to the current PE interpreter tree. */
static enum call_result guest_process_call(struct vm *vm,unsigned fn) {
    unsigned count=fn==WIN_OPEN_PROCESS?3:fn==WIN_NT_QUERY_PROCESS?5:2;
    unsigned word=vm->long_mode?8:4;
    uint64_t a[5]={0};
    for (unsigned i=0;i<count;i++) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
    if (!vm->long_mode) vm->cpu.r[SP]+=count*4;
    if (fn==WIN_NT_INIT_STRING) {
        uint8_t *out=memory(vm,a[0],2*word);
        if (!out) return CALL_FAIL;
        unsigned length=0;
        if (a[1]) while (length<65532) {
            if (a[1]>UINT64_MAX-length) return CALL_FAIL;
            const uint8_t *unit=read_memory(vm,a[1]+length,2);
            if (!unit) return CALL_FAIL;
            if (!le16(unit)) break;
            length+=2;
        }
        memset(out,0,2*word);
        put_pointer(out,length,2);
        put_pointer(out+2,a[1]?length+2:0,2);
        put_pointer(out+word,a[1],word);
        return CALL_CONTINUE;
    }
    vm->cpu.r[AX]=0;
    if (fn==WIN_OPEN_PROCESS) {
        unsigned pid=a[2],access=a[0];
        struct child_process *child=NULL;
        if (!vm->child&&pid&&pid!=vm->pid)
            for (unsigned i=0;i<CHILD_RECORDS;i++)
                if (children[i].phase!=PROCESS_UNUSED&&children[i].pid==pid) child=&children[i];
        if (!pid||(!child&&pid!=vm->pid)) { vm->cpu.last_error=87; return CALL_CONTINUE; }
        if ((uint32_t)a[1]) { vm->cpu.last_error=50; return CALL_CONTINUE; }
        if (access&~0x1fffffu) { vm->cpu.last_error=5; return CALL_CONTINUE; }
        if (access&PROC_QUERY) access|=PROC_LIMITED;
        for (unsigned i=0;i<32;i++) if (!vm->process_refs[i].handle) {
            if (vm->ref_serial>=0xffffff) break;
            unsigned handle=0x59000000u+(++vm->ref_serial);
            vm->process_refs[i]=(struct process_ref){handle,access,child};
            if (child) ++child->open_refs;
            vm->cpu.r[AX]=handle;
            return CALL_CONTINUE;
        }
        vm->cpu.last_error=4;
        return CALL_CONTINUE;
    }
    struct process_ref *ref=process_ref(vm,a[0]);
    struct child_process *child=ref?ref->child:child_handle(vm,a[0],false);
    bool self=self_access(vm,a[0],0);
    if (!self&&!child) {
        if (fn==WIN_NT_QUERY_PROCESS) vm->cpu.r[AX]=0xc0000008u;
        else vm->cpu.last_error=6;
        return CALL_CONTINUE;
    }
    if (fn==WIN_TERMINATE) {
        if ((ref&&!(ref->access&PROC_TERMINATE))||(child&&child!=pending_child)) {
            vm->cpu.last_error=5;
            return CALL_CONTINUE;
        }
        if (self) { status(vm,a[1]); return CALL_EXIT; }
        struct arena_context parent;
        if (!enter_child(&parent,0)) { vm->cpu.last_error=8; return CALL_CONTINUE; }
        finish_child(a[1]);
        leave_child(&parent,true);
        vm->cpu.r[AX]=1;
        return CALL_CONTINUE;
    }
    if (ref&&!(ref->access&PROC_LIMITED)) { vm->cpu.r[AX]=0xc0000022u; return CALL_CONTINUE; }
    unsigned kind=a[1],size;
    switch (kind) {
    case 0: size=6*word; break; /* ProcessBasicInformation */
    case 7: size=word; break; /* ProcessDebugPort */
    case 20: size=4; break; /* ProcessHandleCount */
    case 31: size=4; break; /* ProcessDebugFlags */
    default: vm->cpu.r[AX]=0xc0000003u; return CALL_CONTINUE;
    }
    if (a[4]) {
        uint8_t *returned=memory(vm,a[4],4);
        if (!returned) return CALL_FAIL;
        put_u32(returned,size);
    }
    if ((uint32_t)a[3]!=size) { vm->cpu.r[AX]=0xc0000004u; return CALL_CONTINUE; }
    uint8_t *out=memory(vm,a[2],size);
    if (!out) { vm->cpu.r[AX]=0xc0000005u; return CALL_CONTINUE; }
    memset(out,0,size);
    if (kind==0) {
        put_u32(out,child&&child->phase==PROCESS_EXITED?child->code:259);
        if (self&&word==8) put_pointer(out+word,vm->peb,word);
        put_pointer(out+2*word,1,word);
        put_u32(out+3*word,8);
        put_pointer(out+4*word,child?child->pid:vm->pid,word);
        put_pointer(out+5*word,child?vm->pid:vm->child?1:0,word);
    } else if (kind==20) {
        if (!self) vm->cpu.r[AX]=0xc00000bbu;
        else put_u32(out,process_handle_count(vm));
    } else if (kind==31) put_u32(out,1);
    return CALL_CONTINUE;
}

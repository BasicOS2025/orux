/* SPDX-License-Identifier: GPL-2.0-only */
/* Resume the original PE caller only after the guest callback returns. */
static enum call_result once_finish(struct vm *vm) {
    struct thread_context *cpu=&vm->cpu;
    struct once_call *call=&cpu->once[--cpu->once_depth];
    unsigned word=vm->long_mode?8:4;
    uint8_t *state=memory(vm,call->address,word);
    uint8_t *result=call->result?memory(vm,call->result,word):NULL;
    const uint8_t *slot=read_memory(vm,call->frame+40,word);
    if (!slot||!state||(call->result&&!result)) return CALL_FAIL;
    uint64_t context=read_pointer(slot,word);
    bool success=(uint32_t)cpu->r[AX]!=0;
    if (success&&(context&3)) { success=false; cpu->last_error=87; }
    put_pointer(state,success?context|2:0,word);
    if (success&&result) put_pointer(result,context,word);
    cpu->ip=call->ip;
    cpu->r[SP]=call->sp;
    cpu->r[AX]=success;
    return CALL_CONTINUE;
}
static enum call_result once_start(struct vm *vm) {
    struct thread_context *cpu=&vm->cpu;
    unsigned word=vm->long_mode?8:4;
    uint64_t a[4];
    for (unsigned i=0;i<4;i++) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
    uint64_t sp=cpu->r[SP];
    if (!vm->long_mode) cpu->r[SP]+=16;
    cpu->r[AX]=0;
    uint8_t *state=memory(vm,a[0],word);
    uint8_t *result=a[3]?memory(vm,a[3],word):NULL;
    if (!a[0]||!state||(a[0]&(word-1))||(a[3]&&!result)) {
        cpu->last_error=87;
        return CALL_CONTINUE;
    }
    uint64_t value=read_pointer(state,word);
    if ((value&3)==2) {
        if (result) put_pointer(result,value&~UINT64_C(3),word);
        cpu->r[AX]=1;
        return CALL_CONTINUE;
    }
    if (value) { cpu->last_error=170; return CALL_CONTINUE; }
    if (!executable_address(vm,a[1])) { cpu->last_error=87; return CALL_CONTINUE; }
    if (cpu->once_depth>=sizeof(cpu->once)/sizeof(cpu->once[0])||
        sp<cpu->stack_low||sp-cpu->stack_low<88) {
        cpu->last_error=1001;
        return CALL_CONTINUE;
    }
    uint64_t frame=(sp&~UINT64_C(15))-72;
    uint8_t *args=memory(vm,frame,48);
    if (!args) return CALL_FAIL;
    memset(args,0,48);
    cpu->once[cpu->once_depth++]=(struct once_call){a[0],a[3],cpu->ip,cpu->r[SP],frame};
    put_pointer(state,1,word);
    if (vm->long_mode) {
        cpu->r[CX]=a[0];
        cpu->r[DX]=a[2];
        cpu->r[8]=frame+40;
    } else {
        put_u32(args+4,a[0]);
        put_u32(args+8,a[2]);
        put_u32(args+12,frame+40);
    }
    cpu->r[SP]=frame;
    cpu->ip=a[1];
    return CALL_CONTINUE;
}
static enum call_result guest_sync_control(struct vm *vm,unsigned fn) {
    uint64_t a[4]={0};
    unsigned argc=fn==WIN_CV_WAIT?4:1,word=vm->long_mode?8:4;
    for (unsigned i=0;i<argc;i++) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
    if (!vm->long_mode) vm->cpu.r[SP]+=argc*4;
    bool list=fn==WIN_SLIST_INIT||fn==WIN_SLIST_FLUSH;
    unsigned bytes=list?word*2:word;
    uint8_t *object=memory(vm,a[0],bytes);
    if (!object||!a[0]||(a[0]&(bytes-1))) return CALL_FAIL;
    vm->cpu.r[AX]=0;
    if (list) {
        if (fn==WIN_SLIST_INIT) memset(object,0,bytes);
        else {
            /* The interpreter serializes guest instructions. Preserve the
               sequence counter while removing the depth and list pointer. */
            if (word==8) {
                uint64_t pointer=disk_le64(object+8);
                vm->cpu.r[AX]=pointer&~UINT64_C(15);
                put_pointer(object+8,pointer&15,8);
                object[0]=object[1]=0;
            } else {
                vm->cpu.r[AX]=le32(object);
                memset(object,0,6);
            }
        }
        return CALL_CONTINUE;
    }
    if (fn==WIN_CV_INIT) { memset(object,0,word); return CALL_CONTINUE; }
    if (fn==WIN_CV_WAKE||fn==WIN_CV_WAKE_ALL) {
        /* A cooperative worker can only wake its parked caller. */
        if (vm->parked&&vm->parked->waiting_cv==a[0]) vm->parked->waiting_cv=0;
        return CALL_CONTINUE;
    }
    if (a[3]&~UINT64_C(1)) { vm->cpu.last_error=87; return CALL_CONTINUE; }
    const struct win_guest guest=windows_guest(vm);
    bool shared=a[3]&1;
    if (!win_sync_srw(&guest,a[1],shared,false)) return CALL_FAIL;
    vm->cpu.waiting_cv=a[0];
    unsigned timeout=a[2];
    if (timeout) {
        while (vm->cpu.waiting_cv&&run_ready_worker(vm))
            if (vm->process_exit) return CALL_EXIT;
    }
    bool signaled=!vm->cpu.waiting_cv;
    vm->cpu.waiting_cv=0;
    bool expired=false;
    if (!signaled&&timeout!=UINT32_MAX) {
        uint64_t delay=timeout,result=0;
        expired=win_sync_call(win_sync_import("Sleep"),&guest,&delay,&result,&vm->cpu.last_error);
    }
    if (!win_sync_srw(&guest,a[1],shared,true)) return CALL_FAIL;
    vm->cpu.r[AX]=signaled;
    if (!signaled) vm->cpu.last_error=expired?1460:50;
    return CALL_CONTINUE;
}

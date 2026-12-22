/* SPDX-License-Identifier: GPL-2.0-only */
static bool console_interrupt(struct vm *vm) {
    if (vm->ignore_ctrl_c) return true;
    uint64_t handlers[MAX_VEH];
    unsigned n=vm->control_count;
    memcpy(handlers,vm->control_handlers,n*sizeof(*handlers));
    while (n) {
        uint64_t saved=vm->cpu.r[AX],args[]={0,0,handlers[--n],0,0,0};
        if (spawn_worker(vm,vm,args)) break;
        uint64_t handle=vm->cpu.r[AX];
        vm->cpu.r[AX]=saved;
        struct guest_worker *worker=worker_handle(vm,handle);
        bool ran=run_worker(vm,worker);
        bool handled=ran&&worker->code!=0&&worker->code!=0xc000001du;
        close_worker_handle(vm,handle);
        if (vm->process_exit) return false;
        if (handled) return true;
    }
    status(vm,0xc000013au);
    return false;
}
static enum call_result control_call(struct vm *vm,unsigned fn) {
    uint64_t first,add=0;
    if (!win_argument(vm,0,&first)||(fn==WIN_CTRL_HANDLER&&!win_argument(vm,1,&add))) return CALL_FAIL;
    unsigned word=vm->long_mode?8:4;
    if (!vm->long_mode) vm->cpu.r[SP]+=fn==WIN_CTRL_HANDLER?8:4;
    uint32_t error=0;
    if (fn==WIN_CTRL_HANDLER) {
        if (!first) vm->ignore_ctrl_c=(uint32_t)add!=0;
        else if ((uint32_t)add) {
            if (!executable_address(vm,first)) error=87;
            else if (vm->control_count==MAX_VEH) error=8;
            else vm->control_handlers[vm->control_count++]=first;
        } else {
            unsigned i=vm->control_count;
            while (i&&vm->control_handlers[i-1]!=first) --i;
            if (!i) error=87;
            else {
                for (;i<vm->control_count;++i) vm->control_handlers[i-1]=vm->control_handlers[i];
                --vm->control_count;
            }
        }
    } else if (fn==WIN_DLL_DIRS) {
        unsigned flags=(uint32_t)first;
        if (!flags||(flags&~0x1e00u)) error=87;
        else vm->dll_dirs=flags;
    } else if (fn==WIN_SET_FILTER) {
        vm->cpu.r[AX]=vm->exception_filter;
        vm->exception_filter=first;
        return CALL_CONTINUE;
    } else if (fn==WIN_FILTER) {
        if (!vm->exception_filter||vm->cpu.exception.active) {
            vm->cpu.r[AX]=1; /* EXCEPTION_EXECUTE_HANDLER */
            return CALL_CONTINUE;
        }
        if (!executable_address(vm,vm->exception_filter)) return CALL_FAIL;
        uint64_t sp=vm->cpu.r[SP]-(vm->long_mode?40:8);
        uint8_t *frame=memory(vm,sp,vm->long_mode?40:8);
        if (!frame) return CALL_FAIL;
        put_pointer(frame,vm->cpu.ip,word);
        if (vm->long_mode) vm->cpu.r[CX]=first;
        else put_pointer(frame+4,first,4);
        vm->cpu.r[SP]=sp;
        vm->cpu.ip=vm->exception_filter;
        return CALL_CONTINUE;
    }
    if (error) vm->cpu.last_error=error;
    vm->cpu.r[AX]=!error;
    return CALL_CONTINUE;
}

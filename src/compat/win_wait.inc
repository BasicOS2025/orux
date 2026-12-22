/* SPDX-License-Identifier: GPL-2.0-only */
static uint64_t wait_ms(struct vm *vm) {
#ifdef __x86_64__
    uint64_t sec,ns;
    if (elf_monotonic_time(&sec,&ns)) return sec*1000+ns/1000000;
#endif
    return vm->process_retired/1000;
}
static void remove_wait(struct vm *vm,struct registered_wait *w) {
    if (w->completion) win_sync_event_complete(w->completion);
    *w=(struct registered_wait){0};
    --vm->wait_count;
}
static enum call_result registered_wait_call(struct vm *vm,unsigned fn) {
    uint64_t a[6];
    unsigned n=fn==WIN_REGISTER_WAIT?6:2;
    for (unsigned i=0;i<n;++i) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
    if (!vm->long_mode) vm->cpu.r[SP]+=4*n;
    uint32_t error=fn==WIN_REGISTER_WAIT?8:6;
    const struct win_guest guest=windows_guest(vm);
    for (unsigned i=0;i<sizeof(vm->waits)/sizeof(*vm->waits);++i) {
        struct registered_wait *w=&vm->waits[i];
        if (fn==WIN_REGISTER_WAIT) {
            if (w->token) continue;
            uint8_t *out=memory(vm,a[0],guest.word);
            if (!out||!executable_address(vm,a[2])) { error=87; break; }
            if (win_sync_peek(&guest,a[1],&error)==UINT32_MAX) break;
            if (vm->wait_serial>=0xffffff) break;
            *w=(struct registered_wait){.token=0x5a000000u+(++vm->wait_serial),.object=a[1],
                .callback=a[2],.context=a[3],.timeout=(uint32_t)a[4],.once=(a[5]&8)!=0,.started=wait_ms(vm)};
            ++vm->wait_count;
            memcpy(out,&w->token,guest.word);
        } else {
            if (!w->token||w->token!=a[0]||w->cancelled) continue;
            bool blocking=a[1]==(vm->long_mode?UINT64_MAX:UINT32_MAX);
            if (blocking&&w->running) { error=1131; break; }
            if (a[1]&&!blocking&&!(w->completion=win_sync_event_acquire(a[1]))) break;
            w->cancelled=true;
            if (w->running) { error=997; break; }
            remove_wait(vm,w);
        }
        error=0;
        break;
    }
    if (error) vm->cpu.last_error=error;
    vm->cpu.r[AX]=!error;
    return CALL_CONTINUE;
}
static bool dispatch_wait(struct vm *vm) {
    if (!vm->wait_count||vm->parked) return false;
    const struct win_guest guest=windows_guest(vm);
    unsigned count=sizeof(vm->waits)/sizeof(*vm->waits);
    for (unsigned i=0;i<count;++i) {
        unsigned index=(vm->wait_cursor+i)%count;
        struct registered_wait *w=&vm->waits[index];
        if (!w->token||w->cancelled||w->pending) continue;
        uint32_t error=0,status=win_sync_peek(&guest,w->object,&error);
        if (status==UINT32_MAX) continue;
        bool timeout=status==258;
        if (timeout&&(w->timeout==UINT32_MAX||wait_ms(vm)-w->started<w->timeout)) continue;
        uint64_t saved=vm->cpu.r[AX],args[]={0,0,w->callback,w->context,0,0};
        if (spawn_worker(vm,vm,args)) return false;
        struct guest_worker *worker=worker_handle(vm,vm->cpu.r[AX]);
        vm->cpu.r[AX]=saved;
        if (!timeout) {
            uint64_t result,wait_args[]={w->object,0};
            win_sync_call(win_sync_import("WaitForSingleObject"),&guest,wait_args,&result,&error);
        }
        worker->handle=0;
        worker->wait_callback=true;
        worker->timed_out=timeout;
        vm->wait_cursor=(index+1)%count;
        w->running=true;
        run_worker(vm,worker);
        w->running=false;
        if (w->cancelled) remove_wait(vm,w);
        else { w->pending=w->once; w->started=wait_ms(vm); }
        return true;
    }
    return false;
}

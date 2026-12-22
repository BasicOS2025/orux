/* SPDX-License-Identifier: GPL-2.0-only */
static uint32_t object_query(struct vm *vm,const uint64_t *a) {
    unsigned word=vm->long_mode?8:4,access=0,refs=1;
    uint64_t self=word==8?UINT64_MAX:UINT32_MAX;
    const char *type=win_sync_type(a[0],&access,&refs);
    if (!type) {
        if (a[0]==self||process_ref(vm,a[0])) type="Process";
        else if (a[0]==self-1||worker_handle(vm,a[0])) type="Thread";
        else if (win_key_valid(a[0])) type="Key";
        else if (win_file_valid(a[0])||win_pipe_handle(a[0])) type="File";
        else if (win_iocp_valid(a[0])) type="IoCompletion";
        else return 0xc0000008;
    }
    unsigned kind=a[1],header=word==8?104:96;
    unsigned length=2*strlen(type);
    unsigned size=kind==0?56:kind==2?header+length+2:0;
    if (!size) return 0xc0000003;
    if (a[4]) {
        uint8_t *result=memory(vm,a[4],4);
        if (!result) return 0xc0000005;
        put_u32(result,size);
    }
    if ((uint32_t)a[3]<size) return 0xc0000004;
    uint8_t *out=memory(vm,a[2],size);
    if (!out) return 0xc0000005;
    memset(out,0,size);
    if (!kind) {
        put_u32(out+4,access);
        put_u32(out+8,refs);
        put_u32(out+12,refs);
        put_u32(out+40,header+length+2);
    } else {
        put_u32(out,length|((length+2)<<16));
        put_pointer(out+word,a[2]+header,word);
        for (unsigned i=0;type[i];++i) out[header+i*2]=type[i];
    }
    return 0;
}
static enum call_result native_call(struct vm *vm,unsigned fn) {
    static const unsigned counts[]={7,4,1,6,6,5,1,1};
    unsigned n=fn==WIN_WER?2:counts[fn-WIN_NT_CREATE];
    uint64_t a[7]={0};
    for (unsigned i=0;i<n;i++) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
    if (!vm->long_mode) vm->cpu.r[SP]+=4*n;
    unsigned word=vm->long_mode?8:4;
    if (fn==WIN_WER) {
        unsigned len=0;
        const uint8_t *path=env_string(vm,a[0],&len);
        if (!path||!len||len>=260) vm->cpu.r[AX]=0x80070057;
        else if (vm->wer_count==16) vm->cpu.r[AX]=0x8007000e;
        else {
            unsigned index=vm->wer_count++;
            memcpy(vm->wer[index].path,path,2*(len+1));
            vm->wer[index].context=a[1];
            vm->cpu.r[AX]=0;
        }
    } else if (fn==WIN_NT_OBJECT) vm->cpu.r[AX]=object_query(vm,a);
    else if (fn==WIN_NT_KEY_PATH||fn==WIN_NT_FREE_STRING) {
        uint8_t *s=memory(vm,a[0],word*2);
        if (!s) return CALL_FAIL;
        if (fn==WIN_NT_FREE_STRING) {
            uint64_t p=read_pointer(s+word,word);
            if (p) win_map_release(p,VIEW_STRING);
            memset(s,0,word*2);
        } else {
            static const char path[]="\\Registry\\User\\S-1-5-21-1-1-1001";
            unsigned bytes=2*sizeof(path);
            uint64_t addr=win_map_private(bytes,VIEW_STRING);
            if (!addr) { vm->cpu.r[AX]=0xc0000017; return CALL_CONTINUE; }
            uint8_t *data=win_map_memory(addr,bytes,true,NULL);
            for (unsigned i=0;i<sizeof(path);i++) data[2*i]=path[i];
            put_u32(s,(bytes-2)|(bytes<<16));
            put_pointer(s+word,addr,word);
            vm->cpu.r[AX]=0;
        }
    } else {
        const struct win_guest g=windows_guest(vm);
        vm->cpu.r[AX]=win_nt_registry(fn-WIN_NT_CREATE,&g,a);
    }
    return CALL_CONTINUE;
}

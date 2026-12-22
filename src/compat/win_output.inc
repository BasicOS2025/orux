/* SPDX-License-Identifier: GPL-2.0-only */
static unsigned resize_output(struct vm *vm,uint64_t size) {
    if (size>sizeof(output)) return 112;
    if (size>vm->output_size) memset(output+vm->output_size,0,size-vm->output_size);
    vm->output_size=size;
    return 0;
}
static enum call_result change_file(struct vm *vm,unsigned fn) {
    uint64_t a[4]={0};
    unsigned n=fn==WIN_END_FILE?1:4;
    for (unsigned i=0;i<n;++i) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
    if (!vm->long_mode) vm->cpu.r[SP]+=4*n;
    unsigned error=0;
    if (a[0]!=3||!vm->output_path[0]) error=win_file_valid(a[0])?5:6;
    else if (fn==WIN_END_FILE) error=resize_output(vm,vm->output_cursor);
    else if ((uint32_t)a[1]==6||(uint32_t)a[1]==5) {
        const uint8_t *p=read_memory(vm,a[2],8);
        if (!p||(uint32_t)a[3]<8) error=87;
        else {
            uint64_t size=read_pointer(p,8);
            if (size>INT64_MAX) error=87;
            else if (size>sizeof(output)) error=112;
            else if (a[1]==6||size<vm->output_size) error=resize_output(vm,size);
        }
    } else error=50;
    if (error) vm->cpu.last_error=error;
    vm->cpu.r[AX]=!error;
    return CALL_CONTINUE;
}
static unsigned output_info(struct vm *vm,unsigned id,const uint64_t *a) {
    if (id==win_file_import("GetFileSizeEx")) {
        uint8_t *out=memory(vm,a[1],8);
        if (!out) return 87;
        put_pointer(out,vm->output_size,8);
        return 0;
    }
    unsigned index=vm->long_mode?2:3;
    uint64_t delta=vm->long_mode?a[1]:a[1]|(a[2]<<32);
    unsigned method=a[index+1];
    if (method>2) return 87;
    uint64_t base=method==0?0:method==1?vm->output_cursor:vm->output_size;
    if ((delta>>63)&&0-delta>base) return 131;
    if (base+delta>sizeof(output)) return 112;
    if (a[index]) {
        uint8_t *out=memory(vm,a[index],8);
        if (!out) return 87;
        put_pointer(out,base+delta,8);
    }
    vm->output_cursor=base+delta;
    return 0;
}

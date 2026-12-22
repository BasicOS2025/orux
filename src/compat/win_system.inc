/* SPDX-License-Identifier: GPL-2.0-only */
/* Version of the Win32 interface exposed to PE guests. */
enum { GUEST_MAJOR=10, GUEST_MINOR=0, GUEST_BUILD=19045, GUEST_PLATFORM=2 };
static bool version_test(unsigned actual,unsigned wanted,unsigned op) {
    switch (op) {
    case 1: return actual==wanted;
    case 2: return actual>wanted;
    case 3: return actual>=wanted;
    case 4: return actual<wanted;
    case 5: return actual<=wanted;
    default: return false;
    }
}
static unsigned check_version(const uint8_t *info,unsigned mask,uint64_t conditions) {
    if (!mask||(mask&~255u)||le32(info)!=284) return 87;
    const unsigned actual[]={GUEST_MINOR,GUEST_MAJOR,GUEST_BUILD,GUEST_PLATFORM,0,0,0,1};
    const unsigned wanted[]={le32(info+8),le32(info+4),le32(info+12),le32(info+16),
        le16(info+278),le16(info+276),le16(info+280),info[282]};
    /* Major, minor and service pack fields form a lexicographic comparison. */
    static const unsigned order[]={1,0,5,4,2,3,6,7};
    bool decided=false;
    unsigned equal_op=0;
    for (unsigned i=0;i<8;i++) {
        unsigned field=order[i];
        if (!(mask&(1u<<field))) continue;
        unsigned op=(conditions>>(3*field))&7;
        if (field==6) {
            if (op!=6&&op!=7) return 87;
            if (wanted[field]) return 1150;
            continue;
        }
        if (!op||op>5) return 87;
        if (i<4) {
            if (decided) continue;
            equal_op=op;
            if (actual[field]==wanted[field]) continue;
            decided=true;
        }
        if (!version_test(actual[field],wanted[field],op)) return 1150;
    }
    return !decided&&(equal_op==2||equal_op==4)?1150:0;
}
static enum call_result version_query(struct vm *vm,unsigned fn) {
    bool wide=vm->long_mode;
    unsigned count=fn==WIN_VERSION_EX?1:fn==WIN_PRODUCT?5:wide?3:4;
    uint64_t a[5]={0};
    for (unsigned i=0;i<count;i++) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
    if (!wide) vm->cpu.r[SP]+=count*4;
    vm->cpu.r[AX]=0;
    if (fn==WIN_CONDITION_MASK) {
        uint64_t mask=wide?a[0]:a[0]|(a[1]<<32);
        unsigned type=a[count-2],op=a[count-1]&7;
        for (unsigned i=0;i<8;i++) if (type&(1u<<i)) mask|=(uint64_t)op<<(3*i);
        vm->cpu.r[AX]=wide?mask:(uint32_t)mask;
        if (!wide) vm->cpu.r[DX]=mask>>32;
        return CALL_CONTINUE;
    }
    if (fn==WIN_VERIFY_VERSION) {
        const uint8_t *info=read_memory(vm,a[0],284);
        if (!info) return CALL_FAIL;
        unsigned status=check_version(info,a[1],wide?a[2]:a[2]|(a[3]<<32));
        if (status) { vm->cpu.last_error=status; return CALL_CONTINUE; }
    } else if (fn==WIN_PRODUCT) {
        uint8_t *out=memory(vm,a[4],4);
        if (!out) return CALL_FAIL;
        /* BasicOS has no licensed Windows product edition. */
        put_u32(out,0);
    } else {
        const uint8_t *header=read_memory(vm,a[0],4);
        if (!header) return CALL_FAIL;
        unsigned size=le32(header);
        if (size!=276&&size!=284) { vm->cpu.last_error=87; return CALL_CONTINUE; }
        uint8_t *out=memory(vm,a[0],size);
        if (!out) return CALL_FAIL;
        memset(out+4,0,size-4);
        put_u32(out+4,GUEST_MAJOR);
        put_u32(out+8,GUEST_MINOR);
        put_u32(out+12,GUEST_BUILD);
        put_u32(out+16,GUEST_PLATFORM);
        if (size==284) out[282]=1;
    }
    vm->cpu.r[AX]=1;
    return CALL_CONTINUE;
}
static enum call_result mitigation_query(struct vm *vm,bool set) {
    uint64_t a[4]={0};
    unsigned count=set?3:4;
    for (unsigned i=0;i<count;i++) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
    if (!vm->long_mode) vm->cpu.r[SP]+=4*count;
    vm->cpu.r[AX]=0;
    if (!set&&!self_access(vm,a[0],PROC_QUERY)) {
        vm->cpu.last_error=6;
        return CALL_CONTINUE;
    }
    unsigned policy=a[count-3];
    uint64_t buffer=a[count-2],size=a[count-1];
    if (policy>18||!buffer||(policy==5?(size!=8&&size!=16):size!=(policy==0?8:4))) {
        vm->cpu.last_error=87;
        return CALL_CONTINUE;
    }
    if (set) {
        const uint8_t *requested=read_memory(vm,buffer,size);
        if (!requested) return CALL_FAIL;
        /* PE instruction fetch is restricted to executable sections. This
           restriction cannot be turned off by a guest. */
        if (policy!=0||le32(requested)!=1) {
            vm->cpu.last_error=50;
            return CALL_CONTINUE;
        }
    } else {
        uint8_t *out=memory(vm,buffer,size);
        if (!out) return CALL_FAIL;
        memset(out,0,size);
        if (policy==0) { out[0]=1; out[4]=1; }
    }
    vm->cpu.r[AX]=1;
    return CALL_CONTINUE;
}

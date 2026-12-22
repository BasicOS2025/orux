/* SPDX-License-Identifier: GPL-2.0-only */
/* Convert a subset of SDDL to a self-relative SECURITY_DESCRIPTOR.
 * Reject unknown ACEs, rights and flags instead of dropping them. */
static bool sddl_uint(const char **cursor,uint32_t *out) {
    const char *p=*cursor;
    uint32_t n=0;
    while (*p>='0'&&*p<='9') {
        unsigned d=*p++-'0';
        if (n>(UINT32_MAX-d)/10) return false;
        n=n*10+d;
    }
    if (p==*cursor) return false;
    *cursor=p; *out=n;
    return true;
}
static size_t sddl_descriptor(const char *p,uint8_t *out,size_t cap) {
    size_t used=20;
    out[0]=1; out[3]=0x80;
    while (*p) {
        bool audit=*p=='S';
        uint8_t bit=audit?16:4;
        if ((!audit&&*p!='D')||p[1]!=':'||(out[2]&bit)||cap-used<8) return 0;
        p+=2;
        out[2]|=bit;
        put_u32(out+(audit?12:16),used);
        size_t start=used;
        out[used]=2;
        used+=8;
        unsigned count=0;
        while (*p=='(') {
            if (cap-used<76) return 0;
            uint8_t *ace=out+used;
            if (audit&&starts(p,"(ML;;")) { ace[0]=17; p+=5; }
            else if (!audit&&(starts(p,"(A;;")||starts(p,"(D;;"))) { ace[0]=p[1]=='D'; p+=4; }
            else return 0;
            uint32_t mask=0;
            while (*p&&*p!=';') {
                if (audit&&starts(p,"NW")) mask|=1;
                else if (audit&&starts(p,"NR")) mask|=2;
                else if (audit&&starts(p,"NX")) mask|=4;
                else if (!audit&&starts(p,"GA")) mask|=0x10000000;
                else if (!audit&&starts(p,"GX")) mask|=0x20000000;
                else if (!audit&&starts(p,"GW")) mask|=0x40000000;
                else if (!audit&&starts(p,"GR")) mask|=0x80000000;
                else return 0;
                p+=2;
            }
            put_u32(ace+4,mask);
            if (!starts(p,";;;")) return 0;
            p+=3;
            ace[8]=1;
            if (starts(p,"SY)")) {
                ace[9]=1; ace[15]=5; put_u32(ace+16,18); p+=2;
            } else {
                if (!starts(p,"S-1-")) return 0;
                p+=4;
                uint32_t authority;
                if (!sddl_uint(&p,&authority)) return 0;
                for (unsigned i=0;i<4;i++) ace[15-i]=authority>>(8*i);
                while (*p=='-') {
                    ++p;
                    uint32_t id;
                    if (ace[9]>=15||!sddl_uint(&p,&id)) return 0;
                    put_u32(ace+16+4*ace[9],id);
                    ace[9]++;
                }
            }
            if (*p!=')') return 0;
            ++p;
            ace[2]=16+4*ace[9];
            used+=ace[2]; ++count;
        }
        out[start+2]=used-start; out[start+3]=(used-start)>>8;
        out[start+4]=count; out[start+5]=count>>8;
    }
    return used>20?used:0;
}
static enum call_result convert_sddl(struct vm *vm) {
    uint64_t a[4];
    for (unsigned i=0;i<4;i++) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
    vm->cpu.r[AX]=0;
    vm->cpu.last_error=87;
    uint8_t *dest=memory(vm,a[2],8),*size=a[3]?memory(vm,a[3],4):NULL;
    if (!dest||(a[3]&&!size)||a[1]!=1) return CALL_CONTINUE;
    char text[512];
    for (unsigned i=0;;i++) {
        if (i==sizeof(text)||a[0]>UINT64_MAX-2*i) return CALL_CONTINUE;
        const uint8_t *c=read_memory(vm,a[0]+2*i,2);
        if (!c||le16(c)>127) return CALL_CONTINUE;
        if (!(text[i]=(char)*c)) break;
    }
    uint8_t data[2048]={0};
    size_t n=sddl_descriptor(text,data,sizeof(data));
    if (!n) { vm->cpu.last_error=1338; return CALL_CONTINUE; }
    uint64_t address=win_map_private(n,VIEW_LOCAL);
    uint8_t *out=address?memory(vm,address,n):NULL;
    if (!out) {
        if (address) win_map_release(address,VIEW_LOCAL);
        vm->cpu.last_error=8;
        return CALL_CONTINUE;
    }
    memcpy(out,data,n);
    put_pointer(dest,address,8);
    if (size) put_u32(size,n);
    vm->cpu.r[AX]=1;
    vm->cpu.last_error=0;
    return CALL_CONTINUE;
}

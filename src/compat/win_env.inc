/* SPDX-License-Identifier: GPL-2.0-only */
static uint16_t env_units[65536] WIN_PROCESS_STATE;
static unsigned env_used WIN_PROCESS_STATE;
static void env_init(bool wide) {
    env_used=0;
    for (unsigned i=0;i<sizeof(guest_vars)/sizeof(*guest_vars);++i) {
        const char *key=guest_vars[i].key,*value=guest_vars[i].value;
        if (!value) value=wide?"AMD64":"x86";
        while (*key) env_units[env_used++]=*key++;
        env_units[env_used++]='=';
        while (*value) env_units[env_used++]=*value++;
        env_units[env_used++]=0;
    }
}
static unsigned env_upper(unsigned c) { return c>='a'&&c<='z'?c-32:c; }
static unsigned env_find(const uint8_t *key,unsigned n,unsigned *end) {
    for (unsigned i=0;i<env_used;) {
        unsigned j=i;
        while (env_units[j]) ++j;
        *end=j+1;
        if (j-i>n&&env_units[i+n]=='=') {
            unsigned k=0;
            while (k<n&&env_upper(env_units[i+k])==env_upper(le16(key+2*k))) ++k;
            if (k==n) return i;
        }
        i=j+1;
    }
    *end=env_used;
    return env_used;
}
static const uint8_t *env_string(struct vm *vm,uint64_t addr,unsigned *length) {
    for (unsigned i=0;i<32768;i++) {
        const uint8_t *p=read_memory(vm,addr+i*2,2);
        if (!p) return NULL;
        if (!le16(p)) {
            *length=i;
            return read_memory(vm,addr,(i+1)*2);
        }
    }
    return NULL;
}
static enum call_result env_set(struct vm *vm) {
    uint64_t name,value;
    if (!win_argument(vm,0,&name)||!win_argument(vm,1,&value)) return CALL_FAIL;
    if (!vm->long_mode) vm->cpu.r[SP]+=8;
    unsigned n=0,m=0,end;
    const uint8_t *key=env_string(vm,name,&n),*v=value?env_string(vm,value,&m):NULL;
    vm->cpu.r[AX]=0;
    vm->cpu.last_error=87;
    if (!key||!n||(value&&!v)) return CALL_CONTINUE;
    for (unsigned i=0;i<n;i++) if (le16(key+2*i)=='=') return CALL_CONTINUE;
    unsigned pos=env_find(key,n,&end);
    if (!value&&pos==env_used) { vm->cpu.last_error=203; return CALL_CONTINUE; }
    if (env_used-(end-pos)+(value?n+m+2:0)>sizeof(env_units)/2) {
        vm->cpu.last_error=8;
        return CALL_CONTINUE;
    }
    if (end>pos) {
        for (unsigned i=end;i<env_used;++i) env_units[pos+i-end]=env_units[i];
        env_used-=end-pos;
    }
    if (value) {
        memcpy(env_units+env_used,key,n*2);
        env_used+=n;
        env_units[env_used++]='=';
        memcpy(env_units+env_used,v,(m+1)*2);
        env_used+=m+1;
    }
    vm->cpu.last_error=0;
    vm->cpu.r[AX]=1;
    return CALL_CONTINUE;
}
static unsigned guest_expand(const uint8_t *src,unsigned n,uint8_t *out) {
    unsigned count=0;
    for (unsigned i=0;i<n;) {
        if (le16(src+2*i)=='%') {
            unsigned j=i+1,end;
            while (j<n&&le16(src+2*j)!='%') ++j;
            if (j<n) {
                unsigned pos=env_find(src+2*i+2,j-i-1,&end);
                if (pos<env_used) {
                    pos+=j-i;
                    unsigned length=end-pos-1;
                    if (out) memcpy(out+2*count,env_units+pos,length*2);
                    count+=length;
                    i=j+1;
                    continue;
                }
            }
        }
        if (out) memcpy(out+2*count,src+2*i,2);
        ++i;
        ++count;
    }
    return count;
}
static uint64_t guest_env_block(struct vm *vm) {
    unsigned bytes=(env_used?env_used+1:2)*2;
    uint64_t address=win_map_private(bytes,VIEW_ENV);
    if (!address) { vm->cpu.last_error=8; return 0; }
    uint8_t *out=win_map_memory(address,bytes,true,NULL);
    if (!out) { win_map_release(address,VIEW_ENV); vm->cpu.last_error=8; return 0; }
    memcpy(out,env_units,env_used*2);
    return address;
}

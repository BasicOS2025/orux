/* SPDX-License-Identifier: GPL-2.0-only */
static uint64_t runtime_entry(struct vm *vm,uint64_t pc,uint64_t *base) {
    for (unsigned i=0;i<vm->image_count;++i) {
        const struct pe_image *im=&vm->images[i];
        uint64_t addr=vm->base+im->offset,rva=pc-addr;
        if (rva>=im->size) continue;
        *base=addr;
        struct pe_directory d=im->exceptions;
        if (!image_range(im,d.rva,d.size)) return 0;
        unsigned lo=0,hi=d.size/12;
        while (lo<hi) {
            unsigned mid=lo+(hi-lo)/2;
            uint64_t pos=addr+d.rva+mid*12;
            const uint8_t *p=read_memory(vm,pos,12);
            if (!p) return 0;
            if (rva<le32(p)) hi=mid;
            else if (rva>=le32(p+4)) lo=mid+1;
            else return pos;
        }
        break;
    }
    return 0;
}
struct unwind_frame {
    uint64_t r[16],pc,frame,handler,data,saved[16],vectors[16],xmm[16][2];
};
static bool unwind_step(struct vm *vm,struct unwind_frame *f,uint64_t base,uint64_t entry,unsigned flags) {
    uint64_t *r=f->r;
    f->frame=r[SP];
    f->handler=f->data=0;
    for (unsigned depth=0;entry;++depth) {
        if (depth>=32) return false;
        const uint8_t *fn=read_memory(vm,entry,12);
        if (!fn) return false;
        uint64_t pos=base+le32(fn+8),offset=f->pc-base-le32(fn);
        const uint8_t *u=read_memory(vm,pos,4);
        if (!u||(u[0]&7)!=1) return false;
        unsigned count=u[2],kind=u[0]>>3,fp=u[3]&15;
        const uint8_t *codes=read_memory(vm,pos+4,2*count+2);
        if (!codes) return false;
        uint64_t frame=fp?r[fp]-(u[3]>>4)*16:r[SP];
        if (fp&&offset>=u[1]) f->frame=frame;
        for (unsigned i=0;i<count;) {
            const uint8_t *c=codes+i*2;
            unsigned op=c[1]&15,reg=c[1]>>4;
            unsigned extra=op==1?(reg?2:1):op==4||op==8?1:op==5||op==9?2:0;
            i+=1+extra;
            if (i>count) return false;
            if (offset<c[0]) continue;
            unsigned value=extra==2?le32(c+2):extra?le16(c+2):0;
            if (op==1) r[SP]+=reg?value:value*8;
            else if (op==2) r[SP]+=8+8*reg;
            else if (op==3) r[SP]=f->frame=frame;
            else if (op==0||op==4||op==5||op==8||op==9) {
                unsigned bytes=op>=8?16:8;
                uint64_t addr=op==0?r[SP]:frame+(extra==1?value*bytes:value);
                const uint8_t *p=read_memory(vm,addr,bytes);
                if (!p) return false;
                if (bytes==16) {
                    memcpy(f->xmm[reg],p,16);
                    f->vectors[reg]=addr;
                } else {
                    r[reg]=read_pointer(p,8);
                    f->saved[reg]=addr;
                }
                if (!op) r[SP]+=8;
            } else if (op==10) {
                const uint8_t *p=read_memory(vm,r[SP]+(reg?8:0),32);
                if (!p) return false;
                f->pc=read_pointer(p,8);
                r[SP]=read_pointer(p+24,8);
                return true;
            } else return false;
        }
        uint64_t tail=pos+4+((count+1)&~1u)*2;
        if (kind&4) { entry=tail; continue; }
        if ((kind&flags&3)&&offset>=u[1]) {
            const uint8_t *p=read_memory(vm,tail,4);
            if (!p) return false;
            f->handler=base+le32(p);
            f->data=tail+4;
        }
        break;
    }
    const uint8_t *ret=read_memory(vm,r[SP],8);
    if (!ret) return false;
    f->pc=read_pointer(ret,8);
    r[SP]+=8;
    return true;
}
static void unwind_export(uint8_t *ctx,const struct unwind_frame *f) {
    memcpy(ctx+120,f->r,sizeof(f->r));
    memcpy(ctx+416,f->xmm,sizeof(f->xmm));
    put_pointer(ctx+248,f->pc,8);
}
static enum call_result unwind_call(struct vm *vm,unsigned fn) {
    unsigned n=fn==WIN_RTLLOOKUPFUNCTIONENTRY?3:fn==WIN_RTLVIRTUALUNWIND?8:fn==WIN_RTLUNWINDEX?6:4;
    uint64_t a[8]={0},base=0;
    for (unsigned i=0;i<n;++i) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
    if (!vm->long_mode) return CALL_FAIL;
    if (fn==WIN_RTLLOOKUPFUNCTIONENTRY) {
        uint8_t *out=memory(vm,a[1],8);
        if (!out) return CALL_FAIL;
        vm->cpu.r[AX]=runtime_entry(vm,a[0],&base);
        put_pointer(out,base,8);
        return CALL_CONTINUE;
    }
    struct unwind_frame f={.pc=vm->cpu.ip};
    if (fn==WIN_RTLVIRTUALUNWIND) {
        uint8_t *ctx=memory(vm,a[4],1232),*frame=memory(vm,a[6],8);
        uint8_t *data=a[5]?memory(vm,a[5],8):NULL,*ptrs=a[7]?memory(vm,a[7],256):NULL;
        if (!ctx||!frame||(a[5]&&!data)||(a[7]&&!ptrs)) return CALL_FAIL;
        f.pc=a[2];
        memcpy(f.r,ctx+120,sizeof(f.r));
        memcpy(f.xmm,ctx+416,sizeof(f.xmm));
        if (!unwind_step(vm,&f,a[1],a[3],a[0])) return CALL_FAIL;
        unwind_export(ctx,&f);
        put_pointer(frame,f.frame,8);
        if (data) put_pointer(data,f.data,8);
        if (ptrs) {
            memcpy(ptrs,f.vectors,128);
            memcpy(ptrs+128,f.saved,128);
        }
        vm->cpu.r[AX]=f.handler;
        return CALL_CONTINUE;
    }
    memcpy(f.r,vm->cpu.r,sizeof(f.r));
    memcpy(f.xmm,vm->cpu.xmm,sizeof(f.xmm));
    bool trace=fn==WIN_RTLCAPTURESTACKBACKTRACE;
    unsigned skip=(uint32_t)a[0],count=0,hash=0;
    if (trace&&a[1]>65535) { vm->cpu.r[AX]=0; return CALL_CONTINUE; }
    while (f.pc&&f.r[SP]<=vm->cpu.stack_high&&f.r[SP]>=vm->cpu.stack_low) {
        if (trace) {
            if (count>=a[1]) break;
            if (skip) --skip;
            else {
                uint8_t *out=memory(vm,a[2]+count*8,8);
                if (!out) return CALL_FAIL;
                put_pointer(out,f.pc,8);
                hash+=(uint32_t)f.pc;
                ++count;
            }
        }
        uint64_t old=f.r[SP],entry=runtime_entry(vm,f.pc,&base);
        struct unwind_frame next=f;
        if (!unwind_step(vm,&next,base,entry,trace?0:2)||next.r[SP]<=old) break;
        if (!trace) {
            /* Never skip a language-specific termination handler. */
            if (next.handler) return CALL_FAIL;
            if (next.frame==a[0]&&executable_address(vm,a[1])) {
                f.pc=a[1];
                f.r[AX]=a[3];
                if (fn==WIN_RTLUNWINDEX) {
                    uint8_t *ctx=memory(vm,a[4],1232);
                    if (!ctx) return CALL_FAIL;
                    export_context(ctx,&vm->cpu,true,0x10000b);
                    unwind_export(ctx,&f);
                }
                vm->cpu.ip=f.pc;
                memcpy(vm->cpu.r,f.r,sizeof(f.r));
                memcpy(vm->cpu.xmm,f.xmm,sizeof(f.xmm));
                return CALL_CONTINUE;
            }
        }
        f=next;
    }
    if (!trace) return CALL_FAIL;
    if (a[3]) {
        uint8_t *out=memory(vm,a[3],4);
        if (!out) return CALL_FAIL;
        put_u32(out,hash);
    }
    vm->cpu.r[AX]=count;
    return CALL_CONTINUE;
}

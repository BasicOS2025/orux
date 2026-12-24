/* SPDX-License-Identifier: GPL-2.0-only */
#include "storage.h"

enum { DEPTH=16, REG_CC=5, REG_CSTS=7, REG_AQA=9, REG_ASQ=10, REG_ACQ=12 };
struct nv_command {
    uint32_t op, ns, reserved[2], metadata[2], prp[4], arg[6];
};
struct nv_completion {
    uint32_t result, reserved;
    uint16_t sq_head, sq_id, command, status;
};
struct nv_queue {
    struct nv_command commands[DEPTH] __attribute__((aligned(4096)));
    volatile struct nv_completion completions[DEPTH] __attribute__((aligned(4096)));
    unsigned tail, head;
    uint16_t cid;
    bool phase;
};
static struct nv_queue admin, io;
static uint8_t data[4096] __attribute__((aligned(4096)));
static volatile uint32_t *regs;
static unsigned depth, stride, ready_timeout;
static uint32_t namespace_id;
static bool nv_failed;
static uint32_t nv_read_commands;
static uint32_t nv_commands(unsigned unit){(void)unit;return nv_read_commands;}

static bool nv_ready(bool enabled) {
    for (unsigned elapsed=0;elapsed<=ready_timeout;++elapsed) {
        uint32_t status=regs[REG_CSTS];
        if (status&2) return false;
        if ((bool)(status&1)==enabled) return true;
        hardware_delay(1);
    }
    return false;
}
static bool nv_submit(struct nv_queue *q,struct nv_command cmd) {
    if (nv_failed) return false;
    uint16_t cid=++q->cid;
    cmd.op|=(uint32_t)cid<<16;
    q->commands[q->tail]=cmd;
    q->tail=(q->tail+1)%depth;
    unsigned doorbell=0x400+(q==&io?2*stride:0);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    regs[doorbell]=q->tail;
    for (unsigned elapsed=0;elapsed<3000;++elapsed) {
        for (unsigned poll=0;poll<128;++poll) {
            volatile struct nv_completion *completion=&q->completions[q->head];
            uint16_t status=completion->status;
            if ((bool)(status&1)!=q->phase) continue;
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            bool okay=completion->command==cid&&(status&0xffe)==0;
            if (++q->head==depth) { q->head=0; q->phase=!q->phase; }
            regs[doorbell+stride]=q->head;
            return okay;
        }
        if (regs[REG_CSTS]&2) break;
        hardware_delay(1);
    }
    nv_failed=true;
    return false;
}
static bool identify(uint32_t ns,unsigned type) {
    memset(data,0,sizeof(data));
    return nv_submit(&admin,(struct nv_command){.op=6,.ns=ns,.prp={(uint32_t)(uintptr_t)data},.arg={type}});
}
static bool nv_transfer(unsigned unit,uint64_t lba,void *sector,bool write) {
    (void)unit;
    if (write) memcpy(data,sector,DISK_SECTOR);
    struct nv_command cmd={.op=write?1:2,.ns=namespace_id,.prp={(uint32_t)(uintptr_t)data},
                           .arg={(uint32_t)lba,(uint32_t)(lba>>32),0}};
    if(!write)++nv_read_commands;
    if (!nv_submit(&io,cmd)) return false;
    if (!write) memcpy(sector,data,DISK_SECTOR);
    return true;
}
static bool nv_read_many(unsigned unit,uint64_t lba,void *out,unsigned count){
    (void)unit;
    if(!count||count>sizeof(data)/DISK_SECTOR)return false;
    struct nv_command cmd={.op=2,.ns=namespace_id,.prp={(uint32_t)(uintptr_t)data},
                           .arg={(uint32_t)lba,(uint32_t)(lba>>32),count-1}};
    ++nv_read_commands;
    if(!nv_submit(&io,cmd))return false;
    memcpy(out,data,(size_t)count*DISK_SECTOR);return true;
}
static bool nv_flush(unsigned unit) {
    (void)unit;
    return nv_submit(&io,(struct nv_command){.ns=namespace_id});
}
bool nvme_probe(struct block_device *disk) {
    uint32_t pci=pci_find_class(0x010802,0xffffff);
    if (pci==UINT32_MAX) return false;
    regs=storage_mmio(pci,0x10,0x10000);
    if (!regs) return false;
    uint32_t low=regs[0], high=regs[1];
    if (!(high&0x20)||(high&0xf0000)) return false; /* NVM commands and 4 KiB controller pages. */
    stride=1u<<(high&15);
    if (stride>1024) return false;
    depth=(low&65535)+1;
    if (depth>DEPTH) depth=DEPTH;
    if (depth<2) return false;
    ready_timeout=(((low>>24)&255)+1)*500;
    if (ready_timeout>10000) ready_timeout=10000;
    regs[REG_CC]=0;
    if (!nv_ready(false)) return false;
    regs[REG_AQA]=((depth-1)<<16)|(depth-1);
    regs[REG_ASQ]=(uint32_t)(uintptr_t)admin.commands; regs[REG_ASQ+1]=0;
    regs[REG_ACQ]=(uint32_t)(uintptr_t)admin.completions; regs[REG_ACQ+1]=0;
    admin.phase=io.phase=true;
    regs[REG_CC]=1|(6u<<16)|(4u<<20);
    if (!nv_ready(true)||!identify(0,1)) return false;
    char model[41];
    memcpy(model,data+24,40); model[40]=0;
    disk_trim_model(model);
    namespace_id=identify(0,2)?le32(data):1;
    if (!namespace_id||!identify(namespace_id,0)) return false;
    unsigned format=data[26]&15;
    uint64_t sectors=disk_le64(data);
    if (!sectors||(data[26]&0x60)||format>data[25]||data[128+format*4+2]!=9||le16(data+128+format*4)) return false;
    uint32_t queue_arg=((depth-1)<<16)|1;
    if (!nv_submit(&admin,(struct nv_command){.op=5,.prp={(uint32_t)(uintptr_t)io.completions},.arg={queue_arg,1}})||
        !nv_submit(&admin,(struct nv_command){.op=1,.prp={(uint32_t)(uintptr_t)io.commands},.arg={queue_arg,0x10001}})) return false;
    *disk=(struct block_device){.sectors=sectors,.bus="NVMe",.transfer=nv_transfer,.flush=nv_flush,.bulk_limit=8,.read_many=nv_read_many,.read_commands=nv_commands};
    memcpy(disk->model,model,sizeof(model));
    return true;
}

/* SPDX-License-Identifier: GPL-2.0-only */
#include "storage.h"
#include "nvme-queue.h"

enum { REG_CC=5, REG_CSTS=7, REG_AQA=9, REG_ASQ=10, REG_ACQ=12,
       PAGE_BYTES=4096, SECTORS_PER_PAGE=PAGE_BYTES/DISK_SECTOR,
       MAX_INFLIGHT=NVME_MAX_DEPTH-1 };
struct nv_command {
    uint32_t op, ns, reserved[2], metadata[2], prp[4], arg[6];
};
struct nv_completion {
    uint32_t result, reserved;
    uint16_t sq_head, sq_id, command, status;
};
_Static_assert(sizeof(struct nv_command)==64,"NVMe SQ entry size");
_Static_assert(sizeof(struct nv_completion)==16,"NVMe CQ entry size");
struct nv_queue {
    struct nv_command commands[NVME_MAX_DEPTH] __attribute__((aligned(PAGE_BYTES)));
    volatile struct nv_completion completions[NVME_MAX_DEPTH] __attribute__((aligned(PAGE_BYTES)));
    unsigned depth, id, tail, head;
    uint16_t cid;
    bool phase;
};
static struct nv_queue admin, io;
static uint8_t data[PAGE_BYTES] __attribute__((aligned(PAGE_BYTES)));
/* Each in-flight command owns a disjoint, page-aligned bounce page.
 * Single PRP only: no cross-page DMA mapping, no caller address exposure.
 * A 64-entry queue needs 252 KiB plus the fixed SQ/CQ pages. */
static uint8_t read_pages[MAX_INFLIGHT][PAGE_BYTES] __attribute__((aligned(PAGE_BYTES)));
static volatile uint32_t *regs;
static unsigned stride, ready_timeout;
static uint32_t namespace_id;
static uint64_t namespace_sectors;
static bool nv_failed, max_batch_reported;
static uint32_t nv_read_commands;
static uint32_t nv_commands(unsigned unit){(void)unit;return nv_read_commands;}

static void address_words(uint32_t *words,const void *p){
    uint64_t addr=(uint64_t)(uintptr_t)p;
    words[0]=(uint32_t)addr;words[1]=(uint32_t)(addr>>32);
}
static void reg_address(unsigned reg,const void *p){
    uint64_t addr=(uint64_t)(uintptr_t)p;
    regs[reg]=(uint32_t)addr;regs[reg+1]=(uint32_t)(addr>>32);
}
static bool nv_ready(bool enabled) {
    for (unsigned elapsed=0;elapsed<=ready_timeout;++elapsed) {
        uint32_t status=regs[REG_CSTS];
        if (status&2) return false;
        if ((bool)(status&1)==enabled) return true;
        hardware_delay(1);
    }
    return false;
}
/* Synchronous block interface, asynchronously submitted batch: write all
 * SQ entries then ring once. CQ entries can arrive out of order; match
 * CID and phase, update CQ doorbell once per group of consumed entries.
 * At entry the preceding batch is completely drained (or controller is
 * poisoned), so head/tail wrap cannot overwrite live SQ slots. */
static bool nv_run(struct nv_queue *q,const struct nv_command *cmds,unsigned count) {
    if (nv_failed) return false;
    if(regs[REG_CSTS]&2){nv_failed=true;return false;}
    struct nvme_batch batch;
    uint16_t first=(uint16_t)(q->cid+1);
    if(!nvme_batch_begin(&batch,q->depth,q->id,first,count))return false;
    for(unsigned i=0;i<count;++i){
        struct nv_command cmd=cmds[i];
        cmd.op=(cmd.op&0xffffu)|((uint32_t)++q->cid<<16);
        q->commands[q->tail]=cmd;
        if(++q->tail==q->depth)q->tail=0;
    }
    unsigned doorbell=0x400+q->id*2*stride;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    regs[doorbell]=q->tail;
    for (unsigned elapsed=0;elapsed<3000;++elapsed) {
        for (unsigned poll=0;poll<128;++poll) {
            bool advanced=false;
            while(batch.finished<batch.count){
                volatile struct nv_completion *c=&q->completions[q->head];
                uint16_t status=c->status;
                if ((bool)(status&1)!=q->phase) break;
                __atomic_thread_fence(__ATOMIC_ACQUIRE);
                if(!nvme_batch_complete(&batch,c->sq_id,c->sq_head,c->command,status)){
                    nv_failed=true;return false;
                }
                nvme_ring_advance(&q->head,&q->phase,q->depth);
                advanced=true;
            }
            if(advanced){
                __atomic_thread_fence(__ATOMIC_SEQ_CST);
                regs[doorbell+stride]=q->head;
            }
            if(batch.finished==batch.count)return !batch.failed;
            if(regs[REG_CSTS]&2){nv_failed=true;return false;}
            relax();
        }
        hardware_delay(1);
    }
    /* A timed-out device may still own the static DMA buffers. Do not
     * retry/reuse them until the controller is explicitly disabled. */
    nv_failed=true;
    return false;
}
static bool nv_submit(struct nv_queue *q,struct nv_command cmd) {
    return nv_run(q,&cmd,1);
}
static bool identify(uint32_t ns,unsigned type) {
    if(nv_failed)return false;
    memset(data,0,sizeof(data));
    struct nv_command cmd={.op=6,.ns=ns,.arg={type}};
    address_words(cmd.prp,data);
    return nv_submit(&admin,cmd);
}
static bool nv_read_many(unsigned unit,uint64_t lba,void *out,unsigned count){
    (void)unit;
    if(io.depth<2||io.depth>NVME_MAX_DEPTH)return false;
    unsigned max=(io.depth-1)*SECTORS_PER_PAGE;
    if(!count||count>max||lba>=namespace_sectors||count>namespace_sectors-lba||nv_failed)return false;
    struct nv_command cmds[MAX_INFLIGHT]={0};
    unsigned requests=(count+SECTORS_PER_PAGE-1)/SECTORS_PER_PAGE;
    unsigned left=count;
    for(unsigned i=0;i<requests;++i){
        unsigned n=left>SECTORS_PER_PAGE?SECTORS_PER_PAGE:left;
        uint64_t start=lba+(uint64_t)i*SECTORS_PER_PAGE;
        cmds[i]=(struct nv_command){.op=2,.ns=namespace_id,
                                   .arg={(uint32_t)start,(uint32_t)(start>>32),n-1}};
        address_words(cmds[i].prp,read_pages[i]);
        left-=n;
    }
    nv_read_commands+=requests;
    if(!nv_run(&io,cmds,requests))return false;
    /* Publish to caller only after every command succeeds. */
    left=count;
    for(unsigned i=0;i<requests;++i){
        unsigned n=left>SECTORS_PER_PAGE?SECTORS_PER_PAGE:left;
        memcpy((uint8_t*)out+(size_t)i*PAGE_BYTES,read_pages[i],(size_t)n*DISK_SECTOR);
        left-=n;
    }
    if(requests==io.depth-1&&requests>1&&!max_batch_reported){
        max_batch_reported=true;
        print("NVME_MAX_BATCH_OK depth=");number(io.depth);
        print(" outstanding=");number(requests);print(" sectors=");number(count);print("\n");
    }
    return true;
}
static bool nv_transfer(unsigned unit,uint64_t lba,void *sector,bool write) {
    if(!write)return nv_read_many(unit,lba,sector,1);
    if(lba>=namespace_sectors||nv_failed)return false;
    memcpy(data,sector,DISK_SECTOR);
    struct nv_command cmd={.op=1,.ns=namespace_id,
                           .arg={(uint32_t)lba,(uint32_t)(lba>>32),0}};
    address_words(cmd.prp,data);
    return nv_submit(&io,cmd);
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
    unsigned depth=nvme_depth(low&65535,NVME_MAX_DEPTH);
    unsigned admin_depth=nvme_depth(low&65535,NVME_ADMIN_DEPTH);
    if (depth<2) return false;
    ready_timeout=(((low>>24)&255)+1)*500;
    if (ready_timeout>10000) ready_timeout=10000;
    regs[REG_CC]=0;
    if (!nv_ready(false)) return false;
    /* A disabled controller no longer owns these buffers. */
    memset(&admin,0,sizeof(admin));memset(&io,0,sizeof(io));
    nv_failed=false;max_batch_reported=false;nv_read_commands=0;
    admin.depth=admin_depth;io.depth=depth;io.id=1;
    regs[REG_AQA]=((admin.depth-1)<<16)|(admin.depth-1);
    reg_address(REG_ASQ,admin.commands);reg_address(REG_ACQ,(const void*)admin.completions);
    admin.phase=io.phase=true;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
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
    struct nv_command cq={.op=5,.arg={queue_arg,1}},sq={.op=1,.arg={queue_arg,0x10001}};
    address_words(cq.prp,(const void*)io.completions);address_words(sq.prp,io.commands);
    if (!nv_submit(&admin,cq)||!nv_submit(&admin,sq)) return false;
    namespace_sectors=sectors;
    *disk=(struct block_device){.sectors=sectors,.bus="NVMe",.transfer=nv_transfer,.flush=nv_flush,
        .bulk_limit=(depth-1)*SECTORS_PER_PAGE,.read_many=nv_read_many,.read_commands=nv_commands};
    memcpy(disk->model,model,sizeof(model));
    print("NVME_QUEUE_READY depth=");number(depth);print(" max_outstanding=");number(depth-1);
    print(" bulk_sectors=");number(disk->bulk_limit);print("\n");
    return true;
}

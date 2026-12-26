/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include "../src/nvme-queue.h"

int main(void){
    assert(nvme_depth(0,64)==1);
    assert(nvme_depth(1,64)==2);
    assert(nvme_depth(31,64)==32);
    assert(nvme_depth(63,64)==64);
    assert(nvme_depth(65535,64)==64);
    struct nvme_batch b;
    assert(!nvme_batch_begin(&b,1,1,0,1));
    assert(!nvme_batch_begin(&b,64,1,0,64));
    assert(!nvme_batch_begin(&b,16,0,0,0));
    assert(nvme_batch_begin(&b,64,1,65510,63));
    /* CQ arrival may be reversed, CID wraps through zero. */
    for(unsigned i=63;i;--i)
        assert(nvme_batch_complete(&b,1,63,(uint16_t)(65510+i-1),1));
    assert(b.finished==63&&!b.failed);
    assert(b.seen==(UINT64_MAX>>1));
    assert(!nvme_batch_complete(&b,1,63,65510,1));
    assert(nvme_batch_begin(&b,4,0,65535,3));
    assert(!nvme_batch_complete(&b,1,0,65535,1));
    assert(!nvme_batch_complete(&b,0,4,65535,1));
    assert(!nvme_batch_complete(&b,0,3,2,1));
    assert(nvme_batch_complete(&b,0,2,0,0x4003)); /* status error drained */
    assert(!nvme_batch_complete(&b,0,2,0,0x4003)); /* duplicate */
    assert(nvme_batch_complete(&b,0,3,65535,1));
    assert(nvme_batch_complete(&b,0,3,1,1));
    assert(b.finished==3&&b.failed);
    unsigned head=63;bool phase=true;
    nvme_ring_advance(&head,&phase,64);assert(head==0&&!phase);
    for(unsigned i=0;i<64;++i)nvme_ring_advance(&head,&phase,64);
    assert(head==0&&phase);
    puts("NVME_QUEUE_BATCH_OK");
    return 0;
}

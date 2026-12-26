/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_NVME_QUEUE_H
#define ORUX_NVME_QUEUE_H
#include <stdint.h>
#include <stdbool.h>

/* A ring always leaves one SQ entry free. A batch has unique, consecutive
 * 16-bit command identifiers, modulo 65536. Completion order is arbitrary. */
enum { NVME_MAX_DEPTH=64, NVME_ADMIN_DEPTH=16 };
struct nvme_batch {
    uint64_t seen;
    uint16_t first;
    unsigned count, finished, depth, queue_id;
    bool failed;
};
static inline unsigned nvme_depth(unsigned mqes, unsigned limit) {
    unsigned supported=mqes+1;
    return supported<limit?supported:limit;
}
static inline void nvme_ring_advance(unsigned *head,bool *phase,unsigned depth) {
    if (++*head==depth) { *head=0; *phase=!*phase; }
}
static inline bool nvme_batch_begin(struct nvme_batch *b,unsigned depth,unsigned qid,
                                    uint16_t first,unsigned count) {
    if(depth<2||depth>NVME_MAX_DEPTH||!count||count>=depth)return false;
    *b=(struct nvme_batch){.first=first,.count=count,.depth=depth,.queue_id=qid};
    return true;
}
/* A protocol error (bad queue, SQ head, unexpected/duplicate CID) poisons
 * the transport. An ordinary command status error is drained with the
 * rest of the batch: no DMA buffer may be reused before every completion. */
static inline bool nvme_batch_complete(struct nvme_batch *b,unsigned sqid,unsigned sqhead,
                                       uint16_t cid,uint16_t status) {
    unsigned i=(uint16_t)(cid-b->first);
    if(sqid!=b->queue_id||sqhead>=b->depth||i>=b->count||b->finished>=b->count)return false;
    uint64_t bit=UINT64_C(1)<<i;
    if(b->seen&bit)return false;
    b->seen|=bit;
    ++b->finished;
    if(status&0xfffeu)b->failed=true;
    return true;
}
#endif

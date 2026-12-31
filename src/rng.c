/* SPDX-License-Identifier: GPL-2.0-only */
#include "rng_compat.h"
#include "rng_cpu.h"

static unsigned cpu_rng_features;

/* CPU-provided cryptographic random data for platforms without virtio-rng
   (e.g. VirtualBox), or if a real virtio request temporarily times out.
   Never substitute a timer, PRNG seed or fabricated entropy. */
static bool cpu_rng_read(uint8_t *data,unsigned size){
    return rng_cpu_fill(cpu_rng_features,data,size,rng_cpu_rdrand,rng_cpu_rdseed);
}

static uint16_t port, queue_size, seen;
static uint8_t ring[32768] __attribute__((aligned(4096)));
static uint8_t allocation[256] __attribute__((aligned(64)));
static struct virtqueue queue;
static void (*callback)(struct virtqueue *);
static void *pending;
static struct hwrng *registered_rng;
static struct virtio_device device;
extern struct virtio_driver *const linux_rng_driver;

struct descriptor { uint64_t addr; uint32_t len; uint16_t flags,next; };
struct used_item { uint32_t id,len; };
struct available_ring { uint16_t flags,idx,entries[]; };
struct used_ring { uint16_t flags,idx; struct used_item entries[]; };
static volatile struct available_ring *available;
static volatile struct used_ring *used;

void *kzalloc(size_t size,int flags) {
    (void)flags;
    return size<=sizeof(allocation)?memset(allocation,0,size):NULL;
}
void kfree(void *data) { (void)data; }
int hwrng_register(struct hwrng *rng) { registered_rng=rng; return 0; }
void hwrng_unregister(struct hwrng *rng) { if (registered_rng==rng) registered_rng=NULL; }
void virtio_device_ready(struct virtio_device *vdev) { (void)vdev; outb(port+18,7); }
void virtio_reset_device(struct virtio_device *vdev) { (void)vdev; outb(port+18,0); }
static void delete_queue(struct virtio_device *vdev) { (void)vdev; outl(port+8,0); }
static const struct virtio_config cfg={delete_queue};

struct virtqueue *virtio_find_single_vq(struct virtio_device *vdev,void (*cb)(struct virtqueue *),const char *name) {
    (void)name;
    outw(port+14,0);
    queue_size=inw(port+12);
    if (!queue_size||queue_size>1024) return (void *)(intptr_t)-ENODEV;
    memset(ring,0,sizeof(ring));
    seen=0;
    callback=cb; queue.vdev=vdev;
    unsigned offset=sizeof(struct descriptor)*queue_size;
    available=(void *)(ring+offset);
    offset=(offset+6+2*queue_size+4095)&~4095u;
    used=(void *)(ring+offset);
    available->flags=1;
    outl(port+8,(uint32_t)((uintptr_t)ring>>12));
    return &queue;
}
void virtqueue_add_inbuf(struct virtqueue *vq,struct scatterlist *sg,unsigned count,void *token,int flags) {
    (void)vq; (void)count; (void)flags;
    struct descriptor *d=(void *)ring;
    d[0]=(struct descriptor){(uintptr_t)sg->buf,sg->len,2,0};
    pending=token;
    available->entries[available->idx%queue_size]=0;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    ++available->idx;
}
void virtqueue_kick(struct virtqueue *vq) { (void)vq; outw(port+16,0); }
void *virtqueue_get_buf(struct virtqueue *vq,unsigned *len) {
    (void)vq;
    if (used->idx==seen) return NULL;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    *len=used->entries[seen++%queue_size].len;
    unsigned max=((struct descriptor *)(void *)ring)[0].len;
    if (*len>max) *len=max;
    void *token=pending;
    pending=NULL;
    return token;
}
int wait_for_completion_killable(struct completion *c) {
    for (unsigned i=0;i<1000000;++i) {
        if (c->done) return 0;
        if (used->idx!=seen) callback(&queue);
        relax();
    }
    return -ENODEV;
}
void rng_init(void) {
    cpu_rng_features=rng_cpu_features();
    if(cpu_rng_features&RNG_CPU_RDRAND)print("RNG CPU RDRAND available\n");
    if(cpu_rng_features&RNG_CPU_RDSEED)print("RNG CPU RDSEED available\n");
    uint32_t pci=pci_find(0x1af4,0x1005);
    if (pci==UINT32_MAX) return;
    uint32_t bar=pci_read(pci,0x10);
    if (!(bar&1)||(bar&~3u)>UINT16_MAX-24) return;
    port=(uint16_t)(bar&~3u);
    pci_write(pci,4,(pci_read(pci,4)&0xffff)|5);
    outb(port+18,0);
    outb(port+18,1);
    outb(port+18,3);
    outl(port+4,0);
    device.config=&cfg;
    if (!linux_rng_driver->probe(&device)) linux_rng_driver->scan(&device);
}
bool rng_read(uint8_t *data,unsigned size) {
    if(!size)return true;
    /* Retain the host device's existing priority and blocking semantics.
       If it cannot fulfill the whole request, replace the entire buffer
       using a hardware CPU source; cpu_rng_fill scrubs it on failure. */
    if(registered_rng&&registered_rng->read(registered_rng,data,size,true)==(int)size)return true;
    return cpu_rng_read(data,size);
}

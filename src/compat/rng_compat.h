// SPDX-License-Identifier: GPL-2.0-only
#ifndef ORUX_RNG_COMPAT_H
#define ORUX_RNG_COMPAT_H
#include "os.h"

/* Single-device, synchronous subset used by the built-in Linux VirtIO RNG driver. */
typedef uint8_t u8;
#define DEFINE_IDA(name) unsigned name
#define SMP_CACHE_BYTES 32
#define ENODEV 19
#define ENOMEM 12
#define GFP_KERNEL 0
#define VIRTIO_ID_RNG 4
#define VIRTIO_DEV_ANY_ID UINT32_MAX
#define KBUILD_MODNAME "virtio_rng"
#define min_t(type, a, b) ((type)(a)<(type)(b)?(type)(a):(type)(b))
#define smp_load_acquire(ptr) __atomic_load_n(ptr,__ATOMIC_ACQUIRE)
#define smp_store_release(ptr,val) __atomic_store_n(ptr,val,__ATOMIC_RELEASE)
#define IS_ERR(ptr) ((uintptr_t)(ptr)>=(uintptr_t)-4095)
#define PTR_ERR(ptr) ((int)(intptr_t)(ptr))
#define pm_sleep_ptr(fn) (fn)
#define MODULE_DEVICE_TABLE(...)
#define MODULE_DESCRIPTION(...)
#define MODULE_LICENSE(...)
#define module_virtio_driver(driver) struct virtio_driver *const linux_rng_driver=&driver
#define sprintf(dst, format, idx) strcopy(dst,"virtio_rng.0",25)
struct completion { bool done; };
struct scatterlist { void *buf; unsigned len; };
struct virtio_device;
struct virtqueue { struct virtio_device *vdev; };
struct virtio_config { void (*del_vqs)(struct virtio_device *); };
struct virtio_device { void *priv; const struct virtio_config *config; };
struct virtio_device_id { unsigned device, vendor; };
struct virtio_driver {
    struct { const char *name; } driver;
    const struct virtio_device_id *id_table;
    int (*probe)(struct virtio_device *);
    void (*remove)(struct virtio_device *);
    void (*scan)(struct virtio_device *);
    int (*freeze)(struct virtio_device *);
    int (*restore)(struct virtio_device *);
};
struct hwrng {
    int (*read)(struct hwrng *,void *,size_t,bool);
    void (*cleanup)(struct hwrng *);
    unsigned long priv;
    const char *name;
};
static inline void complete(struct completion *c) { c->done=true; }
static inline void reinit_completion(struct completion *c) { c->done=false; }
static inline void init_completion(struct completion *c) { reinit_completion(c); }
static inline void sg_init_one(struct scatterlist *sg,void *buf,unsigned len) {
    sg->buf=buf; sg->len=len;
}
static inline int ida_alloc(unsigned *id,int flags) { (void)id; (void)flags; return 0; }
static inline void ida_free(unsigned *id,int value) { (void)id; (void)value; }
void *kzalloc(size_t size,int flags);
void kfree(void *data);
int wait_for_completion_killable(struct completion *c);
int hwrng_register(struct hwrng *rng);
void hwrng_unregister(struct hwrng *rng);
void *virtqueue_get_buf(struct virtqueue *vq,unsigned *len);
void virtqueue_add_inbuf(struct virtqueue *vq,struct scatterlist *sg,unsigned count,void *token,int flags);
void virtqueue_kick(struct virtqueue *vq);
struct virtqueue *virtio_find_single_vq(struct virtio_device *vdev,void (*cb)(struct virtqueue *),const char *name);
void virtio_device_ready(struct virtio_device *vdev);
void virtio_reset_device(struct virtio_device *vdev);
#endif

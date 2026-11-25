/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "xz/xz_config.h"

static uint8_t payloads[2*1024*1024];
static size_t payloads_used;
static union {
    max_align_t alignment;
    uint8_t data[65536];
} decoder_heap;
static size_t heap_used;

void *xz_alloc(size_t size) {
    size_t align=_Alignof(max_align_t);
    size_t offset=(heap_used+align-1)&~(align-1);
    if (size>sizeof(decoder_heap.data)-offset) return NULL;
    heap_used=offset+size;
    return decoder_heap.data+offset;
}
void xz_free(void *ptr) { (void)ptr; }

static size_t unxz(const uint8_t *src,size_t length,uint8_t *out,size_t capacity) {
    heap_used=0;
    xz_crc32_init(); xz_crc64_init();
    struct xz_dec *decoder=xz_dec_init(XZ_SINGLE,0);
    if (!decoder) return 0;
    struct xz_buf io={.in=src,.in_size=length,.out=out,.out_size=capacity};
    enum xz_ret status=xz_dec_run(decoder,&io);
    xz_dec_end(decoder);
    return status==XZ_STREAM_END&&io.in_pos==length ? io.out_pos : 0;
}

#define MAX_INSTALLED 24
static struct file installed[MAX_INSTALLED];
static unsigned installed_count;

static bool parse_size(const uint8_t *text,unsigned length,unsigned base,size_t *value) {
    *value=0;
    unsigned i=0;
    while (i<length && text[i]==' ') ++i;
    unsigned digits=0;
    for (;i<length&&text[i]>='0'&&text[i]<'0'+base;++i) {
        unsigned digit=text[i]-'0';
        if (*value>(SIZE_MAX-digit)/base) return false;
        *value=*value*base+digit;
        ++digits;
    }
    for (;i<length;++i) if (text[i]!=' ' && text[i]!=0) return false;
    return digits!=0;
}
static const uint8_t *deb_payload(const struct file *deb,size_t *length,bool *compressed) {
    if (deb->size<8 || memcmp(deb->data,"!<arch>\n",8)) return NULL;
    bool format=false;
    for (size_t i=8;deb->size-i>=60;) {
        const uint8_t *hdr=deb->data+i;
        size_t len;
        if (memcmp(hdr+58,"`\n",2)||!parse_size(hdr+48,10,10,&len)||len>deb->size-i-60) return NULL;
        const uint8_t *data=hdr+60;
        if (!memcmp(hdr,"debian-binary",13) && len==4 && !memcmp(data,"2.0\n",4)) format=true;
        if (format && !memcmp(hdr,"data.tar",8)) {
            if (hdr[8]==' '||hdr[8]=='/') *compressed=false;
            else if (!memcmp(hdr+8,".xz",3)&&(hdr[11]==' '||hdr[11]=='/')) *compressed=true;
            else return NULL;
            *length=len;
            return data;
        }
        if ((len&1) && len==deb->size-i-60) break;
        i+=60+len+(len&1);
    }
    return NULL;
}
static bool package_entries(const uint8_t *tar,size_t size,unsigned *count) {
    for (size_t pos=0;size-pos>=512;) {
        const uint8_t *entry=tar+pos;
        if (!entry[0]) return true;
        size_t length;
        if (entry[99]||!parse_size(entry+124,12,8,&length)||length>size-pos-512) return false;
        const char *name=(const char *)entry;
        if (starts(name,"./")) name+=2;
        if (starts(name,"usr/bin/") && (entry[156]=='0'||!entry[156])) {
            name+=8;
            if (!*name||eq(name,".")||eq(name,"..")) return false;
            for (const char *p=name;*p;++p) if (*p=='/') return false;
            if (*count>=MAX_INSTALLED) return false;
            for (unsigned j=0;j<*count;++j) if (eq(installed[j].name,name)) return false;
            installed[(*count)++]=(struct file){name,entry+512,length};
        }
        size_t pad=(-length)&511;
        if (pad>size-pos-512-length) return false;
        pos+=512+length+pad;
    }
    return false;
}
const struct file *installed_find(const char *name) {
    for (unsigned i=0;i<installed_count;++i) if (eq(installed[i].name,name)) return &installed[i];
    return NULL;
}
void package_list(void) {
    for (unsigned i=0;i<installed_count;++i) {
        print("usr/bin/"); print(installed[i].name); print("\n");
    }
}
void package_install(const struct file *deb) {
    if (!security_authorized()) { print(tr("Paket kurmak için sudo gerekli.\n","Use sudo to install packages.\n")); return; }
    if (!deb) { print(tr("Paket bulunamadi.\n","Package not found.\n")); return; }
    if (eq(deb->name,"hello.deb") && installed_find("hello")) {
        print(tr("hello 1.0 zaten kurulu.\n","hello 1.0 is already installed.\n")); return;
    }
    size_t size=0;
    bool compressed=false;
    const uint8_t *tar=deb_payload(deb,&size,&compressed);
    if (tar) {
        uint8_t *out=payloads+payloads_used;
        size_t remaining=sizeof(payloads)-payloads_used;
        if (compressed) size=unxz(tar,size,out,remaining);
        else if (size<=remaining) memcpy(out,tar,size);
        else size=0;
        tar=size?out:NULL;
    }
    unsigned count=installed_count;
    if (!tar||!package_entries(tar,size,&count)||count==installed_count) {
        print(tr("Paket acilamadi. data.tar veya data.tar.xz icinde usr/bin bekleniyor.\n","Cannot open package. Expected usr/bin in data.tar or data.tar.xz.\n")); return;
    }
    installed_count=count;
    payloads_used+=size;
    print(deb->name); print(tr(" RAM'e kuruldu.\n"," installed for this session.\n"));
}

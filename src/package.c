/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "package-manual.h"
#include "xz/xz_config.h"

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

size_t unxz(const uint8_t *src,size_t length,uint8_t *out,size_t capacity) {
    heap_used=0;
    xz_crc32_init(); xz_crc64_init();
    struct xz_dec *decoder=xz_dec_init(XZ_SINGLE,0);
    if (!decoder) return 0;
    struct xz_buf io={.in=src,.in_size=length,.out=out,.out_size=capacity};
    enum xz_ret status=xz_dec_run(decoder,&io);
    xz_dec_end(decoder);
    return status==XZ_STREAM_END&&io.in_pos==length ? io.out_pos : 0;
}

struct package_files {
    struct package_files *next;
    size_t count;
    char digest[65];
    struct file entries[];
};
static struct package_files *packages;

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
static bool package_path(const char *name) {
    if(!starts(name,"usr/")&&!starts(name,"opt/")&&!starts(name,"etc/")&&
       !starts(name,"lib/")&&!starts(name,"lib64/")&&!starts(name,"bin/")&&
       !starts(name,"sbin/"))return false;
    for(const char *p=name;*p;){
        const char *part=p;while(*p&&*p!='/'){
            if(*p=='\\'||(unsigned char)*p<32)return false;
            p++;
        }
        size_t n=(size_t)(p-part);
        if(!n||n>63||(n==1&&part[0]=='.')||(n==2&&part[0]=='.'&&part[1]=='.'))return false;
        if(*p)p++;
    }
    return true;
}
/* exFAT does not contain POSIX link records. For package-local links
   to regular files, materialize the verified target bytes under the link
   pathname. Reject traversal outside the supported guest filesystem. */
static bool package_link_path(const char *name,const uint8_t *entry,char out[256]) {
    const char *link=(const char *)entry+157;
    if(entry[256]||!*link)return false;
    size_t used=0;
    if(entry[156]=='2'&&*link!='/'){
        for(size_t i=0;name[i];i++)if(name[i]=='/')used=i+1;
        if(used>=256)return false;
        memcpy(out,name,used);
    }else if(*link=='/')++link;
    while(*link){
        while(*link=='/')++link;
        if(!*link)break;
        const char *part=link;while(*link&&*link!='/')++link;
        size_t n=(size_t)(link-part);
        if(n==1&&part[0]=='.')continue;
        if(n==2&&part[0]=='.'&&part[1]=='.'){
            if(!used)return false;
            if(out[used-1]=='/')--used;
            while(used&&out[used-1]!='/')--used;
            continue;
        }
        if(used&&out[used-1]!='/'){if(used>=255)return false;out[used++]='/';}
        if(n>255-used)return false;
        memcpy(out+used,part,n);used+=n;
    }
    if(!used)return false;
    out[used]=0;
    return package_path(out);
}
static const uint8_t *package_find_target(const uint8_t *tar,size_t size,const char *name,
                                          size_t *length,unsigned depth) {
    if(depth==8)return NULL;
    for(size_t pos=0;size-pos>=512;){
        const uint8_t *entry=tar+pos;
        size_t bytes;
        if(!entry[0]||entry[99]||!parse_size(entry+124,12,8,&bytes)||bytes>size-pos-512)return NULL;
        const char *path=(const char *)entry;
        if(starts(path,"./"))path+=2;
        if(!entry[345]&&eq(path,name)){
            if(!entry[156]||entry[156]=='0'){*length=bytes;return entry+512;}
            if(entry[156]=='1'||entry[156]=='2'){
                char target[256];
                if(package_link_path(path,entry,target))return package_find_target(tar,size,target,length,depth+1);
            }
            return NULL;
        }
        size_t pad=(-bytes)&511;
        if(pad>size-pos-512-bytes)return NULL;
        pos+=512+bytes+pad;
    }
    return NULL;
}
static bool package_entries(const uint8_t *tar,size_t size,size_t *count,struct file *entries,size_t *unresolved) {
    for (size_t pos=0;size-pos>=512;) {
        const uint8_t *entry=tar+pos;
        if (!entry[0]) return true;
        size_t length;
        if (entry[99]||!parse_size(entry+124,12,8,&length)||length>size-pos-512) return false;
        const char *name=(const char *)entry;
        if (starts(name,"./")) name+=2;
        bool regular=entry[156]=='0'||!entry[156],link=entry[156]=='1'||entry[156]=='2';
        if((regular||link)&&(starts(name,"usr/")||starts(name,"opt/")||
            starts(name,"etc/")||starts(name,"lib/")||starts(name,"lib64/")||
            starts(name,"bin/")||starts(name,"sbin/"))) {
            /* Do not silently truncate ustar prefix or GNU long paths. */
            if(entry[345]||!package_path(name))return false;
            size_t file_size=length;const uint8_t *file_data=entry+512;
            if(link){
                char target[256];
                file_data=package_link_path(name,entry,target)?
                    package_find_target(tar,size,target,&file_size,0):NULL;
                if(!file_data)(*unresolved)++;
            }
            if(file_data){
                if (entries) {
                    const struct file *prior=installed_find(name);
                    if(prior&&(prior->size!=file_size||memcmp(prior->data,file_data,file_size)))return false;
                    for (size_t j=0;j<*count;++j) if (eq(entries[j].name,name)) return false;
                    entries[*count]=(struct file){name,file_data,file_size};
                }
                ++*count;
            }
        }
        size_t pad=(-length)&511;
        if (pad>size-pos-512-length) return false;
        pos+=512+length+pad;
    }
    return false;
}
const struct file *installed_find(const char *name) {
    if(*name=='/')++name;
    static const char *dirs[]={"usr/local/bin/","usr/bin/","bin/","usr/sbin/","sbin/"};
    bool basename=true;for(const char *s=name;*s;s++)if(*s=='/')basename=false;
    for (struct package_files *p=packages;p;p=p->next)
        for (size_t i=0;i<p->count;++i){
            const char *path=p->entries[i].name;
            if(eq(path,name))return &p->entries[i];
            if(basename)for(unsigned d=0;d<sizeof(dirs)/sizeof(*dirs);d++)
                if(starts(path,dirs[d])&&eq(path+strlen(dirs[d]),name))return &p->entries[i];
        }
    return NULL;
}
void package_list(void) {
    for (struct package_files *p=packages;p;p=p->next)
        for (size_t i=0;i<p->count;++i) {
            print("/"); print(p->entries[i].name); print("\n");
        }
}
bool package_digest_installed(const char *digest){
    for(struct package_files *p=packages;p;p=p->next)if(eq(p->digest,digest))return true;
    return false;
}
static bool load_package(const struct file *deb,bool report) {
    char digest[65];package_digest_hex(deb->data,deb->size,digest);
    if(package_digest_installed(digest))return true;
    size_t length=0,available;
    bool compressed=false;
    const uint8_t *data=deb_payload(deb,&length,&compressed);
    if (!data) return false;
    uint8_t *base=package_workspace(&available);
    size_t input=deb->data==base?deb->size:0;
    if (!base||input>available) return false;
    uint8_t *scratch=base+input;
    size_t room=available-input;
    const uint8_t *tar=data;
    if (compressed) {
        length=unxz(data,length,scratch,room);
        tar=scratch;
    }
    size_t count=0,unresolved=0;
    if (!length||length>room||!package_entries(tar,length,&count,NULL,&unresolved)) return false;
    if (!count) {
        if (report) print(tr("Arşiv okundu. Debian sistem dizinleri altında kurulabilir normal dosya yok.\n",
                             "Archive read. No installable regular files under supported Debian system directories.\n"));
        return false;
    }
    if (count>(room-length)/sizeof(struct file)) return false;
    size_t entries=count*sizeof(struct file);
    if (room-length-entries<sizeof(struct package_files)) return false;
    size_t start=(available-length-entries-sizeof(struct package_files))&~(size_t)(_Alignof(max_align_t)-1);
    if (start<input) return false;
    struct package_files *p=(void *)(base+start);
    uint8_t *stored=(uint8_t *)(p->entries+count);
    memmove(stored,tar,length);
    count=0;unresolved=0;
    if (!package_entries(stored,length,&count,p->entries,&unresolved)) return false;
    if(report&&unresolved){
        print(tr("Paket dışı veya desteklenmeyen bağlantı sayısı: ","External or unsupported package links: "));
        number(unresolved);print("\n");
    }
    if (report) for (size_t i=0;i<count;++i) {
        const struct file *entry=&p->entries[i];
        /* exFAT cannot represent ':' in names. Keep such optional manual
           pages in the exact original .deb archive (and installed package
           lookup), instead of aborting extraction of runtime files. */
        if(package_archive_only_manual(entry->name)){
            print(tr("Kılavuz yalnız paket arşivinde: /","Manual retained in package archive only: /"));
            print(entry->name);print("\n");continue;
        }
        if(!disk_install_opt(entry)) {
            print(tr("Diske yazılamadı: /","Could not write: /")); print(entry->name); print("\n");
            return false;
        }
    }
    p->count=count;
    memcpy(p->digest,digest,sizeof digest);
    p->next=packages;
    packages=p;
    package_commit_space(start);
    return true;
}
void package_restore(const struct file *deb) {
    (void)load_package(deb,false);
}
bool package_install_checked(const struct file *deb) {
    if (!security_authorized()) { print(tr("Paket kurmak için sudo gerekli.\n","Use sudo to install packages.\n")); return false; }
    if (!deb) { print(tr("Paket bulunamadı.\n","Package not found.\n")); return false; }
    char digest[65];package_digest_hex(deb->data,deb->size,digest);
    if(package_digest_installed(digest)){
        print(deb->name);print(tr(" zaten kurulu.\n"," already installed.\n"));return true;
    }
    if (!load_package(deb,true)) {
        print(tr("Paket açılamadı. data.tar veya data.tar.xz içinde desteklenen Debian dizinleri bekleniyor.\n",
                 "Cannot open package. Expected supported Debian directories in data.tar or data.tar.xz.\n"));
        return false;
    }
    char name[64];
    strcopy(name,deb->name,sizeof(name));
    const struct file archive={name,deb->data,deb->size};
    bool saved=disk_save_package(&archive);
    print(name);
    print(saved?tr(" kuruldu ve diske kaydedildi.\n"," installed and saved to disk.\n"):
                tr(" RAM'e kuruldu. Diske kaydedilemedi.\n"," installed for this session. Could not save to disk.\n"));
    return true;
}
void package_install(const struct file *deb){(void)package_install_checked(deb);}

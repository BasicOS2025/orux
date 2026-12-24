/* SPDX-License-Identifier: GPL-2.0-only */
#include "guest_disk.h"
#include "apt-plan.h"
static bool deb_name(const char *s) {
    size_t n=strlen(s);
    return n>4&&eq(s+n-4,".deb");
}
static const struct file *local_package(const char *name) {
    if (starts(name,"./")) name+=2;
    if (!*name) return NULL;
    if (deb_name(name)) return file_find(name);
    char exact[1024];
    size_t n=strlen(name);
    if (n+5>sizeof(exact)) return NULL;
    memcpy(exact,name,n);
    memcpy(exact+n,".deb",5);
    const struct file *file=file_find(exact);
    if (file) return file;
    /* Accept Debian's package_version_arch.deb, but never choose silently
       between two versions of the same package. */
    const char *match=NULL;
    for (unsigned source=0;source<2;++source) {
        for (unsigned i=0;;++i) {
            const struct file *f=source?disk_file_at(i):boot_file_at(i);
            if (!f) break;
            if ((source&&disk_is_directory(i))||!deb_name(f->name)||
                !starts(f->name,name)||f->name[n]!='_') continue;
            if (match&&!eq(match,f->name)) {
                print(tr("Birden fazla sürüm var. Tam .deb adını kullanın.\n",
                         "Multiple versions. Specify the full .deb filename.\n"));
                return NULL;
            }
            match=f->name;
        }
    }
    return match?file_find(match):NULL;
}
#ifdef __x86_64__
static const struct catalog_entry {
    const char *name,*path;
    unsigned size;
    const char *digest,*version,*pre_dependencies,*dependencies,*unresolved;
} catalog[]={
#include "debian_catalog.inc"
};
static const struct runtime_provider {
    const char *name,*version,*path;
    unsigned size;
    const char *digest;
} runtime_providers[]={
#define ORUX_CATALOG_RUNTIME
#include "debian_catalog.inc"
#undef ORUX_CATALOG_RUNTIME
};
static char apt_proxy[160];
enum { CATALOG_COUNT=sizeof(catalog)/sizeof(*catalog) };
static int catalog_find(const char *name){
    for(unsigned i=0;i<CATALOG_COUNT;i++)if(eq(name,catalog[i].name))return (int)i;
    return -1;
}
static bool runtime_abi_provided(const struct catalog_entry *entry){
    unsigned matches=0;
    for(unsigned i=0;i<sizeof(runtime_providers)/sizeof(*runtime_providers);i++){
        const struct runtime_provider *p=&runtime_providers[i];
        if(!eq(p->name,entry->name)||!eq(p->version,entry->version))continue;
        ++matches;
        struct exfat_node node;
        size_t available;uint8_t *buffer=package_workspace(&available);
        if(!buffer||p->size>available||!disk_system_file(p->path,&node)||node.length!=p->size||
           !exfat_read(&node,0,buffer,p->size)||!package_digest_ok(buffer,p->size,p->digest))return false;
    }
    if(matches){
        print("APT runtime ABI verified: ");print(entry->name);print(" ");print(entry->version);print("\n");
        return true;
    }
    return false;
}
static bool download_entry(const struct catalog_entry *entry){
    const char *mirror="http://deb.debian.org/debian";
    char url[384],filename[64];
    size_t n=strlen(mirror),len=strlen(entry->path);
    if(n+len+2>sizeof(url))return false;
    memcpy(url,mirror,n);url[n++]='/';memcpy(url+n,entry->path,len+1);
    size_t available=0;
    uint8_t *buffer=package_workspace(&available);
    if(!buffer||available<entry->size+2u){print("Not enough package workspace\n");return false;}
    print("GET ");print(url);print("\n");
    const char *error=http_package(url,buffer,entry->size,entry->digest,*apt_proxy?apt_proxy:NULL);
    if(error){print(error);print("\n");return false;}
    n=strlen(entry->name);
    if(n+5>sizeof(filename))return false;
    memcpy(filename,entry->name,n);memcpy(filename+n,".deb",5);
    const struct file deb={filename,buffer,entry->size};
    return package_install_checked(&deb)&&package_digest_installed(entry->digest);
}
static bool catalog_provided(void *context,unsigned index){
    (void)context;const struct catalog_entry *entry=&catalog[index];
    return package_digest_installed(entry->digest)||runtime_abi_provided(entry);
}
static bool catalog_valid(void *context,unsigned index){
    (void)context;const struct catalog_entry *entry=&catalog[index];
    if(!*entry->unresolved)return true;
    print("Unresolved signed dependency: ");print(entry->unresolved);print("\n");return false;
}
static int catalog_next(void *context,unsigned index,bool pre,unsigned *cursor,unsigned *child){
    (void)context;const struct catalog_entry *entry=&catalog[index];
    const char *next=(pre?entry->pre_dependencies:entry->dependencies)+*cursor;
    if(!*next)return 0;
    char dependency[64];size_t n=0;
    while(next[n]&&next[n]!=','){if(n+1>=sizeof(dependency))return -1;dependency[n]=next[n];++n;}
    dependency[n]=0;*cursor+=(unsigned)n+(next[n]==',');
    int found=catalog_find(dependency);
    if(found<0){print("APT dependency missing: ");print(dependency);print("\n");return -1;}
    *child=(unsigned)found;return 1;
}
static bool catalog_install(void *context,unsigned index){
    (void)context;return download_entry(&catalog[index]);
}
static bool install_remote(const char *name){
    int index=catalog_find(name);if(index<0)return false;
    uint8_t marks[CATALOG_COUNT]={0},ready[CATALOG_COUNT]={0};
    uint16_t order[CATALOG_COUNT],schedule[CATALOG_COUNT];
    const struct apt_plan_ops ops={NULL,catalog_provided,catalog_valid,catalog_next,catalog_install};
    struct apt_plan plan={CATALOG_COUNT,0,marks,ready,order,schedule,&ops};
    print("APT dependency plan (signed pinned versions): ");print(name);print("\n");
    enum apt_plan_result result=apt_plan_execute(&plan,(unsigned)index);
    if(result==APT_PLAN_OK){
        print("APT dependency plan complete: ");print(name);print("\n");
    }else{
        if(result==APT_PLAN_PRE_CYCLE)print("Unsupported Pre-Depends cycle; no packages unpacked\n");
        else if(result==APT_PLAN_INVALID)print("Invalid dependency closure; no packages unpacked\n");
        print("APT installation incomplete: ");print(name);print("\n");
    }
    return true;
}
#endif
static void apt_command(char *arg) {
#ifdef __x86_64__
    if (starts(arg,"proxy ")) {
        if (!security_authorized()) { print("sudo apt proxy <http://host:port|off>\n"); return; }
        if (eq(arg+6,"off")) *apt_proxy=0;
        else if (starts(arg+6,"http://")&&strlen(arg+6)<sizeof(apt_proxy))
            strcopy(apt_proxy,arg+6,sizeof(apt_proxy));
        else { print("apt proxy <http://host:port|off>\n"); return; }
        print("APT proxy OK\n");
        return;
    }
#endif
    if (eq(arg,"list")||eq(arg,"update")) {
#ifdef __x86_64__
        print("Debian trixie amd64 (pinned)\n");
        for (unsigned i=0;i<sizeof(catalog)/sizeof(*catalog);++i) {
            print(catalog[i].name); print(" ");
        }
        print("\n");
#endif
        print(tr("Yerel paketler\n","Local packages\n"));
        for (unsigned source=0;source<2;++source) {
            for (unsigned i=0;;++i) {
                const struct file *f=source?disk_file_at(i):boot_file_at(i);
                if (!f) break;
                if ((!source||!disk_is_directory(i))&&deb_name(f->name)) {
                    print(f->name); print("\n");
                }
            }
        }
        return;
    }
    if (starts(arg,"install ")) {
        if (!security_authorized()) { print("sudo apt install <paket>\n"); return; }
        arg+=8;
        bool found=false;

        while (*arg) {
            while (*arg==' '||*arg=='\t') ++arg;
            if (!*arg) break;
            char *name=arg;
            char quote=*arg=='"'||*arg=='\''?*arg++:0;
            if (quote) ++name;
            while (*arg&&(quote?*arg!=quote:*arg!=' '&&*arg!='\t')) ++arg;
            if (quote&&!*arg) { print(tr("Tırnak kapatılmadı.\n","Unclosed quote.\n")); return; }
            if (*arg) *arg++=0;
            if (eq(name,"-y")||eq(name,"--yes")) continue;

            found=true;
#ifdef __x86_64__
            /* A local namesake must not shadow a pinned Debian package. */
            if (install_remote(name)) continue;
#endif
            const struct file *deb=local_package(name);
            if (!deb) {
                print(name);
                print(tr(" yerel depoda bulunamadı.\n"," not found in local repository.\n"));
            } else package_install(deb);
        }
        if (found) return;
    }
    print("apt update | apt list | sudo apt install [-y] <paket> ...\n");
}

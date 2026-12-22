/* SPDX-License-Identifier: GPL-2.0-only */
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
    const char *digest;
} catalog[]={
#include "debian_catalog.inc"
};
static char apt_proxy[160];
static bool install_remote(const char *name) {
    const char *mirror="http://deb.debian.org/debian";
    for (unsigned i=0;i<sizeof(catalog)/sizeof(*catalog);++i) {
        const struct catalog_entry *entry=&catalog[i];
        if (!eq(name,entry->name)) continue;
        char url[384],filename[64];
        size_t n=strlen(mirror),len=strlen(entry->path);
        if (!starts(mirror,"http://")||n+len+2>sizeof(url)) {
            print("Invalid mirror URL\n");
            return true;
        }
        memcpy(url,mirror,n);
        if (url[n-1]!='/') url[n++]='/';
        memcpy(url+n,entry->path,len+1);
        size_t available=0;
        uint8_t *buffer=package_workspace(&available);
        if (!buffer||available<entry->size+2u) { print("Not enough package workspace\n"); return true; }
        print("GET "); print(url); print("\n");
        const char *error=http_package(url,buffer,entry->size,entry->digest,*apt_proxy?apt_proxy:NULL);
        if (error) { print(error); print("\n"); return true; }
        n=strlen(name);
        if (n+5>sizeof(filename)) return true;
        memcpy(filename,name,n);
        memcpy(filename+n,".deb",5);
        const struct file deb={filename,buffer,entry->size};
        package_install(&deb);
        return true;
    }
    return false;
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

#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static void fail(const char *s){perror(s);exit(1);}
static void check(int ok,const char *s){if(!ok){fprintf(stderr,"FAIL %s\n",s);exit(2);}}
static void scan(DIR *dir,const char *file){
    unsigned found=0,sub=0,dot=0,parent=0,nested=0;struct dirent *entry;
    errno=0;
    while((entry=readdir(dir))){
        if(!strcmp(entry->d_name,"."))dot++;
        else if(!strcmp(entry->d_name,".."))parent++;
        else if(!strcmp(entry->d_name,"sub")){check(entry->d_type==DT_DIR,"physical dir type");sub++;}
        else if(file&&!strcmp(entry->d_name,file)){
            check(entry->d_type==DT_REG&&entry->d_ino!=0,"RAM file type");found++;
        }else if(!strcmp(entry->d_name,"nested"))nested++;
    }
    if(errno)fail("readdir");
    check(dot==1&&parent==1&&sub==1&&nested==0&&found==(file?1:0),"overlay names exactly once");
}
int main(void){
    const char *p="/tmp/basicos-dir-overlay",*a="/tmp/basicos-dir-overlay/a",*b="/tmp/basicos-dir-overlay/b";
    if(mkdir(p,0700)&&errno!=EEXIST)fail("mkdir");
    if(mkdir("/tmp/basicos-dir-overlay/sub",0700)&&errno!=EEXIST)fail("mkdir sub");
    if(unlink(a)&&errno!=ENOENT)fail("unlink old a");
    if(unlink(b)&&errno!=ENOENT)fail("unlink old b");
    int fd=open(a,O_CREAT|O_EXCL|O_WRONLY,0600);
    if(fd<0||write(fd,"x",1)!=1||close(fd))fail("file a");
    fd=open("/tmp/basicos-dir-overlay/sub/nested",O_CREAT|O_WRONLY,0600);
    if(fd<0||close(fd))fail("nested");
    DIR *dir=opendir(p);if(!dir)fail("opendir");
    scan(dir,"a");rewinddir(dir);
    if(rename(a,b))fail("rename");
    scan(dir,"b");rewinddir(dir);
    if(unlink(b))fail("unlink b");
    scan(dir,NULL);
    if(closedir(dir))fail("closedir");
    puts("TMPFS_DIR_OVERLAY_REWIND_RENAME_OK");return 0;
}


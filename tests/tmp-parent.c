#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
static void check(int x,const char *s){if(!x){perror(s);exit(1);}}
int main(void){
    const char *p="/tmp/basicos-parent-v35",*src="/tmp/basicos-parent-v35/file",*dest="/tmp/basicos-parent-v35/newdir/file";
    struct stat st;
    errno=0;check(open("/tmp/basicos-absent-parent-v35/file",O_CREAT|O_RDWR,0600)==-1&&errno==ENOENT,"open missing parent");
    check(mkdir(p,0700)==0||errno==EEXIST,"mkdir");
    int fd=open(src,O_CREAT|O_RDWR,0600);
    check(fd>=0&&write(fd,"x",1)==1&&close(fd)==0,"create valid");
    errno=0;check(rename(src,dest)==-1&&errno==ENOENT,"rename missing parent");
    check(stat(src,&st)==0&&st.st_size==1,"source preserved");
    check(mkdir("/tmp/basicos-parent-v35/newdir",0700)==0||errno==EEXIST,"mkdir dest");
    check(rename(src,dest)==0&&stat(dest,&st)==0&&st.st_size==1,"rename valid");
    check(unlink(dest)==0,"unlink");
    puts("TMPFS_PARENT_ENOENT_RENAME_OK");return 0;
}


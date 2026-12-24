#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
static void fail(const char *s){perror(s);exit(1);}
static void check(int ok,const char *s){if(!ok){fprintf(stderr,"FAIL %s\n",s);exit(2);}}
int main(void){
    const char *p="/tmp/basicos-utimens-probe";
    struct timespec explicit[2]={{1700000001,123456789},{1700000002,987654321}};
    struct stat st;
    struct statx sx;
    if(unlink(p)&&errno!=ENOENT)fail("unlink old");
    errno=0;
    check(utimensat(AT_FDCWD,p,explicit,0)==-1&&errno==ENOENT,"missing path ENOENT");
    int fd=open(p,O_CREAT|O_EXCL|O_RDWR,0600);
    if(fd<0)fail("open");
    if(fstat(fd,&st))fail("fstat initial");
    check(st.st_mtim.tv_sec>1700000000,"real initial time");
    if(utimensat(AT_FDCWD,p,explicit,0))fail("utimensat explicit");
    if(fstat(fd,&st))fail("fstat explicit");
    check(st.st_atim.tv_sec==explicit[0].tv_sec&&st.st_atim.tv_nsec==explicit[0].tv_nsec&&
          st.st_mtim.tv_sec==explicit[1].tv_sec&&st.st_mtim.tv_nsec==explicit[1].tv_nsec,"exact times");
    if(stat(p,&st)||statx(AT_FDCWD,p,0,STATX_BASIC_STATS,&sx))fail("stat/statx");
    check(sx.stx_mtime.tv_sec==explicit[1].tv_sec&&sx.stx_mtime.tv_nsec==explicit[1].tv_nsec,"statx exact mtime");
    struct timespec now[2]={{0,UTIME_NOW},{0,UTIME_OMIT}};
    if(futimens(fd,now))fail("futimens now omit");
    if(fstat(fd,&st))fail("fstat now");
    check(st.st_atim.tv_sec>1700000000&&st.st_mtim.tv_sec==explicit[1].tv_sec&&st.st_mtim.tv_nsec==explicit[1].tv_nsec,"NOW/OMIT");
    struct timespec bad[2]={{1,1000000000},{0,UTIME_OMIT}};
    errno=0;check(futimens(fd,bad)==-1&&errno==EINVAL,"invalid nsec EINVAL");
    if(fstat(fd,&st))fail("fstat unchanged");
    check(st.st_mtim.tv_sec==explicit[1].tv_sec,"unchanged invalid");
    if(write(fd,"x",1)!=1)fail("write");
    if(fstat(fd,&st))fail("fstat write");
    check(st.st_mtim.tv_sec>1700000000,"mtime changes on write");
    errno=0;check(utimensat(AT_FDCWD,"/etc/passwd",explicit,0)==-1&&errno==EROFS,"system immutable");
    if(close(fd)||unlink(p))fail("cleanup");
    puts("TMPFS_UTIMENSAT_STATX_NOW_OMIT_OK");return 0;
}


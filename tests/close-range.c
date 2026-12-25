#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/syscall.h>
#include <unistd.h>
static int range_close(unsigned a,unsigned b,unsigned flags){return (int)syscall(SYS_close_range,a,b,flags);}
static int gone(int fd){errno=0;return fcntl(fd,F_GETFD)==-1&&errno==EBADF;}
int main(void){
    int p[2];if(pipe(p))return 1;
    int low=fcntl(p[0],F_DUPFD,20), mid=fcntl(p[1],F_DUPFD,22), high=fcntl(p[1],F_DUPFD,24);
    if(low!=20||mid!=22||high!=24)return 2;
    if(range_close(22,23,4)||fcntl(mid,F_GETFD)!=FD_CLOEXEC||fcntl(low,F_GETFD)||fcntl(high,F_GETFD))return 3;
    if(range_close(21,23,0)||!gone(mid)||fcntl(low,F_GETFD)||fcntl(high,F_GETFD))return 4;
    if(range_close(24,UINT32_MAX,2)||!gone(high)||fcntl(low,F_GETFD))return 5;
    if(range_close(UINT32_MAX,UINT32_MAX,0))return 6;
    errno=0;if(range_close(4,3,0)!=-1||errno!=EINVAL)return 7;
    errno=0;if(range_close(22,23,1)!=-1||errno!=EINVAL)return 8;
    if(write(p[1],"x",1)!=1)return 9;
    char c=0;if(read(low,&c,1)!=1||c!='x')return 10;
    if(close(low)||close(p[0])||close(p[1]))return 11;
    puts("NATIVE_CLOSE_RANGE_FLAGS_AND_REFS_OK");return 0;
}

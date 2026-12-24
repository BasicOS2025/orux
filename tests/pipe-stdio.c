#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>
static void fail(const char *s){perror(s);exit(1);}
static void check(int ok,const char *s){if(!ok){fprintf(stderr,"FAIL %s\n",s);exit(2);}}
int main(void){
    int p[2];struct stat a,b;
    if(pipe2(p,O_NONBLOCK|O_CLOEXEC))fail("pipe2");
    if(fstat(p[0],&a)||fstat(p[1],&b))fail("fstat");
    check(S_ISFIFO(a.st_mode)&&S_ISFIFO(b.st_mode)&&a.st_ino==b.st_ino&&a.st_ino,"FIFO same inode");
    struct pollfd pf={p[0],POLLIN|POLLOUT,0};
    check(poll(&pf,1,0)==0,"empty read no writable");
    pf.fd=p[1];check(poll(&pf,1,0)==1&&(pf.revents&POLLOUT)&&!(pf.revents&POLLIN),"write poll direction");
    char data[4096];memset(data,'x',sizeof data);
    errno=0;check(write(p[0],data,1)==-1&&errno==EBADF,"read fd write denied");
    errno=0;check(read(p[1],data,1)==-1&&errno==EBADF,"write fd read denied");
    int capacity=fcntl(p[1],F_GETPIPE_SZ);check(capacity==16384,"real capacity");
    for(int i=0;i<4;i++)check(write(p[1],data,sizeof data)==sizeof data,"fill");
    errno=0;check(write(p[1],data,1)==-1&&errno==EAGAIN,"full EAGAIN");
    check(read(p[0],data,1)==1&&data[0]=='x',"drain one");
    struct iovec v[2]={{"a",1},{"b",1}};
    errno=0;check(writev(p[1],v,2)==-1&&errno==EAGAIN,"atomic writev");
    check(read(p[0],data,4095)==4095,"drain block");
    check(writev(p[1],v,2)==2,"writev real");
    close(p[1]);
    size_t total=0;ssize_t n;
    while((n=read(p[0],data,sizeof data))>0)total+=(size_t)n;
    check(n==0&&total==12290,"EOF and bytes");
    close(p[0]);
    int in[2],out[2];
    if(pipe(in)||pipe(out))fail("pipes");
    pid_t pid=fork();if(pid<0)fail("fork");
    if(!pid){
        close(in[1]);close(out[0]);
        if(dup2(in[0],0)!=0||dup2(out[1],1)!=1)_exit(91);
        close(in[0]);close(out[1]);
        if(fstat(0,&a)||fstat(1,&b)||!S_ISFIFO(a.st_mode)||!S_ISFIFO(b.st_mode))_exit(92);
        if(isatty(0)||isatty(1))_exit(93);
        char *const args[]={"cat",NULL};
        char *const env[]={"PATH=/usr/bin:/bin",NULL};
        execve("/usr/bin/cat",args,env);_exit(94);
    }
    close(in[0]);close(out[1]);
    const char msg[]="BASICOS_PIPE_LOW_FD_OK\n";
    if(write(in[1],msg,sizeof msg-1)!=sizeof msg-1)fail("parent write");
    close(in[1]);char got[128]={0};size_t used=0;
    while((n=read(out[0],got+used,sizeof got-1-used))>0){
        used+=(size_t)n;if(used==sizeof got-1)break;
    }
    close(out[0]);int status=0;
    if(waitpid(pid,&status,0)!=pid)fail("waitpid");
    check(WIFEXITED(status)&&WEXITSTATUS(status)==0&&used==sizeof msg-1&&!memcmp(got,msg,used),"exec cat roundtrip");
    puts("PIPE_FIFO_ATOMIC_DUP2_EXEC_OK");return 0;
}


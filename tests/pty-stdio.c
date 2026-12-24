#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

static void fail(const char *why){perror(why);exit(1);}
static void child_fail(int fd,const char *why){
    const char *prefix="PTY_CHILD_FAIL ";
    if(write(fd,prefix,strlen(prefix))<0)_exit(91);
    if(write(fd,why,strlen(why))<0)_exit(91);
    if(write(fd,"\n",1)<0)_exit(91);
    _exit(91);
}
int main(void){
    int m=posix_openpt(O_RDWR|O_NOCTTY|O_CLOEXEC);
    if(m<0||grantpt(m)||unlockpt(m))fail("master");
    char path[128];
    if(ptsname_r(m,path,sizeof path))fail("ptsname");
    int s=open(path,O_RDWR|O_NOCTTY|O_CLOEXEC);
    if(s<0)fail("slave");
    pid_t pid=fork();
    if(pid<0)fail("fork");
    if(!pid){
        close(m);
        if(setsid()<0)child_fail(s,"setsid");
        if(ioctl(s,TIOCSCTTY,0))child_fail(s,"TIOCSCTTY");
        pid_t pg=getpgrp(),actual=0;
        if(pg<=0||ioctl(s,TIOCGPGRP,&actual)||pg!=actual)child_fail(s,"TIOCGPGRP");
        if(ioctl(s,TIOCSPGRP,&pg))child_fail(s,"TIOCSPGRP");
        for(int i=0;i<3;i++)if(dup2(s,i)!=i)child_fail(s,"dup2");
        close(s);
        struct stat st;
        if(fstat(0,&st)||!S_ISCHR(st.st_mode)||!isatty(1)||!isatty(2))child_fail(2,"isatty/fstat");
        if(fcntl(0,F_GETFD)!=0||fcntl(1,F_GETFL)<0)child_fail(2,"fcntl");
        if(lseek(0,0,SEEK_CUR)>=0||errno!=ESPIPE)child_fail(2,"lseek");
        int alias=dup(1);
        if(alias<0||write(alias,"PTY_ALIAS_OK\n",13)!=13||close(alias))child_fail(2,"dup alias");
        int tty=open("/dev/tty",O_RDWR|O_NOCTTY);
        if(tty<0||ioctl(tty,TIOCGPGRP,&actual)||actual!=pg||close(tty))child_fail(2,"dev tty");
        if(write(1,"PTY_CHILD_READY\n",16)!=16)child_fail(2,"ready");
        char *const args[]={"sh","-c","read x; echo PTY_STDIO_OK:$x",NULL};
        char *const env[]={"PATH=/bin:/usr/bin","TERM=xterm","SHELL=/bin/sh",NULL};
        execve("/bin/sh",args,env);
        child_fail(2,"execve");
    }
    close(s);
    char buffer[2048]={0};size_t used=0;
    int sent=0;
    for(int i=0;i<30;i++){
        struct pollfd pf={.fd=m,.events=POLLIN};
        int n=poll(&pf,1,1000);
        if(n<0)fail("poll");
        if(n&&(pf.revents&POLLIN)){
            ssize_t got=read(m,buffer+used,sizeof(buffer)-1-used);
            if(got<0&&errno!=EIO)fail("read");
            if(got>0){used+=(size_t)got;buffer[used]=0;}
            if(strstr(buffer,"PTY_CHILD_FAIL"))break;
            if(!sent&&strstr(buffer,"PTY_CHILD_READY")){
                if(write(m,"native\n",7)!=7)fail("write input");
                sent=1;
            }
            if(strstr(buffer,"PTY_STDIO_OK:native"))break;
        }
        if(n&&(pf.revents&POLLHUP))break;
        if(used>=sizeof(buffer)-1)break;
    }
    close(m); /* release a blocked reader even if the test timed out */
    int status=0;
    if(waitpid(pid,&status,0)!=pid)fail("waitpid");
    printf("PTY transcript: %s\n",buffer);
    if(!WIFEXITED(status)||WEXITSTATUS(status)||!strstr(buffer,"PTY_ALIAS_OK")||!strstr(buffer,"PTY_STDIO_OK:native")){
        fprintf(stderr,"PTY child status %d, input sent %d\n",status,sent);return 2;
    }
    puts("PTY_STDIO_FORK_EXEC_SHELL_OK");return 0;
}


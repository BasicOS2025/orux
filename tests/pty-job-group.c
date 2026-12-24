#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

static void fail(const char *why){perror(why);exit(1);}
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
        if(setsid()<0||ioctl(s,TIOCSCTTY,0))_exit(91);
        errno=0;
        if(setpgid(0,0)!=-1||errno!=EPERM)_exit(92);
        for(int i=0;i<3;i++)if(dup2(s,i)!=i)_exit(93);
        close(s);
        char *const args[]={"sh","-i","-c","/usr/bin/git --version && echo PTY_JOB_GROUP_OK",NULL};
        char *const env[]={"PATH=/usr/bin:/bin","TERM=xterm","SHELL=/bin/sh","HOME=/tmp",NULL};
        execve("/bin/sh",args,env);
        _exit(94);
    }
    close(s);
    char buffer[4096]={0};size_t used=0;
    for(unsigned i=0;i<30;i++){
        struct pollfd pf={.fd=m,.events=POLLIN};
        int n=poll(&pf,1,1000);
        if(n<0)fail("poll");
        if(n&&(pf.revents&POLLIN)){
            ssize_t got=read(m,buffer+used,sizeof(buffer)-1-used);
            if(got<0&&errno!=EIO)fail("read");
            if(got>0){used+=(size_t)got;buffer[used]=0;}
            if(strstr(buffer,"PTY_JOB_GROUP_OK"))break;
        }
        if(n&&(pf.revents&POLLHUP))break;
        if(used>=sizeof(buffer)-1)break;
    }
    close(m);
    int status=0;
    if(waitpid(pid,&status,0)!=pid)fail("waitpid");
    printf("PTY job transcript: %s\n",buffer);
    if(!WIFEXITED(status)||WEXITSTATUS(status)||!strstr(buffer,"git version")||
       !strstr(buffer,"PTY_JOB_GROUP_OK")||strstr(buffer,"can't set tty process group")){
        fprintf(stderr,"PTY job child status %d\n",status);return 2;
    }
    puts("PTY_INTERACTIVE_EXTERNAL_PROGRAM_OK");return 0;
}


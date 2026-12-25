#define _GNU_SOURCE
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
struct child {pid_t pid;int hold;};
static struct child spawn(int group){
    int ready[2],hold[2];
    if(pipe(ready)||pipe(hold))return (struct child){-1,-1};
    char r[24],h[24],g[24];
    snprintf(r,sizeof r,"%d",ready[1]);snprintf(h,sizeof h,"%d",hold[0]);snprintf(g,sizeof g,"%d",group);
    pid_t pid=fork();
    if(pid<0)return (struct child){-1,-1};
    if(!pid){
        close(ready[0]);close(hold[1]);
        execl("/apps/guest-kill-probe.elf","guest-kill-probe.elf","--child",r,h,g,(char *)0);
        _exit(94);
    }
    close(ready[1]);close(hold[0]);
    char b=0;if(read(ready[0],&b,1)!=1||b!='R'){close(ready[0]);close(hold[1]);return (struct child){-1,-1};}
    close(ready[0]);return (struct child){pid,hold[1]};
}
static int reaped_kill(struct child c){
    int st=0;pid_t got=waitpid(c.pid,&st,0);
    if(got!=c.pid||!WIFSIGNALED(st)||WTERMSIG(st)!=SIGKILL){fprintf(stderr,"wait pid=%d got=%d status=%x errno=%d\n",c.pid,got,st,errno);return 1;}
    close(c.hold);
    if(kill(c.pid,0)!=-1||errno!=ESRCH)return 2;
    return 0;
}
int main(int argc,char **argv){
    if(argc==5&&!strcmp(argv[1],"--child")){
        int ready=atoi(argv[2]),hold=atoi(argv[3]),group=atoi(argv[4]);
        if(group&&setpgid(0,0))return 98;
        if(kill(getpid(),0)||kill(getppid(),0))return 97;
        if(write(ready,"R",1)!=1)return 96;
        close(ready);char b;ssize_t got=read(hold,&b,1);
        return got>=0?99:95;
    }
    if(kill(getpid(),0)||kill(INT_MAX,0)!=-1||errno!=ESRCH)return 1;
    if(kill(getpid(),65)!=-1||errno!=EINVAL)return 2;
    struct child ordinary=spawn(0),group=spawn(1),sibling=spawn(0);
    if(ordinary.pid<0||group.pid<0||sibling.pid<0)return 3;
    int st;
    if(kill(ordinary.pid,0)){perror("ordinary signal0");return 4;}
    if(waitpid(ordinary.pid,&st,WNOHANG)!=0){fprintf(stderr,"ordinary prematurely exited status=%x\n",st);return 4;}
    if(kill(ordinary.pid,SIGKILL)||reaped_kill(ordinary))return 4;
    if(kill(-group.pid,0)||kill(-group.pid,SIGKILL)||reaped_kill(group))return 5;
    if(kill(sibling.pid,0)||waitpid(sibling.pid,&st,WNOHANG)!=0||
       kill(sibling.pid,SIGKILL)||reaped_kill(sibling))return 6;
    pid_t self=fork();if(self<0)return 7;
    if(!self){kill(getpid(),SIGKILL);_exit(98);}
    if(kill(self,0)||waitpid(self,&st,0)!=self||!WIFSIGNALED(st)||WTERMSIG(st)!=SIGKILL)return 8;
    puts("GUEST_KILL_SIGNAL0_SIGKILL_GROUP_WAIT_OK");return 0;
}


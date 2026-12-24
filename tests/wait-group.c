#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static void fail(const char *s){perror(s);exit(1);}
int main(void){
    int status=0;
    pid_t pid=fork();
    if(pid<0)fail("fork group");
    if(!pid){if(setpgid(0,0))_exit(99);_exit(7);}
    if(waitpid(-pid,&status,WUNTRACED|WCONTINUED)!=pid||!WIFEXITED(status)||WEXITSTATUS(status)!=7)
        fail("waitpid group");
    pid=fork();
    if(pid<0)fail("fork any");
    if(!pid)_exit(9);
    if(waitpid(-1,&status,WUNTRACED|WCONTINUED)!=pid||!WIFEXITED(status)||WEXITSTATUS(status)!=9)
        fail("waitpid any");
    errno=0;
    if(waitpid(-1,&status,WNOHANG)!=-1||errno!=ECHILD)fail("waitpid ECHILD");
    puts("WAIT4_GROUP_FLAGS_EXIT_STATUS_OK");return 0;
}


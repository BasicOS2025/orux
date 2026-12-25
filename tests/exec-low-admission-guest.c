/* SPDX-License-Identifier: GPL-2.0-only */
/* Tiny static supervisor: spawn a real dynamic ELF and wait for exit. */
#include <stdio.h>
#include <unistd.h>
#include <sys/wait.h>
int main(void){
    setvbuf(stdout,NULL,_IONBF,0);
    pid_t pid=fork();
    if(pid<0){perror("fork");return 1;}
    if(!pid){execl("/usr/bin/exec-low-admission-child","exec-low-admission-child",NULL);perror("exec");_exit(127);}
    int status;
    if(waitpid(pid,&status,0)!=pid||!WIFEXITED(status)||WEXITSTATUS(status)){puts("BASICOS_EXEC_ADMISSION_FAILED");return 2;}
    puts("BASICOS_EXEC_ADMISSION_GUEST_OK");return 0;
}

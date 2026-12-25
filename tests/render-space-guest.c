/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static volatile unsigned private_word=0x76543210u;
static int child(void){
    unsigned char *p=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    if(p==MAP_FAILED)return 20;
    p[0]=0x41;p[4095]=0x7a;
    pid_t c=fork();
    if(c<0)return 21;
    if(!c){if(p[0]!=0x41||p[4095]!=0x7a||private_word!=0x76543210u)_exit(22);
        p[0]=0x55;private_word=0x12345678u;_exit(7);}
    int st;if(waitpid(c,&st,0)!=c||!WIFEXITED(st)||WEXITSTATUS(st)!=7)return 23;
    if(p[0]!=0x41||p[4095]!=0x7a||private_word!=0x76543210u)return 24;
    if(munmap(p,4096))return 25;
    struct timespec ts={.tv_sec=1,.tv_nsec=500000000};
    if(nanosleep(&ts,NULL))return 26;
    char pid[24];snprintf(pid,sizeof(pid),"%d",(int)getpid());
    execl("/usr/bin/render-space-leaf","render-space-leaf","leaf",pid,(char *)NULL);
    return 27;
}
int main(int argc,char **argv){
    if(argc>1&&!strcmp(argv[1],"child"))return child();
    if(argc==3&&!strcmp(argv[1],"leaf")){char pid[24];snprintf(pid,sizeof(pid),"%d",(int)getpid());return strcmp(pid,argv[2])||private_word!=0x76543210u?28:0;}
    enum { CHILDREN=4 };
    unsigned count=argc>1&&!strcmp(argv[1],"single")?1:CHILDREN;
    for(unsigned round=0;round<2;round++){
        pid_t p[CHILDREN];
        for(unsigned i=0;i<count;i++){
            p[i]=fork();if(p[i]<0)return 1;
            if(!p[i]){execl("/usr/bin/render-space-child","render-space-child","child",(char *)NULL);_exit(127);}
        }
        for(unsigned i=0;i<count;i++){
            siginfo_t info={0};
            if(waitid(P_PID,p[i],&info,WEXITED|WNOWAIT)||info.si_pid!=p[i]||info.si_status!=0)return 2;
            int st;if(waitpid(p[i],&st,0)!=p[i]||!WIFEXITED(st)||WEXITSTATUS(st)!=0)return 3;
        }
        int st;errno=0;if(waitpid(-1,&st,WNOHANG)!=-1||errno!=ECHILD)return 4;
    }
    puts("BASICOS_RENDER_SPACE_REUSE_OK");return 0;
}

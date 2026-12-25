#define _GNU_SOURCE
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
static uint64_t ms(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return UINT64_MAX;return (uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000;}
#define FINAL (129u*4096u)
int main(int argc,char **argv){
    if(argc==5&&!strcmp(argv[1],"--child")){
        int fd=atoi(argv[2]),ready=atoi(argv[3]),go=atoi(argv[4]);
        unsigned char *first=mmap(NULL,4096,PROT_READ,MAP_SHARED,fd,0);
        if(first==MAP_FAILED||first[0]!=0x51||write(ready,"R",1)!=1)return 97;
        char b;if(read(go,&b,1)!=1||first[0]!=0x52)return 98;
        unsigned char *full=mmap(NULL,FINAL,PROT_READ,MAP_SHARED,fd,0);
        if(full==MAP_FAILED||full[0]!=0x52||full[4096]!=0||full[FINAL-1]!=0x7c)return 99;
        return 0;
    }
    const char *path="/tmp/mapped-grow-probe";
    int fd=open(path,O_CREAT|O_EXCL|O_RDWR,0600);
    if(fd<0||ftruncate(fd,4096)){perror("create");return 1;}
    unsigned char *first=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(first==MAP_FAILED)return 2;
    first[0]=0x51;
    int ready[2],go[2];if(pipe(ready)||pipe(go))return 3;
    char f[24],r[24],g[24];snprintf(f,sizeof f,"%d",fd);snprintf(r,sizeof r,"%d",ready[1]);snprintf(g,sizeof g,"%d",go[0]);
    pid_t child=fork();if(child<0)return 4;
    if(!child){
        close(ready[0]);close(go[1]);
        execl("/apps/mapped-grow-probe.elf","mapped-grow-probe.elf","--child",f,r,g,(char *)0);
        _exit(94);
    }
    close(ready[1]);close(go[0]);char b;
    if(read(ready[0],&b,1)!=1)return 5;
    uint64_t start=ms();
    for(unsigned i=2;i<=129;i++){if(ftruncate(fd,i*4096)||first[0]!=0x51)return 6;}
    uint64_t elapsed=ms()-start;
    struct stat st;if(fstat(fd,&st)||st.st_size!=FINAL)return 7;
    unsigned char *full=mmap(NULL,FINAL,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(full==MAP_FAILED||full[4096]!=0||full[FINAL-1]!=0)return 8;
    first[0]=0x52;full[FINAL-1]=0x7c;
    if(full[0]!=0x52){fprintf(stderr,"parent alias mismatch=%u\n",full[0]);return 9;}
    if(write(go[1],"G",1)!=1){perror("notify child");return 9;}
    int status;if(waitpid(child,&status,0)!=child||!WIFEXITED(status)||WEXITSTATUS(status)){fprintf(stderr,"child alias status=%x\n",status);return 10;}
    munmap(full,FINAL);munmap(first,4096);close(fd);unlink(path);
    printf("MAPPED_TMPFS_GROW_SHARED_OK 128 extensions elapsed_ms=%llu logical_size=%u\n",(unsigned long long)elapsed,FINAL);
    return 0;
}


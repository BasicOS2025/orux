/* SPDX-License-Identifier: GPL-2.0-only */
/* Real dynamic ELF guest regression: gcc -O2 -Wall -Wextra -Werror -no-pie ... */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
int main(void){
    const size_t page=4096;
    int f=open("/tmp/shared-mremap-probe",O_CREAT|O_RDWR|O_TRUNC,0600);
    if(f<0||ftruncate(f,page))return 1;
    unsigned char *a=mmap(NULL,page,PROT_READ|PROT_WRITE,MAP_SHARED,f,0);
    unsigned char *alias=mmap(NULL,page,PROT_READ|PROT_WRITE,MAP_SHARED,f,0);
    if(a==MAP_FAILED||alias==MAP_FAILED||alias!=a+page)return 2;
    a[0]=0x5a;if(alias[0]!=0x5a)return 3;
    int syncfd[2];if(pipe(syncfd))return 17;
    pid_t child=fork();if(child<0)return 18;
    if(child==0){
        close(syncfd[1]);
        unsigned char signal=0;
        ssize_t got=read(syncfd[0],&signal,1);
        int ok=got==1&&signal==1&&a[0]==0x33&&alias[0]==0x33;
        dprintf(1,"MREMAP child read=%zd errno=%d signal=%u a=%u alias=%u\n",got,errno,signal,a[0],alias[0]);
        _exit(ok?0:19);
    }
    close(syncfd[0]);
    if(ftruncate(f,3*page))return 4;
    errno=0;
    if(mremap(a,page,3*page,0)!=MAP_FAILED||errno!=ENOMEM||a[0]!=0x5a||alias[0]!=0x5a)return 5;
    unsigned char *grown=mremap(a,page,3*page,MREMAP_MAYMOVE);
    if(grown==MAP_FAILED||grown==a||grown[0]!=0x5a||alias[0]!=0x5a)return 6;
    unsigned char v=0;
    errno=0;if(mincore(a,page,&v)==0||errno!=ENOMEM)return 7;
    grown[2*page]=0xa6;
    if(pread(f,&v,1,2*page)!=1||v!=0xa6)return 8;
    alias[0]=0x33;if(grown[0]!=0x33)return 9;
    unsigned char signal=1;int status=0;
    ssize_t wrote=write(syncfd[1],&signal,1);int we=errno;
    int closed=close(syncfd[1]);pid_t waited=waitpid(child,&status,0);
    printf("MREMAP parent write=%zd errno=%d close=%d waited=%d child=%d status=%x\n",wrote,we,closed,waited,child,status);
    if(wrote!=1||closed||waited!=child||!WIFEXITED(status)||WEXITSTATUS(status)!=0)return 20;
    unsigned char *small=mremap(grown,3*page,page,0);
    if(small!=grown||small[0]!=0x33)return 10;
    errno=0;if(mincore(small+page,page,&v)==0||errno!=ENOMEM)return 11;
    if(munmap(small,page)||munmap(alias,page))return 12;
    unsigned char *alone=mmap(NULL,page,PROT_READ|PROT_WRITE,MAP_SHARED,f,0);
    if(alone==MAP_FAILED||alone[0]!=0x33)return 13;
    unsigned char *unchanged=mremap(alone,page,2*page,0);
    if(unchanged!=alone||unchanged[0]!=0x33)return 14;
    unchanged[page]=0x74;
    if(pread(f,&v,1,page)!=1||v!=0x74)return 15;
    if(munmap(unchanged,2*page)||close(f)||unlink("/tmp/shared-mremap-probe"))return 16;
    unsigned char *low=mmap(NULL,page,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    if(low==MAP_FAILED)return 21;
    low[0]=0x91;errno=0;
    if(mremap(low,page,2*page,MREMAP_MAYMOVE)!=MAP_FAILED||errno!=ENOSYS||low[0]!=0x91)return 22;
    if(munmap(low,page))return 23;
    puts("SHARED_TMPFS_MREMAP_MOVE_GROW_SHRINK_OK");
    return 0;
}

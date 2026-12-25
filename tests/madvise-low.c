#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
int main(void){
 const size_t p=4096;
 unsigned char *m=mmap(NULL,p*3,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
 if(m==MAP_FAILED||(uintptr_t)m>=UINT64_C(1)<<32)return 1;
 memset(m,0x5a,p*3);
 if(madvise(m+p,13,MADV_DONTNEED))return 2;
 for(size_t i=0;i<p*3;i++)if(m[i]!=(i>=p&&i<2*p?0:0x5a))return 3;
 if(mprotect(m+p,p,PROT_READ)||madvise(m+p,p,MADV_DONTNEED)||mprotect(m+p,p,PROT_READ|PROT_WRITE))return 4;
 memset(m+p,0x33,p);
 pid_t child=fork();if(child<0)return 5;
 if(!child){if(madvise(m+p,p,MADV_DONTNEED)||m[p]!=0||m[0]!=0x5a)_exit(6);_exit(0);}
 int status;if(waitpid(child,&status,0)!=child||!WIFEXITED(status)||WEXITSTATUS(status)||m[p]!=0x33)return 7;
 if(munmap(m+p,p))return 8;
 errno=0;if(madvise(m,p*3,MADV_DONTNEED)!=-1||errno!=EINVAL||m[0]!=0x5a||m[2*p]!=0x5a)return 9;
 if(madvise(m+2*p,p,MADV_DONTNEED)||m[2*p]!=0)return 10;
 puts("NATIVE_LOW_MADVISE_PRIVATE_COW_OK");return 0;
}

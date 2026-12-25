#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
int main(void){
 int fd=open("/tmp/fadvise-probe",O_CREAT|O_RDWR|O_TRUNC,0600);
 if(fd<0||write(fd,"BasicOS",7)!=7)return 1;
 for(int i=0;i<=5;i++)if(posix_fadvise(fd,0,0,i))return 2;
 if(posix_fadvise(fd,-1,0,POSIX_FADV_NORMAL))return 3;
 if(posix_fadvise(fd,0,-1,POSIX_FADV_NORMAL)!=EINVAL||posix_fadvise(fd,0,0,6)!=EINVAL)return 4;
 int p[2];if(pipe(p))return 5;
 if(posix_fadvise(p[0],0,0,POSIX_FADV_NORMAL)!=ESPIPE)return 6;
 char b[7];if(pread(fd,b,7,0)!=7||b[0]!='B'||b[6]!='S')return 7;
 close(fd);close(p[0]);close(p[1]);unlink("/tmp/fadvise-probe");
 if(posix_fadvise(fd,0,0,POSIX_FADV_NORMAL)!=EBADF)return 8;
 puts("NATIVE_FADVISE_CACHE_HINTS_OK");return 0;
}

/* SPDX-License-Identifier: GPL-2.0-only */
/* Real diagnostic snapshot writer; does not launch or emulate Chrome. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static int copy(const char *from,const char *to){
    int input=open(from,O_RDONLY),output=open(to,O_CREAT|O_TRUNC|O_WRONLY,0600);
    if(input<0||output<0)return 1;
    unsigned char bytes[8192];ssize_t n;
    while((n=read(input,bytes,sizeof bytes))>0){
        ssize_t off=0;
        while(off<n){ssize_t sent=write(output,bytes+off,n-off);if(sent<=0)return 2;off+=sent;}
    }
    if(n<0||close(input)||close(output))return 3;
    unlink(to);
    return 0;
}
int main(int argc,char **argv){
    int small=argc>2&&!strcmp(argv[2],"small");
    mkdir("/tmp/basicos-png-probe",0700);
    if(copy(small?"/apps/png-small.png":"/apps/png-large.png","/tmp/basicos-png-probe/1.png"))return 10;
    if(copy("/apps/png-bad.png","/tmp/basicos-png-probe/2.png"))return 11;
    if(copy(small?"/apps/png-small.png":"/apps/png-large.png","/tmp/basicos-png-probe/3.png"))return 12;
    puts("BASICOS_PNG_WRITER_OK");return 0;
}

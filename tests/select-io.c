/* SPDX-License-Identifier: GPL-2.0-only */
#include <errno.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include <sys/select.h>
#include <sys/socket.h>
int main(void){
 int f[2];if(socketpair(AF_UNIX,SOCK_STREAM,0,f))return 1;
 fd_set rd,wr,ex;struct timespec zero={0},wait={0,30000000};
 FD_ZERO(&rd);FD_SET(f[0],&rd);
 if(pselect(f[0]+1,&rd,0,0,&zero,0)!=0||FD_ISSET(f[0],&rd))return 2;
 if(write(f[1],"x",1)!=1)return 3;
 FD_ZERO(&rd);FD_ZERO(&wr);FD_ZERO(&ex);
 FD_SET(f[0],&rd);FD_SET(f[0],&wr);FD_SET(f[0],&ex);
 if(pselect(f[0]+1,&rd,&wr,&ex,&wait,0)!=2||
    !FD_ISSET(f[0],&rd)||!FD_ISSET(f[0],&wr)||FD_ISSET(f[0],&ex))return 4;
 char c;if(read(f[0],&c,1)!=1||c!='x')return 5;
 FD_ZERO(&rd);FD_SET(f[0],&rd);struct timeval tv={0,30000};
 if(select(f[0]+1,&rd,0,0,&tv)!=0||FD_ISSET(f[0],&rd))return 6;
 close(f[0]);FD_ZERO(&rd);FD_SET(f[0],&rd);errno=0;
 if(pselect(f[0]+1,&rd,0,0,&zero,0)!=-1||errno!=EBADF)return 7;
 close(f[1]);puts("SELECT_PSELECT_MASK_TIMEOUT_EBADF_OK");return 0;
}

/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
int main(void){
 int m=posix_openpt(O_RDWR|O_NOCTTY|O_NONBLOCK);if(m<0){perror("ptmx");return 1;}
 char name[128];if(ptsname_r(m,name,sizeof name)){perror("ptsname");return 2;}
 errno=0;if(open(name,O_RDWR|O_NOCTTY|O_NONBLOCK)!=-1)return 3;
 if(grantpt(m)||unlockpt(m)){perror("unlockpt");return 4;}
 int s=open(name,O_RDWR|O_NOCTTY|O_NONBLOCK);if(s<0){perror("slave");return 5;}
 struct stat st;if(fstat(s,&st)||!S_ISCHR(st.st_mode))return 6;
 struct termios orig,t;if(tcgetattr(s,&orig))return 7;t=orig;cfmakeraw(&t);
 if(tcsetattr(s,TCSANOW,&t))return 8;
 struct winsize w={.ws_row=42,.ws_col=101},r={0};if(ioctl(m,TIOCSWINSZ,&w)||ioctl(s,TIOCGWINSZ,&r)||r.ws_row!=42||r.ws_col!=101)return 9;
 char b[32]={0};struct pollfd pf={.fd=s,.events=POLLIN};
 if(write(m,"hello",5)!=5||poll(&pf,1,0)!=1||read(s,b,5)!=5||memcmp(b,"hello",5))return 10;
 if(write(s,"world",5)!=5||read(m,b,5)!=5||memcmp(b,"world",5))return 11;
 if(tcsetattr(s,TCSANOW,&orig))return 12;
 if(write(m,"abc",3)!=3)return 13;
 pf.revents=0;
 if(poll(&pf,1,0)!=0)return 14;
 if(write(m,"\n",1)!=1||read(s,b,4)!=4||memcmp(b,"abc\n",4))return 15;
 if(read(m,b,5)!=5||memcmp(b,"abc\r\n",5))return 16;
 close(s);close(m);puts("PTY_CORE_RAW_CANONICAL_WINSIZE_OK");return 0;
}

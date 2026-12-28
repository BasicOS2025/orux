/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>
#ifndef CASE
#define CASE 0
#endif
enum {P=4096,N=768,PORT=38193};
static unsigned char *region(void){
 void *p=mmap(NULL,64u<<20,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
 return p==MAP_FAILED||(uintptr_t)p<UINT64_C(0x100000000)?NULL:p;
}
static void copy(void *to,const void *from,size_t n){volatile unsigned char *a=to;const volatile unsigned char *b=from;for(size_t i=0;i<n;i++)a[i]=b[i];}
static int equal(const void *p){const volatile unsigned char *b=p;for(size_t i=0;i<N;i++)if(b[i]!=(unsigned char)(i*17+31))return 0;return 1;}
static void fill(void *p){volatile unsigned char *b=p;for(size_t i=0;i<N;i++)b[i]=(unsigned char)(i*17+31);}
int main(void){
 setvbuf(stdout,NULL,_IONBF,0);
 unsigned char *a=region(),*b=region();
 if(!a||!b||mprotect(a,P,PROT_READ|PROT_WRITE)||mprotect(b,P,PROT_READ|PROT_WRITE)||
 mprotect(a+P,P,PROT_READ|PROT_WRITE)||mprotect(b+P,P,PROT_READ|PROT_WRITE))return 10;
 unsigned char *data=a+P-17;fill(data);
 if(CASE==1||CASE==3||CASE==5||CASE==7||CASE==8||CASE==11||CASE==12){volatile unsigned char *q=data;for(size_t i=0;i<N;i++)q[i]=0xa5;}
 struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(PORT),.sin_addr.s_addr=htonl(0x0a000202)};
 int fd=socket(AF_INET,CASE>=10?SOCK_DGRAM:SOCK_STREAM,0);if(fd<0)return 11;
 if(CASE>=10){
  unsigned char *meta=b+P-7;ssize_t rc=-1;int ok=0;
  copy(meta,&addr,sizeof addr);
  if(CASE==10){errno=0;rc=sendto(fd,data,N,0,(struct sockaddr*)meta,sizeof addr);ok=rc==N;}
  else{
   if(sendto(fd,"R",1,0,(struct sockaddr*)&addr,sizeof addr)!=1)return 15;
   unsigned char *c=region();if(!c||mprotect(c,P,PROT_READ|PROT_WRITE)||mprotect(c+P,P,PROT_READ|PROT_WRITE))return 16;
   socklen_t ln=sizeof addr;copy(c+P-2,&ln,sizeof ln);
   if(CASE==12){
    if(mprotect(a+P,P,PROT_NONE))return 13;
    errno=0;rc=recvfrom(fd,data,N,0,(struct sockaddr*)meta,(socklen_t*)(c+P-2));
    int fault=rc==-1&&errno==EFAULT;for(unsigned i=0;i<17;i++)if(((volatile unsigned char*)data)[i]!=0xa5)fault=0;
    printf("INET_SPAN_UDP_PROTECT rc=%zd errno=%d pass=%d\n",rc,errno,fault);
    if(!fault||mprotect(a+P,P,PROT_READ|PROT_WRITE))return 14;
   }
   errno=0;rc=recvfrom(fd,data,N,0,(struct sockaddr*)meta,(socklen_t*)(c+P-2));
   struct sockaddr_in peer;copy(&peer,meta,sizeof peer);copy(&ln,c+P-2,sizeof ln);
   ok=rc==N&&equal(data)&&ln==sizeof peer&&peer.sin_family==AF_INET&&peer.sin_port==htons(PORT)&&peer.sin_addr.s_addr==htonl(0x0a000202);
  }
  printf("INET_SPAN_CASE_%d rc=%zd errno=%d pass=%d\n",CASE,rc,errno,ok);close(fd);return ok?0:20;
 }
 if(CASE==9){copy(b+P-7,&addr,sizeof addr);errno=0;int rc=connect(fd,(struct sockaddr *)(b+P-7),sizeof addr);printf("INET_SPAN_CONNECT rc=%d errno=%d pass=%d\n",rc,errno,rc==0);close(fd);return rc==0?0:20;}
 if(connect(fd,(struct sockaddr*)&addr,sizeof addr))return 12;
 struct iovec v={.iov_base=data,.iov_len=N};
 struct msghdr m={.msg_iov=&v,.msg_iovlen=1};
 unsigned char *meta=b+P-7;
 ssize_t rc=-1;int ok=0;errno=0;
 switch(CASE){
 case 0: rc=write(fd,data,N);ok=rc==N;break;
 case 1: rc=read(fd,data,N);ok=rc==N&&equal(data);break;
 case 2:copy(meta,&m,sizeof m);rc=sendmsg(fd,(struct msghdr*)meta,0);ok=rc==N;break;
 case 3:copy(meta,&m,sizeof m);rc=recvmsg(fd,(struct msghdr*)meta,0);ok=rc==N&&equal(data);break;
 case 4:copy(meta,&v,sizeof v);rc=writev(fd,(struct iovec*)meta,1);ok=rc==N;break;
 case 5:copy(meta,&v,sizeof v);rc=readv(fd,(struct iovec*)meta,1);ok=rc==N&&equal(data);break;
 case 6:rc=send(fd,data,N,0);ok=rc==N;break;
 case 7:rc=recv(fd,data,N,MSG_PEEK);ok=rc==N&&equal(data);if(ok){rc=recv(fd,data,N,0);ok=rc==N&&equal(data);}break;
 case 8:if(mprotect(a+P,P,PROT_NONE))return 13;rc=recv(fd,data,N,0);{
   int fault=rc==-1&&errno==EFAULT;for(unsigned k=0;k<17;k++)if(((volatile unsigned char*)data)[k]!=0xa5)fault=0;printf("INET_SPAN_PROTECT rc=%zd errno=%d pass=%d\n",rc,errno,fault);
   if(mprotect(a+P,P,PROT_READ|PROT_WRITE))return 14;
   errno=0;rc=recv(fd,data,N,0);ok=fault&&rc==N&&equal(data);
 }break;
 }
 printf("INET_SPAN_CASE_%d rc=%zd errno=%d pass=%d\n",CASE,rc,errno,ok);close(fd);return ok?0:20;
}

/* SPDX-License-Identifier: GPL-2.0-only */
/* Real Linux-ABI local IPC timeout/replay regression in a disposable guest. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
static void check(int ok,const char *stage){if(!ok){fprintf(stderr,"UNIX_TIMEOUT_FAIL %s errno=%d\n",stage,errno);exit(1);}}
static uint64_t ms(void){struct timespec ts;check(!clock_gettime(CLOCK_MONOTONIC,&ts),"clock");return (uint64_t)ts.tv_sec*1000+ts.tv_nsec/1000000;}
static void set_timeout(int fd,int option,long usec){struct timeval tv={0,usec},read={0};socklen_t n=sizeof read;
    check(!setsockopt(fd,SOL_SOCKET,option,&tv,sizeof tv),"set timeout");
    check(!getsockopt(fd,SOL_SOCKET,option,&read,&n)&&n==sizeof read&&read.tv_sec==0&&read.tv_usec==usec,"get timeout");}
static ssize_t msg(int fd,bool writing,void *data,size_t n,int flags){struct iovec v={data,n};struct msghdr h={.msg_iov=&v,.msg_iovlen=1};
    return writing?sendmsg(fd,&h,flags):recvmsg(fd,&h,flags);}
static void *delayed_message(void *arg){int fd=*(int *)arg;char b=0;if(msg(fd,false,&b,1,0)!=1||b!='S')return (void *)90;
    usleep(150000);b='Q';return msg(fd,true,&b,1,0)==1?NULL:(void *)91;}
static void *delayed_connect(void *arg){const struct sockaddr_un *address=arg;usleep(150000);int fd=socket(AF_UNIX,SOCK_STREAM,0);char b='A';
    if(fd<0||connect(fd,(const struct sockaddr *)address,sizeof *address)||msg(fd,true,&b,1,0)!=1)return (void *)92;
    close(fd);return NULL;}
int main(void){
    int p[2];check(!socketpair(AF_UNIX,SOCK_STREAM,0,p),"socketpair");
    set_timeout(p[0],SO_RCVTIMEO,180000);
    struct timeval bad={0,1000000};errno=0;check(setsockopt(p[0],SOL_SOCKET,SO_RCVTIMEO,&bad,sizeof bad)==-1&&errno==EINVAL,"invalid usec");
    bad=(struct timeval){-1,0};errno=0;check(setsockopt(p[0],SOL_SOCKET,SO_RCVTIMEO,&bad,sizeof bad)==-1&&errno==EINVAL,"invalid seconds");
    errno=0;check(setsockopt(p[0],SOL_SOCKET,SO_RCVTIMEO,&bad,4)==-1&&errno==EINVAL,"short timeout");
    char a=0;uint64_t t=ms();errno=0;
    check(msg(p[0],false,&a,1,MSG_DONTWAIT)==-1&&errno==EAGAIN&&ms()-t<180,"nonblocking recvmsg");
    t=ms();errno=0;check(msg(p[0],false,&a,1,0)==-1&&errno==EAGAIN,"blocking recvmsg timeout");
    uint64_t elapsed=ms()-t;check(elapsed>=160&&elapsed<3000,"recv timeout deadline");
    printf("UNIX_RECVMSG_TIMEOUT_MS %llu\n",(unsigned long long)elapsed);
    t=ms();errno=0;check(read(p[0],&a,1)==-1&&errno==EAGAIN,"blocking read timeout");
    elapsed=ms()-t;check(elapsed>=160&&elapsed<3000,"read deadline");
    set_timeout(p[0],SO_SNDTIMEO,180000);static unsigned char payload[16384];memset(payload,0xa5,sizeof payload);
    check(msg(p[0],true,payload,sizeof payload,0)==sizeof payload,"fill local queue");
    t=ms();errno=0;check(msg(p[0],true,&a,1,MSG_DONTWAIT)==-1&&errno==EAGAIN&&ms()-t<180,"nonblocking sendmsg");
    t=ms();errno=0;check(msg(p[0],true,&a,1,0)==-1&&errno==EAGAIN,"blocking sendmsg timeout");
    elapsed=ms()-t;check(elapsed>=160&&elapsed<3000,"send timeout deadline");printf("UNIX_SENDMSG_TIMEOUT_MS %llu\n",(unsigned long long)elapsed);
    struct iovec small={&a,1};t=ms();errno=0;check(writev(p[0],&small,1)==-1&&errno==EAGAIN,"blocking writev timeout");
    elapsed=ms()-t;check(elapsed>=160&&elapsed<3000,"writev deadline");
    check(msg(p[1],false,payload,sizeof payload,0)==sizeof payload&&payload[0]==0xa5&&payload[sizeof payload-1]==0xa5,"queued payload");
    int clone=dup(p[0]);check(clone>=0,"dup timeout socket");struct timeval tv={0};socklen_t n=sizeof tv;
    check(!getsockopt(clone,SOL_SOCKET,SO_RCVTIMEO,&tv,&n)&&tv.tv_usec==180000,"shared timeout state");close(clone);
    set_timeout(p[0],SO_RCVTIMEO,0);set_timeout(p[0],SO_SNDTIMEO,0);
    pthread_t worker;void *result=NULL;check(!pthread_create(&worker,NULL,delayed_message,&p[1]),"create delayed thread");
    t=ms();char start='S';check(msg(p[0],true,&start,1,0)==1,"start delayed peer");
    check(msg(p[0],false,&a,1,0)==1&&a=='Q',"blocking recvmsg delayed peer");
    check(ms()-t>=100,"actual wait for peer");check(!pthread_join(worker,&result)&&!result,"message thread exit");
    close(p[1]);check(msg(p[0],false,&a,1,0)==0,"real peer EOF");close(p[0]);
    int server=socket(AF_UNIX,SOCK_STREAM,0);check(server>=0,"listen socket");
    struct sockaddr_un address={.sun_family=AF_UNIX};strcpy(address.sun_path,"/tmp/basicos-unix-timeout-test");
    check(!bind(server,(struct sockaddr *)&address,sizeof address)&&!listen(server,2),"bind listen");
    set_timeout(server,SO_RCVTIMEO,180000);t=ms();errno=0;
    check(accept(server,NULL,NULL)==-1&&errno==EAGAIN,"blocking accept timeout");
    elapsed=ms()-t;check(elapsed>=160&&elapsed<3000,"accept deadline");printf("UNIX_ACCEPT_TIMEOUT_MS %llu\n",(unsigned long long)elapsed);
    check(!fcntl(server,F_SETFL,O_NONBLOCK),"listener nonblock");t=ms();errno=0;
    check(accept(server,NULL,NULL)==-1&&errno==EAGAIN&&ms()-t<180,"nonblock accept");
    check(!fcntl(server,F_SETFL,0),"listener back to blocking");set_timeout(server,SO_RCVTIMEO,700000);
    check(!pthread_create(&worker,NULL,delayed_connect,&address),"accept delayed thread");
    int accepted=accept4(server,NULL,NULL,SOCK_NONBLOCK);check(accepted>=0,"blocking accept delayed client");
    tv=(struct timeval){0};n=sizeof tv;check(!getsockopt(accepted,SOL_SOCKET,SO_RCVTIMEO,&tv,&n)&&tv.tv_usec==700000,"accepted inherits timeout");
    check(fcntl(accepted,F_GETFL)&O_NONBLOCK,"accepted nonblocking flag");
    struct timespec pause={0,1000000};for(int i=0;i<100;i++){ssize_t got=msg(accepted,false,&a,1,0);if(got==1)break;if(got<0&&errno==EAGAIN)nanosleep(&pause,NULL);else check(false,"accepted read");}
    check(a=='A',"accepted delayed payload");check(!pthread_join(worker,&result)&&!result,"accept thread exit");
    close(accepted);close(server);
    check(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,p),"seqpacket pair");set_timeout(p[0],SO_RCVTIMEO,180000);
    t=ms();errno=0;check(msg(p[0],false,&a,1,0)==-1&&errno==EAGAIN&&ms()-t>=160,"seqpacket timeout");
    a='P';check(msg(p[1],true,&a,1,0)==1,"seqpacket send");a=0;
    check(msg(p[0],false,&a,1,0)==1&&a=='P',"seqpacket data");close(p[0]);close(p[1]);
    puts("BASICOS_UNIX_MESSAGE_TIMEOUT_OK");return 0;
}

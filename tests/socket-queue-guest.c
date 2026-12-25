/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <sys/inotify.h>
#include <stdio.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

enum { PAIRS=40, QUEUE=16384 };
static unsigned char payload[QUEUE],received[QUEUE];
static int check_pair(int a,int b,unsigned k,int packet){
    size_t bytes=packet?QUEUE-4:QUEUE;
    for(size_t i=0;i<bytes;i++)payload[i]=(unsigned char)(i*31+k);
    if(write(a,payload,bytes)!=(ssize_t)bytes)return 1;
    errno=0;if(write(a,"!",1)!=-1||errno!=EAGAIN)return 2;
    if(read(b,received,bytes)!=(ssize_t)bytes||memcmp(payload,received,bytes))return 3;
    errno=0;if(read(b,received,1)!=-1||errno!=EAGAIN)return 4;
    return 0;
}
static int pair_create(int *p,unsigned i){
    return i%3==0?pipe2(p,O_NONBLOCK|O_CLOEXEC):
      socketpair(AF_UNIX,(i%3==1?SOCK_STREAM:SOCK_SEQPACKET)|SOCK_NONBLOCK|SOCK_CLOEXEC,0,p);
}
static int rights_check(void){
    int s[2],p[2];
    if(socketpair(AF_UNIX,SOCK_STREAM,0,s)||pipe(p))return 1;
    unsigned char control[CMSG_SPACE(sizeof(int))]={0},buf='R',reply=0;
    struct iovec io={&buf,1};
    struct msghdr msg={.msg_iov=&io,.msg_iovlen=1,.msg_control=control,.msg_controllen=sizeof control};
    struct cmsghdr *c=CMSG_FIRSTHDR(&msg);
    c->cmsg_level=SOL_SOCKET;c->cmsg_type=SCM_RIGHTS;c->cmsg_len=CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(c),&p[0],sizeof(int));
    if(sendmsg(s[0],&msg,0)!=1)return 2;
    close(p[0]);memset(control,0,sizeof control);io.iov_base=&reply;
    if(recvmsg(s[1],&msg,0)!=1||reply!='R')return 3;
    c=CMSG_FIRSTHDR(&msg);int fd=-1;
    if(!c||c->cmsg_level!=SOL_SOCKET||c->cmsg_type!=SCM_RIGHTS)return 4;
    memcpy(&fd,CMSG_DATA(c),sizeof fd);
    if(write(p[1],"V",1)!=1||read(fd,&reply,1)!=1||reply!='V')return 5;
    close(fd);close(p[1]);close(s[0]);close(s[1]);return 0;
}
static int notify_check(void){
    const char *path="/tmp/basicos-socket-queue-notify";
    unlink(path);
    int watch=inotify_init1(IN_NONBLOCK|IN_CLOEXEC);if(watch<0)return 1;
    if(inotify_add_watch(watch,"/tmp",IN_CREATE)<0)return 2;
    int fd=open(path,O_CREAT|O_WRONLY|O_EXCL,0600);if(fd<0)return 3;
    close(fd);
    unsigned char buffer[256];ssize_t n=read(watch,buffer,sizeof buffer);
    if(n<(ssize_t)sizeof(struct inotify_event))return 4;
    struct inotify_event *event=(struct inotify_event *)buffer;
    if(!(event->mask&IN_CREATE)||!event->len||strcmp(event->name,"basicos-socket-queue-notify"))return 5;
    close(watch);unlink(path);return 0;
}
static int netlink_check(void){
    int fd=socket(AF_NETLINK,SOCK_RAW|SOCK_CLOEXEC,NETLINK_ROUTE);if(fd<0)return 1;
    struct {struct nlmsghdr hdr; struct ifinfomsg info;} msg={0};
    msg.hdr.nlmsg_len=sizeof msg;msg.hdr.nlmsg_type=RTM_GETLINK;
    msg.hdr.nlmsg_flags=NLM_F_REQUEST|NLM_F_DUMP;msg.hdr.nlmsg_seq=123;
    msg.info.ifi_family=AF_UNSPEC;
    if(send(fd,&msg,sizeof msg,0)!=(ssize_t)sizeof msg)return 2;
    unsigned char buffer[4096];ssize_t n=recv(fd,buffer,sizeof buffer,0);
    if(n<(ssize_t)sizeof(struct nlmsghdr))return 3;
    struct nlmsghdr *hdr=(struct nlmsghdr *)buffer;
    if((hdr->nlmsg_type!=RTM_NEWLINK&&hdr->nlmsg_type!=NLMSG_DONE)||hdr->nlmsg_seq!=123)return 4;
    close(fd);return 0;
}
static int fallback_check(void){
    int fd[32],pair[2]={-99,-99};
    for(unsigned i=0;i<31;i++)if((fd[i]=eventfd(i,EFD_NONBLOCK))<0)return 51;
    errno=0;
    if(socketpair(AF_UNIX,SOCK_STREAM,0,pair)!=-1||errno!=ENOMEM||pair[0]!=-99||pair[1]!=-99)return 52;
    if((fd[31]=eventfd(31,EFD_NONBLOCK))<0)return 53;
    errno=0;if(eventfd(0,EFD_NONBLOCK)!=-1||errno!=ENOMEM)return 54;
    close(fd[30]);close(fd[31]);
    if(socketpair(AF_UNIX,SOCK_STREAM,0,pair)||write(pair[0],"Z",1)!=1)return 55;
    unsigned char byte=0;if(read(pair[1],&byte,1)!=1||byte!='Z')return 56;
    close(pair[0]);close(pair[1]);
    for(unsigned i=0;i<30;i++)close(fd[i]);
    puts("BASICOS_SOCKET_QUEUE_FALLBACK_ROLLBACK_OK");return 0;
}
int main(int argc,char **argv){
    if(argc>1&&!strcmp(argv[1],"fallback"))return fallback_check();
    unsigned count=argc>1?8:PAIRS;
    int pairs[PAIRS][2];
    for(unsigned round=0;round<3;round++){
        for(unsigned i=0;i<count;i++)if(pair_create(pairs[i],i))return 10;
        for(unsigned i=0;i<count;i++){
            int a=pairs[i][i%3==0],b=pairs[i][i%3!=0];
            int r=check_pair(a,b,round*count+i,i%3==2);if(r)return 20+r;
        }
        int alias=dup(pairs[1][0]);if(alias<0)return 30;
        close(pairs[1][0]);pairs[1][0]=alias;
        pid_t child=fork();if(child<0)return 31;
        if(!child)_exit(write(alias,"F",1)==1?0:32);
        int status;if(waitpid(child,&status,0)!=child||!WIFEXITED(status)||WEXITSTATUS(status))return 33;
        unsigned char ch;if(read(pairs[1][1],&ch,1)!=1||ch!='F')return 34;
        for(unsigned i=0;i<count;i++){close(pairs[i][0]);close(pairs[i][1]);}
    }
    if(rights_check())return 40;
    int e=eventfd(1,EFD_NONBLOCK);uint64_t val=0;
    if(e<0||read(e,&val,8)!=8||val!=1)return 41;
    close(e);
    if(notify_check())return 43;
    if(netlink_check())return 44;
    /* Leave a real pair and pipe open to check root-exit cleanup. */
    if(socketpair(AF_UNIX,SOCK_STREAM,0,pairs[0])||pipe(pairs[1]))return 42;
    puts("BASICOS_SOCKET_QUEUE_REUSE_OK");return 0;
}

#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

static int open_client(const char *address, int mode) {
  struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(38199)};
  inet_pton(AF_INET,address,&a.sin_addr);
  int fd=socket(AF_INET,SOCK_STREAM,0);
  if(fd<0||connect(fd,(void*)&a,sizeof a))return -1;
  unsigned char c=mode,b=0;
  if(send(fd,&c,1,0)!=1||recv(fd,&b,1,0)!=1||b!=(c^0x55))return -1;
  return fd;
}
static int geterr(int fd) {
  int e=-1; socklen_t n=sizeof e;
  return getsockopt(fd,SOL_SOCKET,SO_ERROR,&e,&n)?-errno:e;
}
static unsigned sample(int fd, int ep, const char *mode, const char *phase) {
  struct pollfd p={.fd=fd,.events=POLLIN|POLLOUT};
  struct epoll_event e={0};
  int pr=poll(&p,1,0),er=epoll_wait(ep,&e,1,0);
  struct sockaddr_in peer; socklen_t n=sizeof peer;
  int peer_rc=getpeername(fd,(void*)&peer,&n);
  printf("STREAM %s %s poll=%d mask=%x epoll=%d mask=%x peer=%d errno=%d\n",mode,phase,pr,p.revents,er,e.events,peer_rc,peer_rc<0?errno:0);
  unsigned expected=mode[0]=='n'?5:phase[0]=='b'?0x1d:0x15;
  return pr!=1||er!=1||(unsigned)p.revents!=expected||e.events!=expected|| (mode[0]=='n'?peer_rc!=0:peer_rc!=-1||errno!=ENOTCONN);
}
int main(int argc,char **argv) {
  const char *addr=argc>1?argv[1]:"10.0.2.2";
  unsigned mismatch=0;
  for(int mode=1;mode<=2;mode++){
    const char *name=mode==1?"normal":"abort";
    int fd=open_client(addr,mode);
    if(fd<0){printf("STREAM FAIL connect mode=%d errno=%d\n",mode,errno);return 2;}
    int ep=epoll_create1(0);
    struct epoll_event e={.events=EPOLLIN|EPOLLOUT,.data.u32=1};
    if(ep<0||epoll_ctl(ep,EPOLL_CTL_ADD,fd,&e))return 3;
    struct pollfd p={.fd=fd,.events=POLLIN};
    if(poll(&p,1,12000)!=1){printf("STREAM FAIL close wait %s\n",name);return 4;}
    mismatch|=sample(fd,ep,name,"before");
    int err1=geterr(fd),err2=geterr(fd);
    mismatch|=sample(fd,ep,name,"after");
    unsigned char b=0;
    int rr=recv(fd,&b,1,MSG_DONTWAIT),re=rr<0?errno:0;
    printf("STREAM %s errors=%d,%d recv=%d errno=%d\n",name,err1,err2,rr,re);
    mismatch|=err1!=(mode==1?0:ECONNRESET)||err2!=0||rr!=0;
    if(mode==2){int sr=send(fd,&b,1,MSG_NOSIGNAL);printf("STREAM abort after send=%d errno=%d\n",sr,sr<0?errno:0);mismatch|=sr!=-1||errno!=EPIPE;}
    close(ep);close(fd);
  }
  for(int mode=4;mode<=5;mode++){
    int fd=open_client(addr,mode);
    if(fd<0)return 7;
    struct pollfd p={.fd=fd,.events=POLLIN};
    /* Wait for the peer's terminal event without consuming SO_ERROR. */
    for(int i=0;i<150;i++){
      if(poll(&p,1,100)<0)return 8;
      if(p.revents&(POLLERR|POLLHUP))break;
      usleep(100000);
    }
    unsigned char b[4]={0};
    if(mode==5){
      int r=recv(fd,b,3,MSG_DONTWAIT);
      printf("STREAM buffered bytes=%d value=%02x%02x%02x\n",r,b[0],b[1],b[2]);
      mismatch|=r!=3||b[0]!=0x41||b[1]!=0x42||b[2]!=0x43;
    }
    int rr=recv(fd,b,1,MSG_DONTWAIT),re=rr<0?errno:0;
    int err=geterr(fd),end=recv(fd,b,1,MSG_DONTWAIT);
    printf("STREAM read-first mode=%d recv=%d errno=%d so_error=%d end=%d\n",mode,rr,re,err,end);
    mismatch|=rr!=-1||re!=ECONNRESET||err!=0||end!=0;
    close(fd);
  }
  int fd=open_client(addr,3);
  if(fd<0)return 5;
  close(fd);puts(mismatch?"STREAM MISMATCH":"STREAM OK");return mismatch?6:0;
}

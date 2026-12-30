/* Ordinary application-facing connect refusal and subsequent success checks. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <unistd.h>
static int fail(const char *step,int result) {
    printf("REFUSAL_FAIL step=%s result=%d errno=%d\n",step,result,errno);return 1;
}
int main(int argc,char **argv) {
    struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(38198)};
    if(inet_pton(AF_INET,argc>1?argv[1]:"10.0.2.2",&a.sin_addr)!=1)return 2;
    int fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    if(fd<0)return fail("socket",fd);
    struct sockaddr_in peer;socklen_t len=sizeof peer;
    if(getpeername(fd,(void*)&peer,&len)!=-1||errno!=ENOTCONN)return fail("peer_before",-1);
    int e=-1;len=sizeof e;if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&e,&len)||e)return fail("initial_error",e);
    int rc=connect(fd,(void*)&a,sizeof a);
    if(rc!=-1||(errno!=EINPROGRESS&&errno!=ECONNREFUSED))return fail("connect",rc);
    int ep=epoll_create1(EPOLL_CLOEXEC);
    struct epoll_event ev={.events=EPOLLOUT|EPOLLIN,.data.u32=1};
    if(ep<0||epoll_ctl(ep,EPOLL_CTL_ADD,fd,&ev))return fail("epoll_add",-1);
    if(epoll_wait(ep,&ev,1,10000)!=1)return fail("epoll_wait",-1);
    unsigned before=ev.events;
    printf("REFUSAL_EVENT mask=0x%x\n",before);
    len=sizeof e;if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&e,&len)||e!=ECONNREFUSED)return fail("refusal_error",e);
    len=sizeof e;if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&e,&len)||e)return fail("error_consumed",e);
    len=sizeof peer;if(getpeername(fd,(void*)&peer,&len)!=-1||errno!=ENOTCONN)return fail("peer_after",-1);
    struct pollfd q={.fd=fd,.events=POLLIN|POLLOUT};
    if(poll(&q,1,0)!=1)return fail("poll_after",-1);
    printf("REFUSAL_AFTER_POLL mask=0x%x\n",q.revents);
    if(epoll_wait(ep,&ev,1,0)!=1)return fail("epoll_after",-1);
    printf("REFUSAL_AFTER_EPOLL mask=0x%x\n",ev.events);
    int mismatch=(before!=(EPOLLIN|EPOLLOUT|EPOLLERR|EPOLLHUP))||(q.revents!=(POLLIN|POLLOUT|POLLHUP))||(ev.events!=(EPOLLIN|EPOLLOUT|EPOLLHUP));
    q.events=POLLOUT;if(poll(&q,1,0)!=1)return fail("unrequested_hup",-1);
    printf("REFUSAL_UNREQUESTED_POLL mask=0x%x\n",q.revents);
    mismatch|=q.revents!=(POLLOUT|POLLHUP);
    ev=(struct epoll_event){.events=EPOLLOUT,.data.u32=1};
    if(epoll_ctl(ep,EPOLL_CTL_MOD,fd,&ev)||epoll_wait(ep,&ev,1,0)!=1)return fail("unrequested_epoll",-1);
    printf("REFUSAL_UNREQUESTED_EPOLL mask=0x%x\n",ev.events);
    mismatch|=ev.events!=(EPOLLOUT|EPOLLHUP);
    fd_set rd,wr;FD_ZERO(&rd);FD_ZERO(&wr);FD_SET(fd,&rd);FD_SET(fd,&wr);
    struct timeval tv={0};int selected=select(fd+1,&rd,&wr,0,&tv);
    printf("REFUSAL_SELECT count=%d read=%d write=%d\n",selected,FD_ISSET(fd,&rd)!=0,FD_ISSET(fd,&wr)!=0);
    mismatch|=selected!=2||!FD_ISSET(fd,&rd)||!FD_ISSET(fd,&wr);
    close(ep);close(fd);
    a.sin_port=htons(38199);
    fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK,0);
    if(fd<0)return fail("new_socket",fd);
    rc=connect(fd,(void*)&a,sizeof a);if(rc&&errno!=EINPROGRESS)return fail("new_connect",rc);
    struct pollfd p={.fd=fd,.events=POLLOUT};
    if(poll(&p,1,10000)!=1)return fail("new_ready",-1);
    len=sizeof e;if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&e,&len)||e)return fail("new_error",e);
    char b=13,reply=0;
    if(send(fd,&b,1,0)!=1)return fail("new_send",-1);
    p.events=POLLIN;
    if(poll(&p,1,10000)!=1)return fail("new_receive_ready",-1);
    if(recv(fd,&reply,1,0)!=1||reply!=(13^0x55))return fail("new_receive",reply);
    close(fd);puts(mismatch?"REFUSAL_FLAGS_MISMATCH":"REFUSAL_OK");return mismatch?3:0;
}

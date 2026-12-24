/* SPDX-License-Identifier: GPL-2.0-only */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>

static int config(const char *path,char *out,size_t cap){
 int fd=open(path,O_RDONLY);
 if(fd<0){printf("CONFIG_OPEN_FAIL %s errno=%d\n",path,errno);return -1;}
 ssize_t n=read(fd,out,cap-1);int saved=errno;close(fd);
 if(n<0){printf("CONFIG_READ_FAIL %s errno=%d\n",path,saved);return -1;}
 out[n]=0;printf("CONFIG %s bytes=%zd [%s]\n",path,n,out);return (int)n;
}
int main(void){
 char resolv[256],other[256],server[64]={0};
 int n=config("/etc/resolv.conf",resolv,sizeof resolv);
 config("/etc/nsswitch.conf",other,sizeof other);
 config("/etc/hosts",other,sizeof other);
 if(n>0){
  char *s=strstr(resolv,"nameserver ");
  if(s){s+=11;unsigned i=0;while(*s&&*s!='\n'&&*s!=' '&&i+1<sizeof server)server[i++]=*s++;server[i]=0;}
 }
 struct addrinfo hints={0},*res=NULL;hints.ai_family=AF_INET;hints.ai_socktype=SOCK_STREAM;
 int rc=getaddrinfo("example.com","443",&hints,&res);
 printf("GETADDRINFO rc=%d errno=%d %s\n",rc,errno,gai_strerror(rc));
 if(!rc&&res){char ip[INET_ADDRSTRLEN]={0};struct sockaddr_in *sa=(struct sockaddr_in *)res->ai_addr;
  inet_ntop(AF_INET,&sa->sin_addr,ip,sizeof ip);printf("GETADDRINFO_IPV4 %s\n",ip);}
 int resolved=!rc&&res;
 if(res)freeaddrinfo(res);
 if(!*server){puts("DNS_NO_CONFIGURED_RESOLVER");return 2;}
 struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(53)};
 if(inet_pton(AF_INET,server,&addr.sin_addr)!=1){puts("DNS_INVALID_RESOLVER");return 3;}
 int fd=socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,IPPROTO_UDP);
 printf("DNS_SOCKET=%d errno=%d\n",fd,errno);if(fd<0)return 4;
 int enabled=1,actual=0;socklen_t len=sizeof actual;
 if(setsockopt(fd,IPPROTO_IP,IP_RECVERR,&enabled,sizeof enabled)||
    getsockopt(fd,IPPROTO_IP,IP_RECVERR,&actual,&len)||actual!=1||len!=sizeof actual){
    puts("IP_RECVERR_OPTION_FAIL");close(fd);return 7;
 }
 enabled=0;
 if(setsockopt(fd,IPPROTO_IP,IP_RECVERR,&enabled,sizeof enabled)||
    getsockopt(fd,IPPROTO_IP,IP_RECVERR,&actual,&len)||actual!=0){
    puts("IP_RECVERR_CLEAR_FAIL");close(fd);return 8;
 }
 enabled=1;if(setsockopt(fd,IPPROTO_IP,IP_RECVERR,&enabled,sizeof enabled)){close(fd);return 9;}
 puts("IP_RECVERR_OPTION_OK");

 unsigned char q[]={0x42,0x42,1,0,0,1,0,0,0,0,0,0,7,'e','x','a','m','p','l','e',3,'c','o','m',0,0,1,0,1};
 rc=connect(fd,(struct sockaddr *)&addr,sizeof addr);printf("DNS_CONNECT=%d errno=%d\n",rc,errno);if(rc){close(fd);return 5;}
 ssize_t sent=send(fd,q,sizeof q,0);printf("DNS_SEND=%zd errno=%d\n",sent,errno);
 struct pollfd p={.fd=fd,.events=POLLIN};rc=poll(&p,1,4000);printf("DNS_POLL=%d events=%d errno=%d\n",rc,p.revents,errno);
 unsigned char reply[512];struct iovec iov={.iov_base=reply,.iov_len=sizeof reply};
 struct msghdr err={.msg_iov=&iov,.msg_iovlen=1};
 errno=0;
 if(recvmsg(fd,&err,MSG_ERRQUEUE|MSG_DONTWAIT)!=-1||errno!=EAGAIN){
    puts("ERRQUEUE_ISOLATION_FAIL");close(fd);return 10;
 }
 puts("ERRQUEUE_EMPTY_ISOLATED_OK");
 ssize_t got=rc>0?recv(fd,reply,sizeof reply,0):-1;printf("DNS_RECV=%zd errno=%d\n",got,errno);
 close(fd);
 if(got>=12&&reply[0]==0x42&&reply[1]==0x42&&(reply[2]&0x80)&&!(reply[3]&15)&&(reply[6]||reply[7])){puts("DNS_PACKET_RX_OK");return resolved?0:11;}
 return 6;
}

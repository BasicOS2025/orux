/* SPDX-License-Identifier: GPL-2.0-only */
/* Valid Linux virtual syscall buffers may span independently backed pages. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/eventfd.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>
enum { N=1500, PAGE=4096 };
static unsigned char *span(void){
 unsigned char *p=mmap(NULL,64u<<20,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
 if(p==MAP_FAILED||(uintptr_t)p<UINT64_C(0x100000000))return NULL;
 if(mprotect(p,PAGE,PROT_READ|PROT_WRITE)||mprotect(p+PAGE,PAGE,PROT_READ|PROT_WRITE))return NULL;
 return p;
}
static int pair(int s[2]){return socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK,0,s);}
static bool eqbytes(const unsigned char *a,const unsigned char *b,size_t n){
 const volatile unsigned char *x=a,*y=b;for(size_t i=0;i<n;i++)if(x[i]!=y[i])return false;return true;
}
static void copy_bytes(void *to,const void *from,size_t n){
 volatile unsigned char *a=to;const volatile unsigned char *b=from;for(size_t i=0;i<n;i++)a[i]=b[i];
}
static void fill_bytes(void *to,unsigned v,size_t n){
 volatile unsigned char *a=to;for(size_t i=0;i<n;i++)a[i]=(unsigned char)v;
}
static void mark(const char *label,ssize_t rc,int err,int ok){
 printf("IPC_SPAN_%s rc=%zd errno=%d pass=%d\n",label,rc,err,ok);
}
static int run(void){
 unsigned char *a=span(),*b=span(),*m=span(),*v=span(),*c=span();
 if(!a||!b||!m||!v||!c)return 2;
 unsigned char *src=a+PAGE-848,*dst=b+PAGE-848,expected[N],low[N];
 for(unsigned i=0;i<N;i++)expected[i]=(unsigned char)(i*17+9);
 copy_bytes(src,expected,N);
 int fail=0,s[2];ssize_t rc;int err,ok;
 struct iovec io={src,N};struct msghdr msg={.msg_iov=&io,.msg_iovlen=1};
 if(pair(s))return 3;
 errno=0;rc=sendmsg(s[0],&msg,0);err=errno;ok=rc==N&&read(s[1],low,N)==N&&eqbytes(low,expected,N);mark("SENDMSG_PAYLOAD",rc,err,ok);fail+=!ok;close(s[0]);close(s[1]);
 if(pair(s)||write(s[0],expected,N)!=N)return 4;
 io.iov_base=dst;fill_bytes(dst,0,N);errno=0;rc=recvmsg(s[1],&msg,0);err=errno;ok=rc==N&&eqbytes(dst,expected,N);mark("RECVMSG_PAYLOAD",rc,err,ok);fail+=!ok;close(s[0]);close(s[1]);
 if(pair(s))return 5;
 errno=0;rc=write(s[0],src,N);err=errno;ok=rc==N&&read(s[1],low,N)==N&&eqbytes(low,expected,N);mark("WRITE_PAYLOAD",rc,err,ok);fail+=!ok;close(s[0]);close(s[1]);
 if(pair(s)||write(s[0],expected,N)!=N)return 6;
 fill_bytes(dst,0,N);errno=0;rc=read(s[1],dst,N);err=errno;ok=rc==N&&eqbytes(dst,expected,N);mark("READ_PAYLOAD",rc,err,ok);fail+=!ok;close(s[0]);close(s[1]);
 /* Header and iovec array independently cross pages. */
 struct msghdr *wide=(struct msghdr*)(m+PAGE-24);
 struct iovec *iov=(struct iovec*)(v+PAGE-8);
 struct iovec li[2]={{expected,700},{expected+700,N-700}};
 copy_bytes(iov,li,sizeof li);msg=(struct msghdr){.msg_iov=iov,.msg_iovlen=2};copy_bytes(wide,&msg,sizeof msg);
 if(pair(s))return 7;
 errno=0;rc=sendmsg(s[0],wide,0);err=errno;ok=rc==N&&read(s[1],low,N)==N&&eqbytes(low,expected,N);mark("HEADER_IOV_SEND",rc,err,ok);fail+=!ok;close(s[0]);close(s[1]);
 li[0]=(struct iovec){dst,700};li[1]=(struct iovec){dst+700,N-700};copy_bytes(iov,li,sizeof li);copy_bytes(wide,&msg,sizeof msg);
 if(pair(s)||write(s[0],expected,N)!=N)return 8;
 fill_bytes(dst,0,N);errno=0;rc=recvmsg(s[1],wide,0);err=errno;ok=rc==N&&eqbytes(dst,expected,N);mark("HEADER_IOV_RECV",rc,err,ok);fail+=!ok;close(s[0]);close(s[1]);
 /* Ancillary SCM_RIGHTS crosses a page, with genuine descriptor transfer. */
 int mem=memfd_create("ipc-span",MFD_CLOEXEC);if(mem<0||ftruncate(mem,5)||write(mem,"RIGHT",5)!=5||lseek(mem,0,SEEK_SET)!=0)return 9;
 unsigned char *control=c+PAGE-12;
 fill_bytes(control,0,CMSG_SPACE(sizeof(int)));
 io=(struct iovec){expected,N};msg=(struct msghdr){.msg_iov=&io,.msg_iovlen=1,.msg_control=control,.msg_controllen=CMSG_SPACE(sizeof(int))};
 struct cmsghdr *ch=CMSG_FIRSTHDR(&msg);ch->cmsg_len=CMSG_LEN(sizeof(int));ch->cmsg_level=SOL_SOCKET;ch->cmsg_type=SCM_RIGHTS;copy_bytes(CMSG_DATA(ch),&mem,sizeof mem);
 if(pair(s))return 10;
 errno=0;rc=sendmsg(s[0],&msg,0);err=errno;
 unsigned char recvcontrol[CMSG_SPACE(sizeof(int))];struct iovec ri={low,N};
 struct msghdr rm={.msg_iov=&ri,.msg_iovlen=1,.msg_control=recvcontrol,.msg_controllen=sizeof recvcontrol};
 ok=rc==N&&recvmsg(s[1],&rm,MSG_CMSG_CLOEXEC)==N&&eqbytes(low,expected,N);
 int got=-1;if(ok){struct cmsghdr *r=CMSG_FIRSTHDR(&rm);ok=r&&r->cmsg_level==SOL_SOCKET&&r->cmsg_type==SCM_RIGHTS&&r->cmsg_len==CMSG_LEN(sizeof(int));if(ok)copy_bytes(&got,CMSG_DATA(r),sizeof got);}
 if(ok)ok=got>=0&&read(got,low,5)==5&&!memcmp(low,"RIGHT",5)&&(fcntl(got,F_GETFD)&FD_CLOEXEC);
 if(got>=0)close(got);
 mark("CONTROL_SEND",rc,err,ok);fail+=!ok;close(s[0]);close(s[1]);
 if(lseek(mem,0,SEEK_SET)!=0)return 11;
 unsigned char sendcontrol[CMSG_SPACE(sizeof(int))]={0};msg.msg_control=sendcontrol;ch=CMSG_FIRSTHDR(&msg);
 ch->cmsg_len=CMSG_LEN(sizeof(int));ch->cmsg_level=SOL_SOCKET;ch->cmsg_type=SCM_RIGHTS;copy_bytes(CMSG_DATA(ch),&mem,sizeof mem);
 if(pair(s)||sendmsg(s[0],&msg,0)!=N)return 12;
 ri=(struct iovec){dst,N};rm=(struct msghdr){.msg_iov=&ri,.msg_iovlen=1,.msg_control=control,.msg_controllen=CMSG_SPACE(sizeof(int))};
 fill_bytes(dst,0x77,N);fill_bytes(control,0,CMSG_SPACE(sizeof(int)));
 /* First receive on a read-only second page: EFAULT before mutation, no queue or fd loss. */
 if(mprotect(b+PAGE,PAGE,PROT_READ))return 13;
 errno=0;rc=recvmsg(s[1],&rm,MSG_CMSG_CLOEXEC);err=errno;ok=rc==-1&&err==EFAULT;
 for(unsigned i=0;i<848;i++)ok&=dst[i]==0x77;
 mark("PROTECT_RECV",rc,err,ok);fail+=!ok;
 if(mprotect(b+PAGE,PAGE,PROT_READ|PROT_WRITE))return 14;
 /* A fragmented control destination must also be validated before data
    or the received FD is published. */
 if(mprotect(c+PAGE,PAGE,PROT_READ))return 15;
 errno=0;rc=recvmsg(s[1],&rm,MSG_CMSG_CLOEXEC);err=errno;ok=rc==-1&&err==EFAULT;
 for(unsigned i=0;i<N;i++)ok&=dst[i]==0x77;
 mark("PROTECT_CONTROL",rc,err,ok);fail+=!ok;
 if(mprotect(c+PAGE,PAGE,PROT_READ|PROT_WRITE))return 16;
 errno=0;rc=recvmsg(s[1],&rm,MSG_CMSG_CLOEXEC);err=errno;ok=rc==N&&eqbytes(dst,expected,N);
 got=-1;if(ok){struct cmsghdr *r=CMSG_FIRSTHDR(&rm);ok=r&&r->cmsg_level==SOL_SOCKET&&r->cmsg_type==SCM_RIGHTS&&r->cmsg_len==CMSG_LEN(sizeof(int));if(ok)copy_bytes(&got,CMSG_DATA(r),sizeof got);}
 if(ok)ok=got>=0&&read(got,low,5)==5&&!memcmp(low,"RIGHT",5)&&(fcntl(got,F_GETFD)&FD_CLOEXEC);
 if(got>=0)close(got);
 mark("CONTROL_RECV_RETRY",rc,err,ok);fail+=!ok;close(s[0]);close(s[1]);close(mem);
 /* Local readv/writev, including noncontiguous iovec descriptors. */
 li[0]=(struct iovec){src,900};li[1]=(struct iovec){src+900,N-900};copy_bytes(iov,li,sizeof li);
 if(pair(s))return 17;
 errno=0;rc=writev(s[0],iov,2);err=errno;ok=rc==N&&read(s[1],low,N)==N&&eqbytes(low,expected,N);
 mark("WRITEV_PAYLOAD",rc,err,ok);fail+=!ok;close(s[0]);close(s[1]);
 li[0]=(struct iovec){dst,900};li[1]=(struct iovec){dst+900,N-900};copy_bytes(iov,li,sizeof li);
 if(pair(s)||write(s[0],expected,N)!=N)return 18;
 fill_bytes(dst,0,N);
 errno=0;rc=readv(s[1],iov,2);err=errno;ok=rc==N&&eqbytes(dst,expected,N);
 mark("READV_PAYLOAD",rc,err,ok);fail+=!ok;close(s[0]);close(s[1]);
 /* Eventfd is a real message-pump primitive, including an eight-byte
    counter located at the end of one committed page. */
 int e=eventfd(0,EFD_NONBLOCK);uint64_t seven=7,gotval=0;
 if(e<0)return 19;
 copy_bytes(a+PAGE-4,&seven,8);
 errno=0;rc=write(e,a+PAGE-4,8);err=errno;ok=rc==8;mark("EVENTFD_WRITE",rc,err,ok);fail+=!ok;
 if(!ok&&write(e,&seven,8)!=8)return 20;
 errno=0;rc=read(e,b+PAGE-4,8);err=errno;copy_bytes(&gotval,b+PAGE-4,8);ok=rc==8&&gotval==7;
 mark("EVENTFD_READ",rc,err,ok);fail+=!ok;close(e);
 /* Actual seqpacket peek preserves the message and sets MSG_TRUNC. */
 copy_bytes(src,expected,N);
 if(socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_NONBLOCK,0,s))return 21;
 io=(struct iovec){src,N};msg=(struct msghdr){.msg_iov=&io,.msg_iovlen=1};
 errno=0;rc=sendmsg(s[0],&msg,0);err=errno;ok=rc==N;mark("PACKET_SEND",rc,err,ok);fail+=!ok;
 if(!ok&&write(s[0],expected,N)!=N)return 22;
 ri=(struct iovec){dst,1000};rm=(struct msghdr){.msg_iov=&ri,.msg_iovlen=1};
 errno=0;rc=recvmsg(s[1],&rm,MSG_PEEK);err=errno;ok=rc==1000&&(rm.msg_flags&MSG_TRUNC)&&eqbytes(dst,expected,1000);
 mark("PACKET_PEEK",rc,err,ok);fail+=!ok;
 ri.iov_len=N;errno=0;rc=recvmsg(s[1],&rm,0);err=errno;ok=rc==N&&eqbytes(dst,expected,N);
 mark("PACKET_RECV",rc,err,ok);fail+=!ok;close(s[0]);close(s[1]);
 printf("IPC_SPAN_TOTAL failures=%d\n",fail);return fail?30:0;
}
int main(int argc,char **argv){(void)argv;setvbuf(stdout,NULL,_IONBF,0);if(argc>1)return run();pid_t p=fork();if(p<0)return 31;
 if(!p){execl("/apps/ipc-span.elf","ipc-span.elf","worker",(char*)0);_exit(127);}int s;if(waitpid(p,&s,0)!=p||!WIFEXITED(s)||WEXITSTATUS(s))return 32;return 0;}

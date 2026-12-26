/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
enum {MAX_CONN=16, CONNECTING, HANDSHAKE, SENDING, RECEIVING, DONE, BAD};
struct conn {int fd;SSL *ssl;unsigned state,used;char data[4];uint64_t started;};
static uint64_t ms(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return UINT64_MAX;return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
static int arm(int ep,struct conn *c,unsigned id,unsigned interests,bool add){
    struct epoll_event ev={.events=interests|EPOLLET|EPOLLONESHOT,.data.u32=id};
    return epoll_ctl(ep,add?EPOLL_CTL_ADD:EPOLL_CTL_MOD,c->fd,&ev);
}
static void fail(struct conn *c,unsigned id,const char *where,int err){
    printf("MULTI_FAIL id=%u step=%s err=%d errno=%d elapsed_ms=%llu\n",id,where,err,errno,(unsigned long long)(ms()-c->started));
    c->state=BAD;
}
static int step(int ep,struct conn *c,unsigned id){
    for(;;){
        if(c->state==CONNECTING){
            int error=0;socklen_t n=sizeof(error);struct sockaddr_in peer;socklen_t pn=sizeof(peer);
            if(getsockopt(c->fd,SOL_SOCKET,SO_ERROR,&error,&n)||n!=sizeof error||error){fail(c,id,"so_error",error);return -1;}
            if(getpeername(c->fd,(struct sockaddr*)&peer,&pn)||pn!=sizeof peer||peer.sin_port!=htons(38186)){fail(c,id,"getpeername",errno);return -1;}
            c->state=HANDSHAKE;
            printf("MULTI_CONNECTED id=%u elapsed_ms=%llu\n",id,(unsigned long long)(ms()-c->started));
        }
        int rc=0,sslerr=0;
        if(c->state==HANDSHAKE){
            rc=SSL_connect(c->ssl);
            if(rc==1){
                if(SSL_get_verify_result(c->ssl)!=X509_V_OK){fail(c,id,"verify",1);return -1;}
                printf("MULTI_VERIFIED id=%u group=%s elapsed_ms=%llu\n",id,SSL_group_to_name(c->ssl,SSL_get_negotiated_group(c->ssl)),(unsigned long long)(ms()-c->started));
                c->state=SENDING;c->used=0;continue;
            }
        }else if(c->state==SENDING){
            rc=SSL_write(c->ssl,"PING"+c->used,4-c->used);
            if(rc>0){c->used+=rc;if(c->used==4){c->state=RECEIVING;c->used=0;}continue;}
        }else if(c->state==RECEIVING){
            rc=SSL_read(c->ssl,c->data+c->used,4-c->used);
            if(rc>0){c->used+=rc;if(c->used==4){if(memcmp(c->data,"PONG",4)){fail(c,id,"payload",1);return -1;}c->state=DONE;printf("MULTI_PONG id=%u elapsed_ms=%llu\n",id,(unsigned long long)(ms()-c->started));return 1;}continue;}
        }else return 0;
        sslerr=SSL_get_error(c->ssl,rc);
        if(sslerr==SSL_ERROR_WANT_READ||sslerr==SSL_ERROR_WANT_WRITE){
            unsigned interests=sslerr==SSL_ERROR_WANT_READ?EPOLLIN:EPOLLOUT;
            if(arm(ep,c,id,interests,false)){fail(c,id,"rearm",errno);return -1;}
            return 0;
        }
        fail(c,id,"tls",sslerr);return -1;
    }
}
static int worker(unsigned count){
    if(!count||count>MAX_CONN)return 2;
    SSL_CTX *ctx=SSL_CTX_new(TLS_client_method());if(!ctx)return 3;
    SSL_CTX_set_verify(ctx,SSL_VERIFY_PEER,NULL);
    if(!SSL_CTX_set1_groups_list(ctx,"X25519MLKEM768")||!SSL_CTX_set_min_proto_version(ctx,TLS1_3_VERSION)||SSL_CTX_load_verify_locations(ctx,"/etc/ssl/basicos-fixture-ca.pem",NULL)!=1)return 4;
    int ep=epoll_create1(EPOLL_CLOEXEC);if(ep<0)return 5;
    struct conn c[MAX_CONN]={0};
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(38186),.sin_addr.s_addr=htonl(0x0a000202)};
    uint64_t start=ms();
    for(unsigned i=0;i<count;i++){
        c[i].fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);c[i].ssl=SSL_new(ctx);c[i].started=ms();c[i].state=CONNECTING;
        if(c[i].fd<0||!c[i].ssl||!SSL_set_tlsext_host_name(c[i].ssl,"basicos.test")||!SSL_set1_host(c[i].ssl,"basicos.test")||SSL_set_fd(c[i].ssl,c[i].fd)!=1)return 6;
        int rc=connect(c[i].fd,(struct sockaddr*)&addr,sizeof addr);
        if(rc&&errno!=EINPROGRESS){fail(&c[i],i,"connect",errno);return 7;}
        if(arm(ep,&c[i],i,EPOLLOUT,true)){fail(&c[i],i,"add",errno);return 8;}
    }
    printf("MULTI_STARTED count=%u\n",count);
    unsigned finished=0,ok=0;
    while(finished<count&&ms()-start<(uint64_t)count*5000+15000){
        struct epoll_event events[MAX_CONN];int n=epoll_wait(ep,events,MAX_CONN,100);
        if(n<0){if(errno==EINTR)continue;return 9;}
        for(int j=0;j<n;j++){
            unsigned i=events[j].data.u32;if(i>=count)return 10;
            if(c[i].state==DONE||c[i].state==BAD)continue;
            int rc=step(ep,&c[i],i);if(rc){finished++;if(rc>0)ok++;}
        }
    }
    for(unsigned i=0;i<count;i++){
        if(c[i].state!=DONE&&c[i].state!=BAD)fail(&c[i],i,"deadline",ETIMEDOUT);
        if(c[i].state==DONE)(void)SSL_shutdown(c[i].ssl);
        SSL_free(c[i].ssl);close(c[i].fd);
    }
    close(ep);SSL_CTX_free(ctx);
    printf("MULTI_RESULT success=%u total=%u elapsed_ms=%llu\n",ok,count,(unsigned long long)(ms()-start));
    return ok==count?0:11;
}
int main(int argc,char**argv){
    setvbuf(stdout,NULL,_IONBF,0);
    if(argc==3)return worker((unsigned)atoi(argv[2]));
    if(argc!=2)return 12;
    pid_t child=fork();if(child<0)return 13;
    if(!child){execl("/apps/tls-multi.elf","tls-multi.elf","worker",argv[1],NULL);_exit(127);}
    int s;if(waitpid(child,&s,0)!=child||!WIFEXITED(s)||WEXITSTATUS(s))return 14;
    puts("MULTI_TLS_FIXTURE_OK");return 0;
}

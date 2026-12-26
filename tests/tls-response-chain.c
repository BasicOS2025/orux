/* SPDX-License-Identifier: GPL-2.0-only */
#include <arpa/inet.h>
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
static atomic_bool stop;
static void *busy(void *data){
 volatile uint64_t v=(uintptr_t)data+1;
 while(!atomic_load_explicit(&stop,memory_order_relaxed))
  for(unsigned n=0;n<8192;n++)v=v*UINT64_C(6364136223846793005)+1;
 return NULL;
}
static int worker(void){
 SSL_CTX *ctx=SSL_CTX_new(TLS_client_method());if(!ctx)return 1;
 SSL_CTX_set_verify(ctx,SSL_VERIFY_PEER,NULL);
 if(!SSL_CTX_set1_groups_list(ctx,"X25519MLKEM768"))return 14;
 if(!SSL_CTX_set_min_proto_version(ctx,TLS1_3_VERSION)||
    SSL_CTX_load_verify_locations(ctx,"/etc/ssl/basicos-fixture-ca.pem",NULL)!=1)return 2;
 SSL *ssl=SSL_new(ctx);if(!ssl||!SSL_set_tlsext_host_name(ssl,"basicos.test")||!SSL_set1_host(ssl,"basicos.test"))return 3;
 pthread_t ids[8];
 for(unsigned i=0;i<8;i++)if(pthread_create(&ids[i],NULL,busy,(void*)(uintptr_t)i))return 4;
 int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return 5;
 struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(38172),.sin_addr.s_addr=htonl(0x0a000202)};
 if(connect(fd,(struct sockaddr*)&a,sizeof a)||SSL_set_fd(ssl,fd)!=1)return 6;
 puts("TLS_FIXTURE_HANDSHAKE_BEGIN");
 int rc=SSL_connect(ssl);
 if(rc!=1){fprintf(stderr,"TLS connect error %d\n",SSL_get_error(ssl,rc));ERR_print_errors_fp(stderr);return 7;}
 if(SSL_get_verify_result(ssl)!=X509_V_OK)return 8;
 printf("TLS_FIXTURE_VERIFIED group=%s\n",SSL_group_to_name(ssl,SSL_get_negotiated_group(ssl)));
 if(SSL_write(ssl,"PING",4)!=4)return 9;
 char out[4];if(SSL_read(ssl,out,4)!=4||memcmp(out,"PONG",4))return 10;
 SSL_shutdown(ssl);
 atomic_store_explicit(&stop,true,memory_order_relaxed);
 for(unsigned i=0;i<8;i++)pthread_join(ids[i],NULL);
 SSL_free(ssl);SSL_CTX_free(ctx);close(fd);return 0;
}
int main(int argc,char**argv){
 (void)argv;setvbuf(stdout,NULL,_IONBF,0);
 if(argc>1)return worker();
 pid_t p=fork();if(p<0)return 11;if(!p){execl("/apps/tls-priority.elf","tls-priority.elf","worker",NULL);_exit(127);}
 int s;if(waitpid(p,&s,0)!=p||!WIFEXITED(s)||WEXITSTATUS(s))return 12;
 puts("TLS_PRIORITY_FIXTURE_OK");return 0;
}

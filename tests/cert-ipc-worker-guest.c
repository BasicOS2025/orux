/* Cross-process certificate validation fixture. The TLS client accepts only
   the result of actual X509_verify_cert with fixture trust and expected SAN. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/x509v3.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
enum {MAX_DER=16384,SERVICE_PORT=38191};
#ifdef BASICOS_WRONG_HOST
#define EXPECT_HOST "wrong.basicos.test"
#define APP_PATH "/apps/cert-ipc-bad.elf"
#else
#define EXPECT_HOST "basicos.test"
#define APP_PATH "/apps/cert-ipc.elf"
#endif
static atomic_bool stop;
static uint64_t now(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
static void *busy(void *data){volatile uint64_t v=(uintptr_t)data+1;while(!atomic_load_explicit(&stop,memory_order_relaxed))for(unsigned n=0;n<8192;n++)v=v*UINT64_C(6364136223846793005)+1;return NULL;}
static int exact(int fd,void *b,size_t n,bool writing){unsigned char *p=b;while(n){ssize_t k=writing?write(fd,p,n):read(fd,p,n);if(k<0&&errno==EINTR)continue;if(k<=0)return -1;p+=k;n-=(size_t)k;}return 0;}
struct request {uint32_t leaf_len,issuer_len;unsigned char leaf[MAX_DER],issuer[MAX_DER];};
static struct request req;
static pthread_mutex_t mu=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv=PTHREAD_COND_INITIALIZER;
static int state,result;
static void *verify_worker(void *unused){
 (void)unused;
 pthread_mutex_lock(&mu);while(state==0)pthread_cond_wait(&cv,&mu);pthread_mutex_unlock(&mu);
 printf("CERT_WORKER_START ms=%llu\n",(unsigned long long)now());
 const unsigned char *p=req.leaf,*q=req.issuer;
 X509 *leaf=d2i_X509(NULL,&p,req.leaf_len),*issuer=d2i_X509(NULL,&q,req.issuer_len);
 X509_STORE *store=X509_STORE_new();X509_STORE_CTX *ctx=X509_STORE_CTX_new();STACK_OF(X509)*chain=sk_X509_new_null();
 int ok=0,loaded=0,initialized=0;
 printf("CERT_DECODE ms=%llu leaf=%d issuer=%d\n",(unsigned long long)now(),!!leaf,!!issuer);
 if(leaf&&issuer&&store&&ctx&&chain&&sk_X509_push(chain,issuer)&&(loaded=X509_STORE_load_file(store,"/etc/ssl/basicos-fixture-ca.pem"))==1&&(initialized=X509_STORE_CTX_init(ctx,store,leaf,chain))==1){
  printf("CERT_STORE_READY ms=%llu\n",(unsigned long long)now());
  X509_VERIFY_PARAM *param=X509_STORE_CTX_get0_param(ctx);
  if(X509_VERIFY_PARAM_set1_host(param,EXPECT_HOST,0)==1&&X509_VERIFY_PARAM_set_purpose(param,X509_PURPOSE_SSL_SERVER)==1)ok=X509_verify_cert(ctx)==1;
 }
 printf("CERT_WORKER_END ms=%llu verify=%d loaded=%d init=%d err=%d\n",(unsigned long long)now(),ok,loaded,initialized,initialized?X509_STORE_CTX_get_error(ctx):-1);if(!ok)ERR_print_errors_fp(stderr);
 X509_STORE_CTX_free(ctx);X509_STORE_free(store);sk_X509_free(chain);X509_free(leaf);X509_free(issuer);
 pthread_mutex_lock(&mu);result=ok;state=2;pthread_cond_signal(&cv);pthread_mutex_unlock(&mu);return NULL;
}
static int service(int fd,int load){
 pthread_t workers[12],verifier;for(int i=0;i<load;i++)if(pthread_create(&workers[i],NULL,busy,(void*)(uintptr_t)i))return 2;
 if(pthread_create(&verifier,NULL,verify_worker,NULL))return 3;
 char ready='R';if(exact(fd,&ready,1,true)||exact(fd,&req.leaf_len,4,false)||exact(fd,&req.issuer_len,4,false))return 4;
 if(!req.leaf_len||!req.issuer_len||req.leaf_len>MAX_DER||req.issuer_len>MAX_DER||exact(fd,req.leaf,req.leaf_len,false)||exact(fd,req.issuer,req.issuer_len,false))return 5;
 printf("CERT_SERVICE_RECEIVE ms=%llu\n",(unsigned long long)now());
 pthread_mutex_lock(&mu);state=1;pthread_cond_signal(&cv);while(state!=2)pthread_cond_wait(&cv,&mu);pthread_mutex_unlock(&mu);
 printf("CERT_SERVICE_REPLY ms=%llu result=%d\n",(unsigned long long)now(),result);
 if(exact(fd,&result,sizeof result,true))return 6;
 atomic_store(&stop,true);pthread_join(verifier,NULL);for(int i=0;i<load;i++)pthread_join(workers[i],NULL);close(fd);return 0;
}
static int cb(X509_STORE_CTX *ctx,void *arg){
 int fd=*(int*)arg;X509 *leaf=X509_STORE_CTX_get0_cert(ctx);STACK_OF(X509)*u=X509_STORE_CTX_get0_untrusted(ctx);
 X509 *issuer=NULL;for(int i=0;u&&i<sk_X509_num(u);i++){X509 *x=sk_X509_value(u,i);if(x!=leaf&&X509_check_issued(x,leaf)==X509_V_OK){issuer=x;break;}}
 int n=leaf?i2d_X509(leaf,NULL):0,m=issuer?i2d_X509(issuer,NULL):0;if(n<=0||m<=0||n>MAX_DER||m>MAX_DER)return 0;
 unsigned char *p=req.leaf,*q=req.issuer;req.leaf_len=n;req.issuer_len=m;i2d_X509(leaf,&p);i2d_X509(issuer,&q);
 uint64_t t=now();printf("CERT_CLIENT_SEND ms=%llu len=%u/%u\n",(unsigned long long)t,req.leaf_len,req.issuer_len);
 int res=0;if(exact(fd,&req.leaf_len,4,true)||exact(fd,&req.issuer_len,4,true)||exact(fd,req.leaf,req.leaf_len,true)||exact(fd,req.issuer,req.issuer_len,true)||exact(fd,&res,sizeof res,false))return 0;
 printf("CERT_CLIENT_RESULT ms=%llu elapsed=%llu verify=%d\n",(unsigned long long)now(),(unsigned long long)(now()-t),res);
 X509_STORE_CTX_set_error(ctx,res==1?X509_V_OK:X509_V_ERR_CERT_REJECTED);return res==1;
}
static int work(int load){
 int sv[2];if(socketpair(AF_UNIX,SOCK_STREAM,0,sv))return 10;
 pid_t child=fork();if(child<0)return 11;if(!child){close(sv[0]);_exit(service(sv[1],load));}
 close(sv[1]);char ready;if(exact(sv[0],&ready,1,false)||ready!='R')return 12;
 SSL_CTX *ctx=SSL_CTX_new(TLS_client_method());if(!ctx)return 13;
 SSL_CTX_set_verify(ctx,SSL_VERIFY_PEER,NULL);SSL_CTX_set_cert_verify_callback(ctx,cb,&sv[0]);
 if(!SSL_CTX_set1_groups_list(ctx,"X25519MLKEM768")||!SSL_CTX_set_min_proto_version(ctx,TLS1_3_VERSION))return 14;
 SSL *ssl=SSL_new(ctx);if(!ssl||!SSL_set_tlsext_host_name(ssl,"basicos.test")||!SSL_set1_host(ssl,"basicos.test"))return 15;
 int fd=socket(AF_INET,SOCK_STREAM,0);struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(SERVICE_PORT),.sin_addr.s_addr=htonl(0x0a000202)};
 if(fd<0||connect(fd,(struct sockaddr*)&a,sizeof a)||SSL_set_fd(ssl,fd)!=1)return 16;
 int rc=SSL_connect(ssl);
#ifdef BASICOS_WRONG_HOST
 if(rc==1||SSL_get_verify_result(ssl)==X509_V_OK)return 24;
 puts("CERT_IPC_REJECTED_WRONG_HOST");
 SSL_free(ssl);SSL_CTX_free(ctx);close(fd);close(sv[0]);int st;if(waitpid(child,&st,0)!=child||!WIFEXITED(st)||WEXITSTATUS(st))return 19;
 return 0;
#else
 if(rc!=1||SSL_get_verify_result(ssl)!=X509_V_OK){ERR_print_errors_fp(stderr);return 17;}
 puts("CERT_IPC_TLS_VERIFIED");
 char pong[4];if(SSL_write(ssl,"PING",4)!=4||SSL_read(ssl,pong,4)!=4||memcmp(pong,"PONG",4))return 18;
 SSL_shutdown(ssl);SSL_free(ssl);SSL_CTX_free(ctx);close(fd);close(sv[0]);int st;if(waitpid(child,&st,0)!=child||!WIFEXITED(st)||WEXITSTATUS(st))return 19;
 puts("CERT_IPC_PONG_OK");return 0;
#endif
}
int main(int argc,char **argv){
 setvbuf(stdout,NULL,_IONBF,0);if(argc==3){int load=atoi(argv[2]);return load<0||load>12?20:work(load);}
 if(argc!=2)return 21;
 pid_t p=fork();if(p<0)return 22;if(!p){execl(APP_PATH,"cert-ipc.elf","worker",argv[1],NULL);_exit(127);}
 int s;if(waitpid(p,&s,0)!=p||!WIFEXITED(s)||WEXITSTATUS(s))return 23;puts("CERT_IPC_FIXTURE_OK");return 0;
}

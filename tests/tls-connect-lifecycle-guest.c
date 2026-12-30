/* Isolated functionality-only TLS fixture; actual peer and hostname checks. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
int main(void){
 SSL_CTX *ctx=SSL_CTX_new(TLS_client_method());if(!ctx)return 1;
 SSL_CTX_set_verify(ctx,SSL_VERIFY_PEER,NULL);
 if(!SSL_CTX_set_min_proto_version(ctx,TLS1_3_VERSION)||SSL_CTX_load_verify_locations(ctx,"/etc/ssl/basicos-fixture-root.pem",NULL)!=1)return 2;
 SSL *ssl=SSL_new(ctx);if(!ssl||!SSL_set_tlsext_host_name(ssl,"basicos.test"))return 3;
#ifdef WRONG_HOST
 if(!SSL_set1_host(ssl,"wrong.basicos.test"))return 4;
#else
 if(!SSL_set1_host(ssl,"basicos.test"))return 4;
#endif
 int fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK,0);if(fd<0)return 5;
 struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(38199),.sin_addr.s_addr=htonl(0x0a000202)};
 if(connect(fd,(void*)&a,sizeof a)&&errno!=EINPROGRESS)return 6;
 struct pollfd p={.fd=fd,.events=POLLOUT};if(poll(&p,1,10000)!=1)return 7;
 int e=-1;socklen_t n=sizeof e;if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&e,&n)||e)return 8;
 if(fcntl(fd,F_SETFL,0)||SSL_set_fd(ssl,fd)!=1)return 9;
 int rc=SSL_connect(ssl);long v=SSL_get_verify_result(ssl);
 printf("TLS_LIFECYCLE handshake=%d verify=%ld\n",rc,v);
#ifdef WRONG_HOST
 if(rc==1||v!=X509_V_ERR_HOSTNAME_MISMATCH)return 10;
 puts("TLS_LIFECYCLE_WRONG_HOST_REJECTED");
#else
 if(rc!=1||v!=X509_V_OK)return 10;
 char b[4];if(SSL_write(ssl,"PING",4)!=4||SSL_read(ssl,b,4)!=4||memcmp(b,"PONG",4))return 11;
 puts("TLS_LIFECYCLE_VALID_OK");SSL_shutdown(ssl);
#endif
 SSL_free(ssl);SSL_CTX_free(ctx);close(fd);return 0;
}

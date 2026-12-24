/* SPDX-License-Identifier: GPL-2.0-only */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static const char path[]="/tmp/basicos-tmp-persist-large";
static const char small[]="/tmp/basicos-tmp-persist-small";
int main(int argc,char **argv){
 if(argc!=2)return 1;
 unsigned char b[4096];struct stat st;
 if(!strcmp(argv[1],"write")){
  int fd=open(path,O_CREAT|O_TRUNC|O_WRONLY,0600);if(fd<0)return 2;
  for(unsigned page=0;page<16;page++){for(unsigned i=0;i<sizeof b;i++)b[i]=(unsigned char)(page*37+i);if(write(fd,b,sizeof b)!=sizeof b)return 3;}
  if(fchmod(fd,0400)||close(fd))return 4;
  fd=open(small,O_CREAT|O_TRUNC|O_WRONLY,0600);if(fd<0||write(fd,"small",5)!=5||close(fd))return 5;
  puts("TMP_PERSIST_WRITE_OK");return 0;
 }
 if(strcmp(argv[1],"read"))return 6;
 int fd=open(path,O_RDONLY);if(fd<0||fstat(fd,&st)||st.st_size!=65536||(st.st_mode&0777)!=0400)return 7;
 for(unsigned page=0;page<16;page++){if(read(fd,b,sizeof b)!=sizeof b)return 8;for(unsigned i=0;i<sizeof b;i++)if(b[i]!=(unsigned char)(page*37+i))return 9;}
 close(fd);fd=open(small,O_RDONLY);if(fd<0||read(fd,b,5)!=5||memcmp(b,"small",5))return 10;close(fd);
 if(unlink(path)||unlink(small))return 11;
 errno=0;if(open(path,O_RDONLY)!=-1||errno!=ENOENT)return 12;
 puts("TMP_PERSIST_ACROSS_ROOT_OK");return 0;
}

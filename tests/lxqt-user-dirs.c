#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
extern long basicos_lxqt_user_dirs(void);
static int same(const char*path,const char*expected) {
 char buf[128]; int fd=open(path,O_RDONLY); if(fd<0)return 0;
 ssize_t n=read(fd,buf,sizeof buf);close(fd);
 return n==(ssize_t)strlen(expected)&&!memcmp(buf,expected,n);
}
int main(void){
 const char *path="/tmp/.config/user-dirs.dirs";
 struct stat st;
 if(basicos_lxqt_user_dirs()!=0)return 1;
 if(stat("/tmp/Desktop",&st)||!S_ISDIR(st.st_mode))return 2;
 if(stat(path,&st)||!S_ISREG(st.st_mode)||(st.st_mode&0777)!=0600)return 3;
 if(!same(path,"XDG_DESKTOP_DIR=\"$HOME/Desktop\"\n"))return 4;
 int fd=open(path,O_WRONLY|O_TRUNC);const char own[]="XDG_DESKTOP_DIR=\"$HOME/Masaustu\"\n";
 if(fd<0||write(fd,own,sizeof(own)-1)!=(ssize_t)sizeof(own)-1||close(fd))return 5;
 if(basicos_lxqt_user_dirs()!=0||!same(path,own))return 6;
 if(unlink(path)||mkdir(path,0700))return 7;
 if(basicos_lxqt_user_dirs()>=0||stat(path,&st)||!S_ISDIR(st.st_mode))return 8;
 puts("NATIVE_LXQT_XDG_DESKTOP_SEED_PRESERVES_USER_OK");return 0;
}

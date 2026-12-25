/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
int main(void){
    const char *path="/usr/share/icons/Adwaita/cursors/left_ptr";
    int fd=open(path,O_RDONLY);struct stat a,b;char data[4];
    if(fd<0||fstat(fd,&a)||read(fd,data,4)!=4||memcmp(data,"Xcur",4))return 1;
    int duplicate=open("///usr//share/icons/Adwaita/cursors///left_ptr",O_RDONLY);
    if(duplicate<0||fstat(duplicate,&b)||a.st_ino!=b.st_ino||a.st_size!=b.st_size||read(duplicate,data,4)!=4||memcmp(data,"Xcur",4))return 2;
    int dir=open("/usr/share/icons//Adwaita/cursors///",O_RDONLY|O_DIRECTORY);
    if(dir<0)return 3;
    int relative=openat(dir,"./left_ptr",O_RDONLY);
    if(relative<0||fstat(relative,&b)||a.st_ino!=b.st_ino)return 4;
    close(relative);close(dir);close(duplicate);close(fd);
    puts("POSIX_REPEATED_SEPARATORS_OK");return 0;
}

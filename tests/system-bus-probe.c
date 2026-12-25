#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>
static int child(char *const argv[]){
 pid_t p=fork();if(p<0)return -1;
 if(!p){execv(argv[0],argv);_exit(127);}
 int s;if(waitpid(p,&s,0)!=p||!WIFEXITED(s))return -1;return WEXITSTATUS(s);
}
int main(void){
 setvbuf(stdout,NULL,_IONBF,0);
 if(setenv("DBUS_SYSTEM_BUS_ADDRESS","unix:path=/tmp/orux-runtime/basicos-system-bus",1)||setenv("HOME","/tmp",1))return 1;
 pid_t p=fork();if(p<0)return 2;
 if(!p){
  char *const cmd[]={"/usr/bin/dbus-daemon","--config-file=/etc/basicos/system-bus.conf","--nofork","--nopidfile","--print-address",NULL};
  execv(cmd[0],cmd);_exit(127);
 }
 char *const list[]={"/usr/bin/dbus-send","--system","--print-reply","--reply-timeout=10000","--dest=org.freedesktop.DBus","/org/freedesktop/DBus","org.freedesktop.DBus.ListNames",NULL};
 int ok=-1;
 for(int i=0;i<6;i++){sleep(2);ok=child(list);if(!ok)break;}
 if(ok){kill(p,SIGKILL);waitpid(p,NULL,0);return 3;}
 puts("NATIVE_SYSTEM_DBUS_REAL_LISTNAMES_OK");
 char *const own[]={"/usr/bin/dbus-send","--system","--print-reply","--reply-timeout=10000","--dest=org.freedesktop.DBus","/org/freedesktop/DBus","org.freedesktop.DBus.RequestName","string:org.freedesktop.login1","uint32:0",NULL};
 int denied=child(own);if(denied!=1){kill(p,SIGKILL);waitpid(p,NULL,0);return 4;}
 puts("NATIVE_SYSTEM_DBUS_PRIVILEGED_NAME_DENIED");
 char *const has[]={"/usr/bin/dbus-send","--system","--print-reply","--reply-timeout=10000","--dest=org.freedesktop.DBus","/org/freedesktop/DBus","org.freedesktop.DBus.NameHasOwner","string:org.freedesktop.login1",NULL};
 if(child(has)){kill(p,SIGKILL);waitpid(p,NULL,0);return 5;}
 int s;if(kill(p,SIGKILL)||waitpid(p,&s,0)!=p||!WIFSIGNALED(s)||WTERMSIG(s)!=SIGKILL)return 6;
 puts("NATIVE_SYSTEM_DBUS_STRICT_POLICY_OK");return 0;
}

/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
static uint64_t us(struct timeval t){return (uint64_t)t.tv_sec*1000000+t.tv_usec;}
static void work(void){volatile unsigned x=1;for(unsigned i=0;i<200000;i++)x+=i; (void)x;}
int main(void){
 struct rusage a,b,t,c,z;struct timespec before,after;
 if(getrusage(RUSAGE_SELF,&a)||a.ru_maxrss<=0||getrusage(RUSAGE_CHILDREN,&z)||us(z.ru_utime)!=0)return 1;
 if(clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&before))return 2;
 work();
 if(getrusage(RUSAGE_THREAD,&t)||getrusage(RUSAGE_SELF,&b)||clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&after))return 3;
 if(us(b.ru_utime)<=us(a.ru_utime)||us(t.ru_utime)>us(b.ru_utime)||b.ru_maxrss<a.ru_maxrss)return 4;
 uint64_t clockus=(uint64_t)after.tv_sec*1000000+after.tv_nsec/1000;
 if(us(b.ru_utime)>clockus||clockus-us(b.ru_utime)>1000)return 5;
 pid_t pid=fork();if(pid<0)return 6;
 if(!pid){struct rusage d;if(getrusage(RUSAGE_SELF,&d)||us(d.ru_utime)>=us(b.ru_utime))_exit(7);work();_exit(0);}
 int status;if(wait4(pid,&status,0,&c)!=pid||!WIFEXITED(status)||WEXITSTATUS(status)||us(c.ru_utime)==0||c.ru_maxrss<=0)return 8;
 if(getrusage(RUSAGE_CHILDREN,&z)||us(z.ru_utime)!=us(c.ru_utime)||z.ru_maxrss!=c.ru_maxrss)return 9;
 errno=0;if(getrusage(19,&a)!=-1||errno!=EINVAL)return 10;
 pid=fork();if(pid<0)return 11;
 if(!pid){work();_exit(0);}
 siginfo_t info;struct rusage peek,reap;
 if(syscall(SYS_waitid,P_PID,pid,&info,WEXITED|WNOWAIT,&peek)||info.si_pid!=pid||us(peek.ru_utime)==0)return 12;
 if(getrusage(RUSAGE_CHILDREN,&a)||us(a.ru_utime)!=us(z.ru_utime))return 13;
 if(syscall(SYS_waitid,P_PID,pid,&info,WEXITED,&reap)||us(reap.ru_utime)!=us(peek.ru_utime))return 14;
 if(getrusage(RUSAGE_CHILDREN,&b)||us(b.ru_utime)<us(a.ru_utime)+us(reap.ru_utime)||us(b.ru_utime)>us(a.ru_utime)+us(reap.ru_utime)+1)return 15;
 puts("NATIVE_RUSAGE_CLOCK_CHILD_REAP_OK");return 0;
}

/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <errno.h>
#include <linux/futex.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
static _Atomic int ready,word;
static uint64_t millis(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
static void *worker(void *arg){
    (void)arg;atomic_store(&ready,1);
    struct timespec delay={0,250000000};
    if(nanosleep(&delay,NULL))return (void*)1;
    atomic_store(&word,1);
    long woke=syscall(SYS_futex,&word,FUTEX_WAKE_PRIVATE,1,0,0,0);
    return (void*)(intptr_t)(woke==1?0:2);
}
int main(void){
    pthread_t thread;void *status=NULL;
    if(pthread_create(&thread,NULL,worker,NULL))return 2;
    while(!atomic_load(&ready))sched_yield();
    uint64_t begin=millis();
    errno=0;long rc=syscall(SYS_futex,&word,FUTEX_WAIT_PRIVATE,0,NULL,0,0);
    int error=errno;uint64_t elapsed=millis()-begin;
    if(pthread_join(thread,&status))return 3;
    printf("BASICOS_FUTEX_PARK result=%ld errno=%d elapsed_ms=%llu wake_status=%ld word=%d\n",rc,error,(unsigned long long)elapsed,(long)(intptr_t)status,atomic_load(&word));
    if(rc||status||atomic_load(&word)!=1||elapsed<150)return 4;
    puts("BASICOS_FUTEX_PARK_OK");return 0;
}

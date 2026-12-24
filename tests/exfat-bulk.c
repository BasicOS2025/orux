/* SPDX-License-Identifier: GPL-2.0-only */
/* Compile with: gcc -O2 -std=c11 -Wall -Wextra -Werror -Isrc src/exfat.c tests/exfat-bulk.c -o build/check/exfat-bulk-test
 * Run with a BasicOS 8 KiB-cluster production image containing LXQt. */
#include "exfat.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static FILE *disk;
static unsigned calls, sectors, largest;
static bool rd(uint64_t lba,uint8_t *out){return fseek(disk,(long)(lba*512),SEEK_SET)==0&&fread(out,512,1,disk)==1;}
static bool wr(uint64_t lba,const uint8_t *out){(void)lba;(void)out;return false;}
static bool bulk(uint64_t lba,uint8_t *out,unsigned n){assert(n>=1&&n<=8192);calls++;sectors+=n;if(n>largest)largest=n;return fseek(disk,(long)(lba*512),SEEK_SET)==0&&fread(out,512,n,disk)==n;}
int main(int argc,char **argv){
 assert(argc==2); disk=fopen(argv[1],"rb");assert(disk);
 uint8_t mbr[512];assert(rd(0,mbr));struct exfat_node apps,usr,bin,f;
 assert(exfat_mount(le32(mbr+446+16+8),le32(mbr+446+16+12),rd,wr,&apps));
 assert(exfat_find(exfat_root(),"lib",&usr));
 assert(exfat_find(&usr,"x86_64-linux-gnu",&bin));assert(exfat_find(&bin,"libQt6Core.so.6",&f));assert(f.contiguous&&f.length>=4194304);
 enum { RANGE_BYTES=8388608 };
 uint8_t *a=malloc(RANGE_BYTES),*b=malloc(RANGE_BYTES);assert(a&&b);unsigned seed=42737;
 exfat_set_bulk_reader(NULL);assert(exfat_read(&f,0,a,4194304));
 exfat_set_bulk_reader(bulk);assert(exfat_read(&f,0,b,4194304));assert(!memcmp(a,b,4194304)&&largest==8192);
 for(unsigned i=0;i<1000;i++){
  seed=seed*1664525u+1013904223u;uint64_t off=seed%f.length;
  if(i%3==0)off&=~511ULL;
  seed=seed*1664525u+1013904223u;size_t n=seed%RANGE_BYTES;if(n>f.length-off)n=f.length-off;
  struct exfat_node sample=f;if(i%5==0)sample.valid=f.length/2+27;
  exfat_set_bulk_reader(NULL);assert(exfat_read(&sample,off,a,n));
  exfat_set_bulk_reader(bulk);assert(exfat_read(&sample,off,b,n));assert(!memcmp(a,b,n));
 }
 printf("EXFAT_BULK_READ_OK 1000 ranges calls=%u sectors=%u\n",calls,sectors);assert(calls&&sectors>calls&&largest==8192);
 assert(!exfat_read(&f,f.length+1,a,1));free(a);free(b);fclose(disk);
}


/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/exfat.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static FILE *disk;
static struct {uint64_t lba;uint8_t bytes[512];} overlay[4096];
static unsigned used;
static bool read_lba(uint64_t lba,uint8_t *out){
 for(unsigned i=0;i<used;i++)if(overlay[i].lba==lba){memcpy(out,overlay[i].bytes,512);return true;}
 return fseek(disk,(long)(lba*512),SEEK_SET)==0&&fread(out,1,512,disk)==512;
}
static bool write_lba(uint64_t lba,const uint8_t *out){
 unsigned i=0;while(i<used&&overlay[i].lba!=lba)++i;
 if(i==used){if(used==4096)return false;overlay[used++].lba=lba;}
 memcpy(overlay[i].bytes,out,512);return true;
}
int main(int argc,char **argv){
 assert(argc==2);disk=fopen(argv[1],"rb");assert(disk);
 uint8_t mbr[512];assert(read_lba(0,mbr));
 uint32_t start=le32(mbr+446+16+8),size=le32(mbr+446+16+12);
 struct exfat_node apps,dir,found,empty={0};
 assert(exfat_mount(start,size,read_lba,write_lba,&apps));
 assert(exfat_mkdir(&apps,"DirectoryGrowthTest",&dir));
 uint64_t original=dir.length;
 char name[64];
 for(unsigned i=0;i<500;i++){
  snprintf(name,sizeof(name),"file-%04u",i);
  assert(exfat_reserve_directory_entry(&apps,&dir,name));
  assert(exfat_publish(&dir,name,&empty,NULL));
 }
 assert(dir.length>original);
 assert(exfat_mount(start,size,read_lba,write_lba,&apps));
 assert(exfat_find(&apps,"DirectoryGrowthTest",&dir)&&dir.length>original);
 for(unsigned i=0;i<500;i++){
  snprintf(name,sizeof(name),"file-%04u",i);
  assert(exfat_find(&dir,name,&found)&&found.length==0);
 }
 printf("EXFAT_DIRECTORY_GROWTH_REMOUNT_OK %llu -> %llu bytes\n",(unsigned long long)original,(unsigned long long)dir.length);
 fclose(disk);return 0;
}

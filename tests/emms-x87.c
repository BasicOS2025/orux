/* SPDX-License-Identifier: GPL-2.0-only */
#include <stdint.h>
#include <stdio.h>
static unsigned char before[512] __attribute__((aligned(16)));
static unsigned char after[512] __attribute__((aligned(16)));
int main(void){
 __asm__ volatile("fld1; fldz; fxsave %0":"=m"(before));
 if(!before[4])return 1;
 __asm__ volatile("emms; fxsave %0":"=m"(after));
 if(after[4]||((after[3]^before[3])&0x38)||after[0]!=before[0]||after[1]!=before[1])return 2;
 long double x;
 __asm__ volatile("fld1; fstpt %0":"=m"(x));
 unsigned char *p=(unsigned char*)&x;
 if(p[7]!=0x80||p[8]!=0xff||p[9]!=0x3f)return 3;
 puts("NATIVE_EMMS_X87_TAGS_OK");return 0;
}

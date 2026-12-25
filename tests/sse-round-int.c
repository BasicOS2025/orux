#include <stdint.h>
#include <stdio.h>
static void mxcsr_set(unsigned x){__asm__ volatile("ldmxcsr %0"::"m"(x));}
static unsigned mxcsr_get(void){unsigned x;__asm__ volatile("stmxcsr %0":"=m"(x));return x;}
static int64_t rd64(double x){int64_t y;__asm__ volatile("cvtsd2siq %1,%0":"=r"(y):"x"(x));return y;}
static int32_t rd32(double x){int32_t y;__asm__ volatile("cvtsd2sil %1,%0":"=r"(y):"m"(x));return y;}
static int64_t rf64(float x){int64_t y;__asm__ volatile("cvtss2siq %1,%0":"=r"(y):"m"(x));return y;}
static int32_t rf32(float x){int32_t y;__asm__ volatile("cvtss2sil %1,%0":"=r"(y):"x"(x));return y;}
static int64_t truncd(double x){int64_t y;__asm__ volatile("cvttsd2siq %1,%0":"=r"(y):"x"(x));return y;}
int main(void){
 const int64_t positive[]={2,2,3,2},negative[]={-2,-3,-2,-2};
 for(unsigned i=0;i<4;i++){
  mxcsr_set(0x1f80u|(i<<13));
  if(rd64(2.5)!=positive[i]||rd32(-2.5)!=negative[i]||rf64(-2.5f)!=negative[i]||rf32(2.5f)!=positive[i])return 1+i;
  if(truncd(-2.9)!=-2||!(mxcsr_get()&0x20))return 5+i;
 }
 mxcsr_set(0x1f80);
 if(rd64(3.5)!=4||rd64(-3.5)!=-4||rd64(-9223372036854775808.0)!=INT64_MIN)return 9;
 if(rd32(2147483648.0)!=INT32_MIN||!(mxcsr_get()&1))return 10;
 mxcsr_set(0x1f80);
 if(rf32(__builtin_nanf(""))!=INT32_MIN||!(mxcsr_get()&1))return 11;
 mxcsr_set(0x1f80);
 puts("NATIVE_SSE_ROUND_INT_MXCSR_OK");return 0;
}

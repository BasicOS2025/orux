/* SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <locale.h>
#include <langinfo.h>
int main(void){
 const char *names[]={"C.UTF-8","en_US.UTF-8","tr_TR.UTF-8"};
 for(unsigned i=0;i<3;i++){
  const char *loc=setlocale(LC_ALL,names[i]);if(!loc){printf("LOCALE_FAILED %s\n",names[i]);return 1;}
  const char *cs=nl_langinfo(CODESET);wchar_t wc=0;mbstate_t st={0};
  size_t n=mbrtowc(&wc,"\xc5\x9f",2,&st);
  printf("BASICOS_LOCALE %s %s U+%04x bytes=%zu\n",loc,cs,(unsigned)wc,n);
  if(strcmp(cs,"UTF-8")||wc!=0x15f||n!=2)return 2;
 }
 puts("BASICOS_UTF8_LOCALE_OK");return 0;
}

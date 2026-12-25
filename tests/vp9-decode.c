/* SPDX-License-Identifier: GPL-2.0-only */
/* Real libvpx 1.15 decoder test. Remux the repository's silent fixture:
 * ffmpeg -i tests/fixtures/basic-http-probe.webm -c:v copy -an -f ivf probe.ivf
 * Compile: cc -O2 tests/vp9-decode.c -lvpx -o vp9-decode
 * In a BasicOS test image install probe.ivf at /usr/share/basicos-probe.ivf
 * and the matching real libvpx. No browser or audio is required.
 * For a bounded timing comparison compile with -DBASICOS_VP9_BENCH_SHORT=1;
 * the first 12 frames have an independently verified sample hash. */
#include <vpx/vpx_decoder.h>
#include <vpx/vp8dx.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef BASICOS_VP9_BENCH_SHORT
#define EXPECTED_FRAMES 12u
#define EXPECTED_HASH 0x6562d931u
#else
#define EXPECTED_FRAMES 96u
#define EXPECTED_HASH 0x89dca6b4u
#endif
static uint64_t ms(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))exit(90);return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
static uint32_t le32(const unsigned char *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static unsigned le16(const unsigned char *p){return (unsigned)p[0]|(unsigned)p[1]<<8;}
static uint32_t hash=2166136261u;
static unsigned frames;
static int read_frames(vpx_codec_ctx_t *ctx){
 vpx_codec_iter_t iter=NULL;vpx_image_t *img;
 while((img=vpx_codec_get_frame(ctx,&iter))){
  if(img->fmt!=VPX_IMG_FMT_I420||img->d_w!=320||img->d_h!=180)return 1;
  for(unsigned p=0;p<3;p++){
   unsigned w=p?160:320,h=p?90:180;
   if(!img->planes[p]||img->stride[p]<(int)w)return 2;
   for(unsigned y=0;y<h;y++)
    for(unsigned x=0;x<w;x+=7)
     hash=(hash^img->planes[p][y*img->stride[p]+x])*16777619u;
  }
  ++frames;
 }
 return 0;
}
int main(int argc,char **argv){
 const char *path=argc>1?argv[1]:"/usr/share/basicos-probe.ivf";
 FILE *f=fopen(path,"rb");if(!f){perror("ivf");return 1;}
 unsigned char hdr[32],fh[12];if(fread(hdr,1,32,f)!=32||memcmp(hdr,"DKIF",4)||memcmp(hdr+8,"VP90",4)||le16(hdr+12)!=320||le16(hdr+14)!=180)return 2;
 vpx_codec_ctx_t ctx;vpx_codec_dec_cfg_t cfg={.threads=1,.w=320,.h=180};memset(&ctx,0,sizeof ctx);
 if(vpx_codec_dec_init(&ctx,vpx_codec_vp9_dx(),&cfg,0)!=VPX_CODEC_OK){fprintf(stderr,"init %s\n",vpx_codec_error(&ctx));return 3;}
 uint64_t start=ms();
 unsigned char *packet=malloc(1024*1024);if(!packet)return 4;
 while(
#ifdef BASICOS_VP9_BENCH_SHORT
       frames<EXPECTED_FRAMES&&
#endif
       fread(fh,1,12,f)==12){uint32_t n=le32(fh);if(!n||n>1024*1024||fread(packet,1,n,f)!=n)return 5;
  if(vpx_codec_decode(&ctx,packet,n,NULL,0)!=VPX_CODEC_OK){fprintf(stderr,"decode %s\n",vpx_codec_error(&ctx));return 6;}
  if(read_frames(&ctx))return 7;
 }
 if(vpx_codec_decode(&ctx,NULL,0,NULL,0)!=VPX_CODEC_OK||read_frames(&ctx))return 8;
 printf("NATIVE_VP9_DECODE_MS %llu\n",(unsigned long long)(ms()-start));
 vpx_codec_destroy(&ctx);fclose(f);free(packet);
 printf("NATIVE_VP9_FRAMES %u SAMPLE_FNV %08x\n",frames,hash);
 if(frames!=EXPECTED_FRAMES||hash!=EXPECTED_HASH)return 9;
 puts("NATIVE_VP9_DECODE_PIXEL_SAMPLES_OK");return 0;
}

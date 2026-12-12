// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/h4uvc/sps.h"
#include "../src/h4uvc/ts-demux.c"

/* Actual x264 High-profile 3840x2160p30000/1001 SPS, generated from a colour
 * source. It exercises the same parser as incoming camera video, not a mock. */
static const uint8_t sps[] = {0x67,0x64,0,0x33,0xac,0xb4,1,0xe0,2,0x1f,0x60,0x22,0,0,7,0xd2,0,1,0xd4,0xc0,0x1e,0x30,0x65,0x40};
static const uint8_t sps1080[] = {0x67,0x64,0,0x28,0xac,0xb4,3,0xc0,0x11,0x3f,0x2e,2,0x20,0,0,0x7d,0x20,0,0x1d,0x4c,1,0xe3,6,0x54};
static const uint8_t picture[] = {0,0,1,0x65,0x88,0x80};
static int emitted, damaged;
static void received(void *opaque, enum ts_stream st, const uint8_t *data, size_t n,
                     uint64_t ns, int64_t pts, bool bad) {
 (void)opaque; (void)data; (void)ns; (void)pts;
 assert(st==TS_VIDEO && n<=2*1024*1024); emitted++; damaged=bad;
}
int main(void) {
 assert(sps_is_4k30(sps,sizeof(sps)));
 assert(!sps_is_4k30(sps1080,sizeof(sps1080)));
 for(size_t n=0;n<20;n++) assert(!sps_is_4k30(sps,n));
 uint8_t wrong[sizeof(sps)]; memcpy(wrong,sps,sizeof(sps)); wrong[18]^=1;
 assert(!sps_is_4k30(wrong,sizeof(wrong)));
 memcpy(wrong,sps,sizeof(sps)); wrong[0]|=0x80; assert(!sps_is_4k30(wrong,sizeof(wrong)));
 uint8_t au[128]={0,0,0,1}; memcpy(au+4,sps,sizeof(sps));
 size_t n=4+sizeof(sps); memcpy(au+n,picture,sizeof(picture)); n+=sizeof(picture);
 struct h264_4k_guard g={0};
 assert(!h264_4k_accept(&g,picture,sizeof(picture),0));
 assert(!h264_4k_accept(&g,au,4+sizeof(sps),0)); /* headers do not advance PTS */
 assert(h264_4k_accept(&g,au,n,0));
 assert(h264_4k_accept(&g,picture,sizeof(picture),3003));
 assert(h264_4k_accept(&g,picture,sizeof(picture),9009));
 assert(h264_4k_accept(&g,picture,sizeof(picture),6006)); /* reordering */
 assert(!h264_4k_accept(&g,picture,sizeof(picture),6006)); /* duplicate */
 assert(!h264_4k_accept(&g,picture,sizeof(picture),9009)); /* needs fresh SPS */
 assert(h264_4k_accept(&g,au,n,0));
 assert(!h264_4k_accept(&g,picture,sizeof(picture),3600)); /* 25 fps */
 assert(!h264_4k_accept(&g,au,n,-1));
 assert(h264_4k_accept(&g,au,n,(INT64_C(1)<<33)-3003));
 assert(h264_4k_accept(&g,picture,sizeof(picture),0));
 /* Truncation/randomized inputs exercise all bounded bitreader branches. */
 unsigned seed=1;
 for(unsigned j=0;j<10000;j++) {
  uint8_t fuzz[128];
  for(size_t i=0;i<sizeof(fuzz);i++) {seed=seed*1664525+1013904223;fuzz[i]=(uint8_t)(seed>>24);}
  (void)sps_is_4k30(fuzz,j%sizeof(fuzz));
  memset(&g,0,sizeof(g)); (void)h264_4k_accept(&g,fuzz,j%sizeof(fuzz),j);
 }
 struct ts_demux d; ts_demux_init(&d,received,NULL);
 uint8_t chunk[4096]={0}; d.s[TS_VIDEO].in_pes=true;
 for(int i=0;i<512;i++) append(&d.s[TS_VIDEO],chunk,sizeof(chunk));
 assert(d.s[TS_VIDEO].len==2*1024*1024 && !d.s[TS_VIDEO].damaged);
 append(&d.s[TS_VIDEO],chunk,1); assert(d.s[TS_VIDEO].damaged);
 ts_demux_flush(&d,TS_VIDEO); assert(emitted==1 && damaged);
 ts_demux_free(&d);
 puts("4K SPS/PTS, malformed input and bounded PES checks passed");
}

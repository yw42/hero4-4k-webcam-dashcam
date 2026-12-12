// SPDX-License-Identifier: GPL-2.0
/* Linux host test: exercise the real handler without opening a gadget. */
#define main camera_main
#define ioctl mock_ioctl
#include "../src/h4uvc/h4uvc.c"
#undef main
#include <assert.h>
static int response;
int mock_ioctl(int fd, unsigned long request, ...) {
 (void)fd;
 if(request==UVCIOC_SEND_RESPONSE) {
  va_list ap; va_start(ap,request); response=va_arg(ap,struct uvc_request_data *)->length; va_end(ap);
  return 0;
 }
 errno=EIO; return -1;
}
int main(void) {
 struct uvc u={.fd=-1};
 struct uvc_request_data d={.length=-1};
 g_fourk=1; g_nframes=1; g_max_frame=2*1024*1024;
 fill_control(&u.probe);fill_control(&u.commit);
 struct usb_ctrlrequest setup={.bRequestType=USB_TYPE_CLASS|USB_RECIP_INTERFACE,
  .bRequest=UVC_SET_CUR,.wValue=UVC_VS_PROBE_CONTROL<<8,.wIndex=3};
 setup.wLength=25;handle_setup(&u,&setup);assert(response==-1 && !u.control);
 setup.wLength=60;handle_setup(&u,&setup);assert(response==-1 && !u.control);
 setup.wLength=26;handle_setup(&u,&setup);assert(response==26 && u.control==1);
 u.control=UVC_VS_COMMIT_CONTROL; handle_data(&u,&d); assert(response==-1 && !u.control && !u.streaming);
 for(int length=0;length<26;length++) {
  d.length=length;u.control=UVC_VS_PROBE_CONTROL;handle_data(&u,&d);assert(response==-1 && !u.control);
 }
 d.length=60;u.control=1;handle_data(&u,&d);assert(response==-1 && !u.control);
 struct uvc_streaming_control c; fill_control(&c);
 c.bFrameIndex=2;d.length=sizeof(c);memcpy(d.data,&c,sizeof(c));u.control=2;
 handle_data(&u,&d); assert(response==-1 && !u.streaming);
 c.bFrameIndex=1;c.dwFrameInterval=400000;memcpy(d.data,&c,sizeof(c));u.control=2;
 handle_data(&u,&d); assert(response==-1 && !u.streaming);
 u.control=1;handle_data(&u,&d);assert(u.probe.dwFrameInterval==333667 && u.probe.dwMaxVideoFrameSize==2*1024*1024);
 assert(u.probe.bFrameIndex==1);
 c.dwFrameInterval=333667;memcpy(d.data,&c,sizeof(c));u.control=2;
 handle_data(&u,&d);assert(!u.streaming); /* S_FMT failure must clean up */
 uint8_t src[]={0,0,1,0x67,0x64,0,0x33},dst[sizeof(src)];
 assert(copy_au(dst,sizeof(dst),src,sizeof(src))==sizeof(src) && !memcmp(src,dst,sizeof(src)));
 assert(copy_au(dst,sizeof(dst)-1,src,sizeof(src))==0);
 g_fourk=0;g_nframes=2;g_max_frame=512*1024;fill_control(&c);c.bFrameIndex=2;
 memcpy(d.data,&c,sizeof(c));u.control=1;handle_data(&u,&d);
 assert(u.probe.bFrameIndex==2 && u.probe.dwMaxVideoFrameSize==512*1024);
 /* Hardware VBUS unplug debounce state machine (3s continuous loss). */
 struct webcam_power pw={.seen_vbus=0,.lost_at=-1.0};
 assert(webcam_power_step(&pw,0,10.0)==0 && webcam_power_step(&pw,0,20.0)==0); /* never saw VBUS */
 assert(webcam_power_step(&pw,-1,25.0)==0); /* /dev/mem unavailable */
 assert(webcam_power_step(&pw,1,30.0)==0 && pw.seen_vbus==1);
 assert(webcam_power_step(&pw,0,31.0)==0); /* loss starts at 31.0 */
 assert(webcam_power_step(&pw,0,33.9)==0); /* < 3.0s */
 assert(webcam_power_step(&pw,1,33.95)==0 && pw.lost_at<0.0); /* bounce resets timer */
 assert(webcam_power_step(&pw,0,40.0)==0);
 assert(webcam_power_step(&pw,-1,42.0)==0 && pw.lost_at<0.0); /* unknown resets timer */
 assert(webcam_power_step(&pw,0,50.0)==0);
 assert(webcam_power_step(&pw,0,52.9)==0);
 assert(webcam_power_step(&pw,0,53.0)==1); /* >= 3.0s triggers safe power-off */
 puts("UVC control boundaries, 4K negotiation, VBUS unplug debounce and byte-preserving copy passed");
}

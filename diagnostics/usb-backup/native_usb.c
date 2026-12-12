/* GPL-2.0-or-later. Minimal IOKit transport for the audited backup loader.
 * No USBDeviceOpen, config-descriptor caching, reset, or SetConfiguration.
 * Apple's DeviceRequestTO API permits control requests without exclusive open.
 */
#include <libusb.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/usb/IOUSBLib.h>
#include <stdio.h>
#include <stdlib.h>

struct libusb_device_handle { IOUSBDeviceInterface182 **device; };

int libusb_init(libusb_context **ctx) {
    if (ctx) *ctx = NULL;
    setbuf(stdout, NULL);
    return 0;
}

int libusb_control_transfer(libusb_device_handle *h, uint8_t type, uint8_t request,
                            uint16_t value, uint16_t index, unsigned char *data,
                            uint16_t length, unsigned int timeout) {
    if (!h || !h->device) return LIBUSB_ERROR_NO_DEVICE;
    /* Permit only the existing loader's vendor protocol and descriptor check. */
    if (!((type == 0x80 && request == 6 && value == 0x100 && index == 0 && length == 18) ||
          (type == 0xc0 && request == 0 && length == 4) ||
          (type == 0x40 && request == 0 && value == 0 && index == 0)))
        return LIBUSB_ERROR_INVALID_PARAM;
    IOUSBDevRequestTO req = {0};
    req.bmRequestType = type; req.bRequest = request;
    req.wValue = value; req.wIndex = index; req.wLength = length;
    req.pData = data; req.noDataTimeout = timeout; req.completionTimeout = timeout;
    IOReturn r = (*h->device)->DeviceRequestTO(h->device, &req);
    if (r) {
        fprintf(stderr, "IOKit transfer failed: 0x%08x type=%02x request=%02x length=%u done=%u\n",
                r, type, request, length, (unsigned)req.wLenDone);
        return LIBUSB_ERROR_IO;
    }
    return (int)req.wLenDone;
}

void libusb_close(libusb_device_handle *h) {
    if (!h) return;
    if (h->device) (*h->device)->Release(h->device);
    free(h);
}

libusb_device_handle *libusb_open_device_with_vid_pid(libusb_context *ctx, uint16_t vid, uint16_t pid) {
    (void)ctx;
    if (vid != 0x4255 || pid != 9) return NULL;
    CFMutableDictionaryRef match = IOServiceMatching("IOUSBHostDevice");
    int vi = vid, pi = pid;
    CFNumberRef v = CFNumberCreate(NULL, kCFNumberIntType, &vi);
    CFNumberRef p = CFNumberCreate(NULL, kCFNumberIntType, &pi);
    CFDictionarySetValue(match, CFSTR("idVendor"), v);
    CFDictionarySetValue(match, CFSTR("idProduct"), p);
    CFRelease(v); CFRelease(p);
    io_iterator_t iter = 0;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, match, &iter)) return NULL;
    io_service_t service = IOIteratorNext(iter), other = IOIteratorNext(iter);
    IOObjectRelease(iter);
    if (!service || other) {
        if (service) IOObjectRelease(service);
        if (other) IOObjectRelease(other);
        fprintf(stderr, "Need exactly one HERO4 command-mode device\n");
        return NULL;
    }
    IOCFPlugInInterface **plugin = NULL;
    SInt32 score = 0;
    IOReturn r = IOCreatePlugInInterfaceForService(service, kIOUSBDeviceUserClientTypeID,
                                                  kIOCFPlugInInterfaceID, &plugin, &score);
    IOObjectRelease(service);
    if (r || !plugin) return NULL;
    libusb_device_handle *h = calloc(1, sizeof(*h));
    if (!h) { IODestroyPlugInInterface(plugin); return NULL; }
    HRESULT hr = (*plugin)->QueryInterface(plugin, CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID182),
                                           (LPVOID *)&h->device);
    IODestroyPlugInInterface(plugin);
    if (hr || !h->device) { libusb_close(h); return NULL; }
    unsigned char d[18] = {0};
    int n = libusb_control_transfer(h, 0x80, 6, 0x100, 0, d, 18, 3000);
    if (n != 18 || d[0] != 18 || d[1] != 1 || d[8] != 0x55 || d[9] != 0x42 || d[10] != 9 || d[11]) {
        libusb_close(h); return NULL;
    }
    puts("Native IOKit device descriptor verified; no USB reset/configuration requested");
    return h;
}

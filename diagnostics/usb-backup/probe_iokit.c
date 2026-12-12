/* Descriptor/DDR-clock probe; optional standard SET_CONFIGURATION(0).
 * No vendor writes, memory initialization, image loading, or NAND operations. */
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/usb/IOUSBLib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc > 2 || (argc == 2 && strcmp(argv[1], "--read-ddr-clock") &&
                     strcmp(argv[1], "--configure-zero-read"))) return 64;
    setbuf(stdout, NULL);
    printf("effective_uid=%u\n", (unsigned)geteuid());
    CFMutableDictionaryRef match = IOServiceMatching("IOUSBHostDevice");
    int vid = 0x4255, pid = 9;
    CFNumberRef v = CFNumberCreate(NULL, kCFNumberIntType, &vid);
    CFNumberRef p = CFNumberCreate(NULL, kCFNumberIntType, &pid);
    CFDictionarySetValue(match, CFSTR("idVendor"), v);
    CFDictionarySetValue(match, CFSTR("idProduct"), p);
    CFRelease(v); CFRelease(p);
    io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, match);
    if (!service) { puts("DEVICE_ABSENT"); return 2; }
    IOCFPlugInInterface **plugin = NULL;
    SInt32 score = 0;
    IOReturn r = IOCreatePlugInInterfaceForService(service, kIOUSBDeviceUserClientTypeID,
                                                  kIOCFPlugInInterfaceID, &plugin, &score);
    IOObjectRelease(service);
    printf("plugin=0x%08x\n", r);
    if (r || !plugin) return 3;
    IOUSBDeviceInterface182 **device = NULL;
    HRESULT hr = (*plugin)->QueryInterface(plugin, CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID182),
                                           (LPVOID *)&device);
    IODestroyPlugInInterface(plugin);
    printf("query=0x%08x\n", (unsigned)hr);
    if (hr || !device) return 4;
    unsigned char data[18] = {0};
    IOUSBDevRequestTO req = {0};
    req.bmRequestType = 0x80;
    req.bRequest = 6;
    req.wValue = 0x0100;
    req.wLength = sizeof(data);
    req.pData = data;
    req.noDataTimeout = 3000;
    req.completionTimeout = 3000;
    puts("Reading standard device descriptor without USBDeviceOpen");
    r = (*device)->DeviceRequestTO(device, &req);
    printf("request=0x%08x bytes=%u descriptor=", r, (unsigned)req.wLenDone);
    for (unsigned i = 0; i < sizeof(data); ++i) printf("%02x", data[i]);
    puts("");
    if (r || req.wLenDone != 18 || data[8] != 0x55 || data[9] != 0x42 || data[10] != 9 || data[11]) {
        (*device)->Release(device);
        return 5;
    }
    puts("CONTROL_READ_OK");
    if (argc == 2 && !strcmp(argv[1], "--configure-zero-read")) {
        IOUSBDevRequestTO config = {0};
        config.bmRequestType = 0;
        config.bRequest = 9;
        config.noDataTimeout = 3000;
        config.completionTimeout = 3000;
        puts("Requesting standard SET_CONFIGURATION(0), USB state only");
        r = (*device)->DeviceRequestTO(device, &config);
        printf("set_configuration_zero=0x%08x\n", r);
        if (r) { (*device)->Release(device); return 7; }
    }
    /* 0x701702b0 is the first HERO4 DDR clock configuration register in
       the audited upstream init sequence, not NAND data/status MMIO. */
    req.bmRequestType = argc == 2 ? 0xc0 : 0x80;
    req.bRequest = argc == 2 ? 0 : 6;
    req.wValue = argc == 2 ? 0x7017 : 0x0200;
    req.wIndex = argc == 2 ? 0x02b0 : 0;
    req.wLength = argc == 2 ? 4 : 9;
    req.wLenDone = 0;
    puts(argc == 2 ? "Reading fixed DDR clock register 0x701702b0" : "Reading configuration descriptor header");
    r = (*device)->DeviceRequestTO(device, &req);
    printf("secondary_request=0x%08x bytes=%u\n", r, (unsigned)req.wLenDone);
    if (!r && req.wLenDone == req.wLength) {
        printf("secondary_data=");
        for (unsigned i = 0; i < req.wLenDone; ++i) printf("%02x", data[i]);
        puts("");
    }
    (*device)->Release(device);
    return r || req.wLenDone != req.wLength ? 6 : 0;
}

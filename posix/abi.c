/* SPDX-License-Identifier: LGPL-3.0-only
 * The J2534 04.04 exports on Linux, Android and macOS: every "unsigned long" of the API is 32 bits,
 * as on Windows and as hosts such as Tech3Win and OpenVehicleDiag expect.  OpenVCX's own
 * PassThru functions are built as ovx_PassThru* with the platform's long and called from
 * here.  pName is the port: a tty path, "usbfd:<fd>" from Android's UsbManager, or
 * "tcp:[<ip>[:port]]" for a VCX SE. */
#include "rename.h"
#include "j2534.h"
#include "rename_undef.h"

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#endif

#define EXPORT __attribute__((visibility("default")))

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved);

typedef struct {
    uint32_t ProtocolID, RxStatus, TxFlags, Timestamp, DataSize, ExtraDataIndex;
    uint8_t Data[4128];
} msg32;
typedef struct { uint32_t Parameter, Value; } sconfig32;
typedef struct { uint32_t NumOfParams; sconfig32 *ConfigPtr; } sconfig_list32;
typedef struct { uint32_t NumOfBytes; uint8_t *BytePtr; } sbyte_array32;

static char port_name[MAX_PATH];

#ifdef __APPLE__
/* The /dev/cu.* name of a USB serial port by its USB ids, NULL without one. */
static long usb_id(io_object_t port, CFStringRef key)
{
    long v = -1;
    CFTypeRef n = IORegistryEntrySearchCFProperty(port, kIOServicePlane, key, NULL,
        kIORegistryIterateRecursively | kIORegistryIterateParents);
    if (n && CFGetTypeID(n) == CFNumberGetTypeID())
        CFNumberGetValue(n, kCFNumberLongType, &v);
    if (n)
        CFRelease(n);
    return v;
}

static const char *usb_port(long vid, long pid)
{
    static char path[300];
    io_iterator_t it;
    if (IOServiceGetMatchingServices(0, IOServiceMatching("IOSerialBSDClient"), &it))
        return NULL;
    bool found = false;
    for (io_object_t s; !found && (s = IOIteratorNext(it)); IOObjectRelease(s)) {
        if (usb_id(s, CFSTR("idVendor")) != vid || usb_id(s, CFSTR("idProduct")) != pid)
            continue;
        CFTypeRef v = IORegistryEntryCreateCFProperty(s, CFSTR("IOCalloutDevice"), NULL, 0);
        found = v && CFStringGetCString(v, path, sizeof path, kCFStringEncodingUTF8);
        if (v)
            CFRelease(v);
    }
    IOObjectRelease(it);
    return found ? path : NULL;
}
#endif

const char *vcx_posix_port(void)
{
    const char *env = getenv("VCX_NANO_PORT");
    if (port_name[0])
        return port_name;
    if (env && *env)
        return env;
#ifdef __APPLE__
    const char *found = usb_port(0x1A86, 0x55D3); /* CH343 */
    if (!found)
        found = usb_port(0x0403, 0x6001); /* FT232R, which a KKL cable can be too */
    if (found)
        return found;
#endif
    return "/dev/ttyACM0";
}

static void from32(PASSTHRU_MSG *m, const msg32 *s)
{
    m->ProtocolID = s->ProtocolID;
    m->RxStatus = s->RxStatus;
    m->TxFlags = s->TxFlags;
    m->Timestamp = s->Timestamp;
    m->DataSize = s->DataSize < sizeof m->Data ? s->DataSize : sizeof m->Data;
    m->ExtraDataIndex = s->ExtraDataIndex;
    memcpy(m->Data, s->Data, m->DataSize);
}

static void to32(msg32 *d, const PASSTHRU_MSG *m)
{
    d->ProtocolID = (uint32_t)m->ProtocolID;
    d->RxStatus = (uint32_t)m->RxStatus;
    d->TxFlags = (uint32_t)m->TxFlags;
    d->Timestamp = (uint32_t)m->Timestamp;
    d->DataSize = (uint32_t)(m->DataSize < sizeof d->Data ? m->DataSize : sizeof d->Data);
    d->ExtraDataIndex = (uint32_t)m->ExtraDataIndex;
    memcpy(d->Data, m->Data, d->DataSize);
}

static PASSTHRU_MSG *one(PASSTHRU_MSG *m, const msg32 *s)
{
    if (!s)
        return NULL;
    from32(m, s);
    return m;
}

EXPORT int32_t PassThruOpen(void *pName, uint32_t *pDeviceID)
{
    const char *name = pName;
    snprintf(port_name, sizeof port_name, "%s", name && *name ? name : "");
    unsigned long id = 0;
    long rc = ovx_PassThruOpen(pName, pDeviceID ? &id : NULL);
    /* the port runs on its own duplicate: discovery opens it once per pass */
    if (!strncmp(port_name, "usbfd:", 6))
        close(atoi(port_name + 6));
    if (pDeviceID)
        *pDeviceID = (uint32_t)id;
    return (int32_t)rc;
}

EXPORT int32_t PassThruClose(uint32_t DeviceID)
{
    return (int32_t)ovx_PassThruClose(DeviceID);
}

EXPORT int32_t PassThruConnect(uint32_t DeviceID, uint32_t ProtocolID, uint32_t Flags,
                               uint32_t BaudRate, uint32_t *pChannelID)
{
    unsigned long ch = 0;
    long rc = ovx_PassThruConnect(DeviceID, ProtocolID, Flags, BaudRate, pChannelID ? &ch : NULL);
    if (pChannelID)
        *pChannelID = (uint32_t)ch;
    return (int32_t)rc;
}

EXPORT int32_t PassThruDisconnect(uint32_t ChannelID)
{
    return (int32_t)ovx_PassThruDisconnect(ChannelID);
}

EXPORT int32_t PassThruReadMsgs(uint32_t ChannelID, msg32 *pMsg, uint32_t *pNumMsgs,
                                uint32_t Timeout)
{
    if (!pMsg || !pNumMsgs)
        return (int32_t)ovx_PassThruReadMsgs(ChannelID, NULL, NULL, Timeout);
    unsigned long n = *pNumMsgs;
    PASSTHRU_MSG *m = n ? calloc(n, sizeof *m) : NULL;
    if (n && !m)
        return ERR_FAILED;
    long rc = ovx_PassThruReadMsgs(ChannelID, m, &n, Timeout);
    for (unsigned long i = 0; i < n && i < *pNumMsgs; i++)
        to32(&pMsg[i], &m[i]);
    *pNumMsgs = (uint32_t)n;
    free(m);
    return (int32_t)rc;
}

EXPORT int32_t PassThruWriteMsgs(uint32_t ChannelID, msg32 *pMsg, uint32_t *pNumMsgs,
                                 uint32_t Timeout)
{
    if (!pMsg || !pNumMsgs)
        return (int32_t)ovx_PassThruWriteMsgs(ChannelID, NULL, NULL, Timeout);
    unsigned long n = *pNumMsgs;
    PASSTHRU_MSG *m = n ? calloc(n, sizeof *m) : NULL;
    if (n && !m)
        return ERR_FAILED;
    for (unsigned long i = 0; i < n; i++)
        from32(&m[i], &pMsg[i]);
    long rc = ovx_PassThruWriteMsgs(ChannelID, m, &n, Timeout);
    *pNumMsgs = (uint32_t)n;
    free(m);
    return (int32_t)rc;
}

EXPORT int32_t PassThruStartPeriodicMsg(uint32_t ChannelID, msg32 *pMsg, uint32_t *pMsgID,
                                        uint32_t TimeInterval)
{
    PASSTHRU_MSG m;
    unsigned long id = 0;
    long rc = ovx_PassThruStartPeriodicMsg(ChannelID, one(&m, pMsg), pMsgID ? &id : NULL,
                                           TimeInterval);
    if (pMsgID)
        *pMsgID = (uint32_t)id;
    return (int32_t)rc;
}

EXPORT int32_t PassThruStopPeriodicMsg(uint32_t ChannelID, uint32_t MsgID)
{
    return (int32_t)ovx_PassThruStopPeriodicMsg(ChannelID, MsgID);
}

EXPORT int32_t PassThruStartMsgFilter(uint32_t ChannelID, uint32_t FilterType, msg32 *pMaskMsg,
                                      msg32 *pPatternMsg, msg32 *pFlowControlMsg,
                                      uint32_t *pFilterID)
{
    PASSTHRU_MSG mask, pattern, flow;
    unsigned long id = 0;
    long rc = ovx_PassThruStartMsgFilter(ChannelID, FilterType, one(&mask, pMaskMsg),
                                         one(&pattern, pPatternMsg), one(&flow, pFlowControlMsg),
                                         pFilterID ? &id : NULL);
    if (pFilterID)
        *pFilterID = (uint32_t)id;
    return (int32_t)rc;
}

EXPORT int32_t PassThruStopMsgFilter(uint32_t ChannelID, uint32_t FilterID)
{
    return (int32_t)ovx_PassThruStopMsgFilter(ChannelID, FilterID);
}

EXPORT int32_t PassThruSetProgrammingVoltage(uint32_t DeviceID, uint32_t PinNumber,
                                             uint32_t Voltage)
{
    return (int32_t)ovx_PassThruSetProgrammingVoltage(DeviceID, PinNumber, Voltage);
}

EXPORT int32_t PassThruReadVersion(uint32_t DeviceID, char *pFirmwareVersion, char *pDllVersion,
                                   char *pApiVersion)
{
    return (int32_t)ovx_PassThruReadVersion(DeviceID, pFirmwareVersion, pDllVersion, pApiVersion);
}

EXPORT int32_t PassThruGetLastError(char *pErrorDescription)
{
    return (int32_t)ovx_PassThruGetLastError(pErrorDescription);
}

static int32_t ioctl_config(uint32_t ch, uint32_t id, sconfig_list32 *in)
{
    if (!in || (in->NumOfParams && !in->ConfigPtr))
        return (int32_t)ovx_PassThruIoctl(ch, id, NULL, NULL);
    SCONFIG *c = calloc(in->NumOfParams ? in->NumOfParams : 1, sizeof *c);
    if (!c)
        return ERR_FAILED;
    for (uint32_t i = 0; i < in->NumOfParams; i++) {
        c[i].Parameter = in->ConfigPtr[i].Parameter;
        c[i].Value = in->ConfigPtr[i].Value;
    }
    SCONFIG_LIST l = { in->NumOfParams, c };
    long rc = ovx_PassThruIoctl(ch, id, &l, NULL);
    for (uint32_t i = 0; i < in->NumOfParams; i++)
        in->ConfigPtr[i].Value = (uint32_t)c[i].Value;
    free(c);
    return (int32_t)rc;
}

EXPORT int32_t PassThruIoctl(uint32_t ChannelID, uint32_t IoctlID, void *pInput, void *pOutput)
{
    switch (IoctlID) {
    case J2534_IOCTL_GET_CONFIG:
    case J2534_IOCTL_SET_CONFIG:
        return ioctl_config(ChannelID, IoctlID, pInput);
    case J2534_IOCTL_READ_VBATT:
    case J2534_IOCTL_READ_PROG_VOLTAGE: {
        unsigned long v = 0;
        long rc = ovx_PassThruIoctl(ChannelID, IoctlID, pInput, pOutput ? &v : NULL);
        if (pOutput)
            *(uint32_t *)pOutput = (uint32_t)v;
        return (int32_t)rc;
    }
    case J2534_IOCTL_FIVE_BAUD_INIT:
    case J2534_IOCTL_ADD_TO_FUNCT_MSG_LOOKUP_TABLE:
    case J2534_IOCTL_DELETE_FROM_FUNCT_MSG_LOOKUP_TBL: {
        sbyte_array32 *in = pInput, *out = pOutput;
        SBYTE_ARRAY i = { in ? in->NumOfBytes : 0, in ? in->BytePtr : NULL };
        SBYTE_ARRAY o = { out ? out->NumOfBytes : 0, out ? out->BytePtr : NULL };
        long rc = ovx_PassThruIoctl(ChannelID, IoctlID, in ? &i : NULL, out ? &o : NULL);
        if (out)
            out->NumOfBytes = (uint32_t)o.NumOfBytes;
        return (int32_t)rc;
    }
    case J2534_IOCTL_FAST_INIT: {
        PASSTHRU_MSG i, o;
        memset(&o, 0, sizeof o);
        long rc = ovx_PassThruIoctl(ChannelID, IoctlID, one(&i, pInput), pOutput ? &o : NULL);
        if (pOutput)
            to32(pOutput, &o);
        return (int32_t)rc;
    }
    case 0x8004: /* the repeat ioctls OpenVCX added for Honda HDS take native structs */
    case 0x8005:
    case 0x8006:
        return ERR_INVALID_IOCTL_ID;
    default:
        return (int32_t)ovx_PassThruIoctl(ChannelID, IoctlID, pInput, pOutput);
    }
}

__attribute__((constructor)) static void loaded(void)
{
    DllMain((HINSTANCE)(void *)loaded, DLL_PROCESS_ATTACH, NULL);
}

/* Once its threads run OpenVCX pins the library, so this is process exit: a non-NULL
 * reserved, as Windows passes then, skips the device cleanup. */
__attribute__((destructor)) static void unloaded(void)
{
    DllMain((HINSTANCE)(void *)loaded, DLL_PROCESS_DETACH, (LPVOID)1);
}

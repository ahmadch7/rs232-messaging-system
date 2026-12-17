/*  portlist.cpp - COM port list from Windows' device manager (see portlist.h)
 *  Owner: Ahmad
 *
 *  How it works:
 *    1. SetupAPI lists every device Windows knows. A device is a serial port when its registry
 *       key has a "PortName" value such as "COM6" (that is where Device Manager gets the number).
 *    2. Pass 1 asks only for devices that are plugged in right now (DIGCF_PRESENT), over all
 *       device classes, because com0com puts its ports in its own class, not under "Ports".
 *    3. Pass 2 asks the "Ports" class without DIGCF_PRESENT, which adds USB adapters Windows has
 *       seen before but that are unplugged now. Those are the "not plugged in" entries.
 *    4. The old registry list (SERIALCOMM) is merged in last, in case a driver skips step 1.
 *  Reading the device list needs no administrator rights.
 */
#include "comms/portlist.h"

#include <windows.h>
#include <setupapi.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _MSC_VER
#pragma comment(lib, "setupapi.lib")
#endif

// Device Manager's "Ports (COM & LPT)" class. Written out here so no initguid.h tricks are needed.
static const GUID CLASS_PORTS = { 0x4d36e978, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };

static bool startsWithNoCase(const char* s, const char* prefix)
{
    for (; *prefix; s++, prefix++)
        if (toupper((unsigned char)*s) != toupper((unsigned char)*prefix)) return false;
    return true;
}

static bool containsNoCase(const char* s, const char* part)
{
    for (; *s; s++)
        if (startsWithNoCase(s, part)) return true;
    return false;
}

static int comNumber(const char* name)   // "COM12" -> 12, anything else -> 0
{
    return startsWithNoCase(name, "COM") && isdigit((unsigned char)name[3]) ? atoi(name + 3) : 0;
}

bool portNameFromText(const char* text, char* out, int cap)
{
    while (*text == ' ') text++;
    if (!startsWithNoCase(text, "COM") || !isdigit((unsigned char)text[3])) return false;
    int n = atoi(text + 3);
    if (n < 1 || n > 255) return false;
    snprintf(out, (size_t)cap, "COM%d", n);
    return true;
}

int portFind(const PortInfo* list, int n, const char* name)
{
    char want[16];
    if (!portNameFromText(name, want, sizeof want)) return -1;
    for (int i = 0; i < n; i++)
        if (strcmp(list[i].name, want) == 0) return i;
    return -1;
}

const char* portKindText(int kind)
{
    switch (kind) {
    case PORT_KIND_USB:       return "USB serial";
    case PORT_KIND_BUILTIN:   return "built-in port";
    case PORT_KIND_VIRTUAL:   return "com0com virtual port";
    case PORT_KIND_BLUETOOTH: return "Bluetooth link";
    default:                  return "serial port";
    }
}

void portLabel(const PortInfo* p, char* out, int cap)
{
    char extra[64] = "";
    if (!p->present)                 snprintf(extra, sizeof extra, " (%s%snot plugged in)", p->chip, p->chip[0] ? ", " : "");
    else if (p->busy == PORT_IN_USE) snprintf(extra, sizeof extra, " (%s%sin use)", p->chip, p->chip[0] ? ", " : "");
    else if (p->chip[0])             snprintf(extra, sizeof extra, " (%s)", p->chip);
    snprintf(out, (size_t)cap, "%s  -  %s%s", p->name, p->description, extra);
}

// The chip on a USB adapter, from the vendor ID in its hardware ID ("USB\VID_0403&PID_6001").
static void chipFromHardwareId(const char* hwid, char* out, int cap)
{
    static const struct { const char* vid; const char* name; } VENDORS[] = {
        { "0403", "FTDI" },              { "067B", "Prolific" },     { "10C4", "Silicon Labs" },
        { "1A86", "WCH CH340" },         { "2341", "Arduino" },      { "0483", "STMicroelectronics" },
        { "303A", "Espressif" },         { "239A", "Adafruit" },     { "04D8", "Microchip" },
    };
    out[0] = 0;
    const char* v = hwid;
    while (*v && !startsWithNoCase(v, "VID_")) v++;
    if (!*v) return;
    for (size_t i = 0; i < sizeof VENDORS / sizeof VENDORS[0]; i++)
        if (startsWithNoCase(v + 4, VENDORS[i].vid)) { snprintf(out, (size_t)cap, "%s", VENDORS[i].name); return; }
}

static bool getProperty(HDEVINFO set, SP_DEVINFO_DATA* dev, DWORD prop, char* out, DWORD cap)
{
    out[0] = 0;
    DWORD type = 0;
    if (!SetupDiGetDeviceRegistryPropertyA(set, dev, prop, &type, (BYTE*)out, cap - 1, NULL)) return false;
    out[cap - 1] = 0;
    return out[0] != 0;   // REG_MULTI_SZ (hardware IDs): the first string is the one we want
}

static bool readPortName(HDEVINFO set, SP_DEVINFO_DATA* dev, char* out, int cap)
{
    HKEY key = SetupDiOpenDevRegKey(set, dev, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_QUERY_VALUE);
    if (key == INVALID_HANDLE_VALUE) return false;
    char value[32] = "";
    DWORD size = sizeof(value) - 1, type = 0;
    LONG rc = RegQueryValueExA(key, "PortName", NULL, &type, (BYTE*)value, &size);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS || type != REG_SZ) return false;
    return comNumber(value) > 0 && portNameFromText(value, out, cap);   // skips LPT1 and friends
}

static void fillFromDevice(HDEVINFO set, SP_DEVINFO_DATA* dev, PortInfo* p)
{
    char friendly[160], hwid[256], enumerator[64];
    if (!getProperty(set, dev, SPDRP_FRIENDLYNAME, friendly, sizeof friendly))
        getProperty(set, dev, SPDRP_DEVICEDESC, friendly, sizeof friendly);
    getProperty(set, dev, SPDRP_HARDWAREID, hwid, sizeof hwid);
    getProperty(set, dev, SPDRP_ENUMERATOR_NAME, enumerator, sizeof enumerator);

    // "USB Serial Port (COM6)" -> "USB Serial Port"; the number is shown separately
    char* cut = strstr(friendly, " (COM");
    if (cut) *cut = 0;
    snprintf(p->description, sizeof p->description, "%s", friendly[0] ? friendly : "Serial port");

    if (containsNoCase(hwid, "com0com") || containsNoCase(friendly, "com0com"))       p->kind = PORT_KIND_VIRTUAL;
    else if (startsWithNoCase(enumerator, "BTHENUM") || containsNoCase(hwid, "BTHENUM")) p->kind = PORT_KIND_BLUETOOTH;
    else if (startsWithNoCase(enumerator, "USB") || startsWithNoCase(enumerator, "FTDIBUS") ||
             containsNoCase(hwid, "VID_"))                                               p->kind = PORT_KIND_USB;
    else if (startsWithNoCase(enumerator, "ACPI") || startsWithNoCase(enumerator, "PCI")) p->kind = PORT_KIND_BUILTIN;
    else                                                                                 p->kind = PORT_KIND_OTHER;
    chipFromHardwareId(hwid, p->chip, sizeof p->chip);
}

static int scanDevices(PortInfo* out, int n, int max, const GUID* cls, DWORD flags, bool present)
{
    HDEVINFO set = SetupDiGetClassDevsA(cls, NULL, NULL, flags);
    if (set == INVALID_HANDLE_VALUE) return n;
    SP_DEVINFO_DATA dev;
    dev.cbSize = sizeof(dev);
    for (DWORD i = 0; n < max && SetupDiEnumDeviceInfo(set, i, &dev); i++) {
        char name[16];
        if (!readPortName(set, &dev, name, sizeof name)) continue;
        if (portFind(out, n, name) >= 0) continue;            // already listed (plugged-in copy wins)
        PortInfo p;
        memset(&p, 0, sizeof p);
        snprintf(p.name, sizeof p.name, "%s", name);
        p.present = present;
        p.busy = PORT_BUSY_UNKNOWN;
        fillFromDevice(set, &dev, &p);
        // Unplugged built-in or Bluetooth ports are old leftovers, not something to pick
        if (!present && p.kind != PORT_KIND_USB) continue;
        out[n++] = p;
    }
    SetupDiDestroyDeviceInfoList(set);
    return n;
}

// Ports in the old registry list that SetupAPI did not report (some virtual drivers).
static int scanRegistry(PortInfo* out, int n, int max)
{
    HKEY key;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &key) != ERROR_SUCCESS) return n;
    for (DWORD i = 0; n < max; i++) {
        char device[256], data[32];
        DWORD deviceLen = sizeof(device), dataLen = sizeof(data) - 1, type;
        if (RegEnumValueA(key, i, device, &deviceLen, NULL, &type, (BYTE*)data, &dataLen) != ERROR_SUCCESS) break;
        data[dataLen] = 0;
        char name[16];
        if (type != REG_SZ || !portNameFromText(data, name, sizeof name) || portFind(out, n, name) >= 0) continue;
        PortInfo* p = &out[n++];
        memset(p, 0, sizeof *p);
        snprintf(p->name, sizeof p->name, "%s", name);
        p->present = true;
        p->busy = PORT_BUSY_UNKNOWN;
        p->kind = containsNoCase(device, "com0com") ? PORT_KIND_VIRTUAL : PORT_KIND_OTHER;
        snprintf(p->description, sizeof p->description, "%s",
                 p->kind == PORT_KIND_VIRTUAL ? "com0com virtual port" : "Serial port");
    }
    RegCloseKey(key);
    return n;
}

// Opening the port without sharing fails with "access denied" when another program has it.
// (Never called for Bluetooth ports by the GUI: they try to connect when opened.)
int portCheckBusy(const char* name)
{
    char path[32];
    snprintf(path, sizeof path, "\\\\.\\%s", name);
    HANDLE h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); return PORT_FREE; }
    return GetLastError() == ERROR_ACCESS_DENIED ? PORT_IN_USE : PORT_BUSY_UNKNOWN;
}

static int sortKey(const PortInfo* p)
{
    static const int KIND_ORDER[] = { 0, 1, 2, 4, 3 };   // USB, built-in, virtual, Bluetooth, other
    return (p->present ? 0 : 100000) + KIND_ORDER[p->kind] * 1000 + comNumber(p->name);
}

static int comparePorts(const void* a, const void* b)
{
    return sortKey((const PortInfo*)a) - sortKey((const PortInfo*)b);
}

int portListScan(PortInfo* out, int max)
{
    int n = 0;
    n = scanDevices(out, n, max, NULL, DIGCF_ALLCLASSES | DIGCF_PRESENT, true);
    n = scanRegistry(out, n, max);
    n = scanDevices(out, n, max, &CLASS_PORTS, 0, false);
    qsort(out, (size_t)n, sizeof(PortInfo), comparePorts);
    return n;
}

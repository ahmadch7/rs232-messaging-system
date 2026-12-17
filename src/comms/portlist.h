/*  portlist.h - which COM ports this PC has, read from the same list Device Manager shows
 *  Owner: Ahmad
 *
 *  The old list (registry HARDWARE\DEVICEMAP\SERIALCOMM) only gave names like "COM6". This one
 *  asks Windows' device manager (SetupAPI, no admin rights needed) for every serial port, so each
 *  port comes with:
 *    - its Device Manager name     "USB Serial Port", "Communications Port", "com0com - ..."
 *    - what kind of port it is     USB adapter / built-in / virtual (com0com) / Bluetooth
 *    - the adapter chip            FTDI, Prolific, Silicon Labs, WCH (from the USB vendor ID)
 *    - plugged in or not           USB adapters Windows has seen before but are unplugged now
 *                                  are listed too, marked "not plugged in"
 *    - busy or free                another program (e.g. a second cms.exe) has it open
 *
 *  What it can NOT tell: whether the RS-232 cable between the two PCs is connected. Our cable
 *  only has TX, RX and ground, so nothing changes electrically when the far end is unplugged.
 *  "Who is online?" on the Messages page is the test for the cable.
 */
#ifndef PORTLIST_H
#define PORTLIST_H

#define PORTLIST_MAX 32

enum PortKind {
    PORT_KIND_USB = 0,      // USB-to-RS232 adapter (what the lab uses)
    PORT_KIND_BUILTIN,      // a real 9-pin port on the motherboard
    PORT_KIND_VIRTUAL,      // com0com pair, for testing on one PC
    PORT_KIND_BLUETOOTH,    // Bluetooth serial link, not a cable: do not pick it
    PORT_KIND_OTHER
};

enum PortBusy { PORT_BUSY_UNKNOWN = -1, PORT_FREE = 0, PORT_IN_USE = 1 };

struct PortInfo {
    char name[16];          // "COM6"
    char description[96];   // Device Manager name without the "(COM6)" part
    char chip[32];          // "FTDI", "Prolific", ... or "" when unknown
    int  kind;              // PortKind
    bool present;           // plugged in right now
    int  busy;              // PortBusy: PORT_BUSY_UNKNOWN until portCheckBusy() is asked
};

// Fills out[] (sorted: plugged-in USB adapters first, then the rest, unplugged ones last) and
// returns how many. Only reads the device list: no port is opened.
int  portListScan(PortInfo* out, int max);

// Opens the port for a moment to see whether another program (a second cms.exe, PuTTY, the
// Arduino IDE...) has it. Only call it for the port the user picked: opening a port can reset
// boards like an Arduino, and Bluetooth ports can hang for seconds. Returns a PortBusy value.
int  portCheckBusy(const char* name);

// "COM6  -  USB Serial Port (FTDI)" or "COM6  -  USB Serial Port (not plugged in)"
void portLabel(const PortInfo* p, char* out, int cap);

const char* portKindText(int kind);   // "USB adapter", "built-in port", ...

// Index of the port called name ("com6" works too) in list, or -1.
int  portFind(const PortInfo* list, int n, const char* name);

// Takes what is shown in the port box ("COM6  -  USB Serial Port (FTDI)" or "com6") and gives
// back just the port name in capitals ("COM6"). False when it does not start with COM + number.
bool portNameFromText(const char* text, char* out, int cap);

#endif

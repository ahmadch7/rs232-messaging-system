/*  comms.cpp - RS-232 messaging layer
 *  Owner: Ahmad
 *
 *  Message boundary (for now): every text is sent WITH its '\0' terminator, so the receiver
 *  can split several messages that arrive in one read. In checkpoint 3 this is replaced by a
 *  frame header that carries the message length.
 */
#include "comms/comms.h"
#include "comms/portlist.h"
#include "comms/rs232.h"
#include "comms/frame.h"
#include "comms/codec.h"
#include "comms/crypt.h"
#include <windows.h>
#include <conio.h>      // _kbhit(), _getch() - "was a key pressed?"
#include <stdio.h>
#include <string.h>

// ---------------------------------------------------------------------------------------
// Settings. Defaults match a com0com pair renamed to COM5 <-> COM6 (see docs/BUILD_AND_RUN.md).
// ---------------------------------------------------------------------------------------
static char g_txPort[16] = "COM5";
static char g_rxPort[16] = "COM6";
static int  g_baudRate   = 9600;
static int  g_stationId  = 1;
static bool g_headersOn  = true;
static unsigned g_nextMsgId = 1;     // counts up with every message this station sends
static int  g_compression = CODEC_RLE;
static bool g_errorCorrection = true;
static int  g_crypt = CRYPT_NONE;     // CRYPT_NONE, CRYPT_XOR or CRYPT_VIGENERE (comms/crypt.h)
static int  g_key = 0x5A;              // XOR key
static char g_password[CRYPT_MAX_PASSWORD + 1] = "cms-demo"; // Vigenere key (demo default; set your own in Settings)
static const int DATA_BITS = 8;

static const int VALID_BAUD[] = { 1200, 2400, 4800, 9600, 14400, 19200, 38400, 57600, 115200,
                                   230400, 460800, 921600 };   // last three: FTDI adapters (not the PC's own COM1)

const char* commsGetTxPort(void)   { return g_txPort; }
const char* commsGetRxPort(void)   { return g_rxPort; }
int         commsGetBaudRate(void) { return g_baudRate; }

// Copies a port name and makes it upper case ("com5" -> "COM5")
static void setPortName(char* dest, size_t destSize, const char* src)
{
    size_t i = 0;
    for (; src[i] != '\0' && i < destSize - 1; i++) {
        char c = src[i];
        dest[i] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
    }
    dest[i] = '\0';
}

void commsSetTxPort(const char* portName) { setPortName(g_txPort, sizeof(g_txPort), portName); }
void commsSetRxPort(const char* portName) { setPortName(g_rxPort, sizeof(g_rxPort), portName); }

bool commsSetBaudRate(int baudRate)
{
    for (size_t i = 0; i < sizeof(VALID_BAUD) / sizeof(VALID_BAUD[0]); i++) {
        if (VALID_BAUD[i] == baudRate) {
            g_baudRate = baudRate;
            return true;
        }
    }
    return false;
}

int  commsGetStationId(void) { return g_stationId; }
int  commsGetCompression(void)         { return g_compression; }
bool commsSetCompression(int method)   { if (!codecAvailable(method)) return false; g_compression = method; return true; }
bool commsGetErrorCorrection(void)     { return g_errorCorrection; }
void commsSetErrorCorrection(bool on)  { g_errorCorrection = on; }
static char g_stationName[24] = "";
const char* commsGetStationName(void) { return g_stationName; }

bool commsSetStationName(const char* name)
{
    char t[24];
    int n = 0;
    while (*name == ' ') name++;
    for (const char* p = name; *p && n < 20; p++) {
        unsigned char c = (unsigned char)*p;
        if (c < 32 || c > 126 || c == ';' || c == '=' || c == '#') return false;   // keeps the wire format simple
        t[n++] = (char)c;
    }
    while (n > 0 && t[n - 1] == ' ') n--;
    t[n] = '\0';
    snprintf(g_stationName, sizeof g_stationName, "%s", t);
    return true;
}

static bool g_relay = false;
bool commsGetRelay(void)               { return g_relay; }
void commsSetRelay(bool on)            { g_relay = on; }

bool commsWriteOut(void* rxHandle, const char* rxPortName, const void* data, unsigned long n)
{
    HANDLE* rx = (HANDLE*)rxHandle;
    if (rx && *rx != INVALID_HANDLE_VALUE && _stricmp(g_txPort, rxPortName) == 0) {   // one cable: same port both ways
        bool ok = outputToPort(rx, (LPCVOID)data, (DWORD)n) == (DWORD)n;
        drainTx(rx);
        return ok;
    }
    HANDLE tx = INVALID_HANDLE_VALUE;                                    // separate Tx port
    if (!initPortQuiet(&tx, g_txPort, g_baudRate, DATA_BITS, 1000)) return false;
    bool ok = outputToPort(&tx, (LPCVOID)data, (DWORD)n) == (DWORD)n;
    drainTx(&tx);
    closePort(&tx);
    return ok;
}

bool commsGetEncryption(void)          { return g_crypt != CRYPT_NONE; }
void commsSetEncryption(bool on)       { g_crypt = on ? (g_crypt != CRYPT_NONE ? g_crypt : CRYPT_XOR) : CRYPT_NONE; }
int  commsGetCryptMethod(void)         { return g_crypt; }
bool commsSetCryptMethod(int method)   { if (method < 0 || method >= CRYPT_COUNT) return false; g_crypt = method; return true; }
const char* commsGetPassword(void)     { return g_password; }
bool commsSetPassword(const char* p)
{
    size_t n = p ? strlen(p) : 0;
    if (n < 1 || n > CRYPT_MAX_PASSWORD) return false;
    for (size_t i = 0; i < n; i++)            // typeable characters; no '#' (starts a comment in cms.cfg)
        if ((unsigned char)p[i] < 32 || (unsigned char)p[i] > 126 || p[i] == '#') return false;
    if (p[0] == ' ' || p[n - 1] == ' ') return false;   // cms.cfg trims spaces at the ends
    snprintf(g_password, sizeof g_password, "%s", p);
    return true;
}
int  commsGetKey(void)                 { return g_key; }
bool commsSetKey(int key)              { if (key < 1 || key > 255) return false; g_key = key; return true; }
bool commsGetHeadersOn(void) { return g_headersOn; }
void commsSetHeadersOn(bool on) { g_headersOn = on; }

bool commsSetStationId(int id)
{
    if (id < FRAME_MIN_ID || id > FRAME_MAX_ID) return false;
    g_stationId = id;
    return true;
}

void commsPrintSettings(void)
{
    printf("  This station ID    : %d\n", g_stationId);
    printf("  Headers            : %s\n", g_headersOn ? "ON (frames with IDs and CRC)" : "OFF (plain text, diagnostics only)");
    printf("  Compression        : %s (recordings and files)\n", codecName(g_compression));
    printf("  Name shown to others: %s\n", g_stationName[0] ? g_stationName : "(none - others see only the number)");
    printf("  Relay mode         : %s (pass on frames for other stations, for a ring of stations)\n", g_relay ? "ON" : "off");
    {
        int ids[FRAME_MAX_EXTRA], n = frameGetExtraIds(ids, FRAME_MAX_EXTRA);
        printf("  Also answers to    : ");
        if (!n) printf("no other addresses (cms.cfg also_ids=5,7 adds some)");
        for (int i = 0; i < n; i++) printf("%s%d", i ? ", " : "", ids[i]);
        printf("\n");
    }
    printf("  Error correction   : %s (receiver ID sent 3 times)\n", g_errorCorrection ? "ON" : "OFF");
    if (g_crypt == CRYPT_XOR)           printf("  Encryption         : XOR, key %d (text, recordings and files)\n", g_key);
    else if (g_crypt == CRYPT_VIGENERE) printf("  Encryption         : Vigenere, password of %d characters (text, recordings and files)\n", (int)strlen(g_password));
    else                                printf("  Encryption         : OFF\n");
    printf("  Transmit (Tx) port : %s\n", g_txPort);
    printf("  Receive  (Rx) port : %s\n", g_rxPort);
    printf("  Baud rate          : %d bits/s, %d data bits, no parity, 1 stop bit\n", g_baudRate, DATA_BITS);
}

// ---------------------------------------------------------------------------------------
// Sending
// ---------------------------------------------------------------------------------------
// Opens the Tx port, writes the bytes, waits until they have really left (drainTx), closes it.
static bool sendBytes(const void* data, DWORD length)
{
    HANDLE hTx = INVALID_HANDLE_VALUE;
    if (!initPort(&hTx, g_txPort, g_baudRate, DATA_BITS, 1000)) return false;
    DWORD sent = outputToPort(&hTx, data, length);
    drainTx(&hTx);
    closePort(&hTx);
    if (sent != length) {
        printf("  Only %lu of %lu bytes were sent.\n", sent, length);
        return false;
    }
    return true;
}

bool commsSendText(const char* text)
{
    DWORD length = (DWORD)strlen(text) + 1;           // +1 sends the '\0' as the end marker
    if (!sendBytes(text, length)) return false;
    printf("  Sent %lu bytes on %s at %d baud.\n", length, g_txPort, g_baudRate);
    return true;
}

int commsSendMessage(int toId, int priority, const char* text)
{
    size_t len = strlen(text);
    if (len == 0 || len > COMMS_MAX_TEXT) {
        printf("  Message must be 1 to %d characters.\n", COMMS_MAX_TEXT);
        return -1;
    }
    if (!g_headersOn) return commsSendText(text) ? 0 : -1;   // diagnostics: no header, no IDs

    FrameHeader h;
    memset(&h, 0, sizeof(h));
    h.type     = FRAME_TYPE_TEXT;
    h.receiver = (uint8_t)toId;
    h.sender   = (uint8_t)g_stationId;
    h.priority = (uint8_t)(priority < 0 ? 0 : priority > 7 ? 7 : priority);
    h.msgId    = (uint16_t)g_nextMsgId;
    h.length   = (uint16_t)len;
    h.flags    = (uint8_t)((g_errorCorrection ? FRAME_FLAG_ID_COPIES : 0) |
                           (g_crypt != CRYPT_NONE ? FRAME_FLAG_ENCRYPTED : 0) |
                           (g_crypt == CRYPT_VIGENERE ? FRAME_FLAG_VIGENERE : 0));

    // Encryption: only the text is scrambled; the header must stay readable so every station
    // can see who the message is for
    unsigned char body[FRAME_MAX_PAYLOAD];
    memcpy(body, text, len);
    if (g_crypt != CRYPT_NONE) {
        cryptEncrypt(g_crypt, body, (unsigned long)len);
        cryptRecordSample(true, g_crypt, toId, "text message", body, (const unsigned char*)text, (unsigned long)len);
    }

    unsigned char frame[FRAME_HEADER_SIZE + FRAME_MAX_PAYLOAD];
    int n = frameBuild(&h, body, frame, sizeof(frame));
    if (n == 0 || !sendBytes(frame, (DWORD)n)) return -1;

    int id = (int)g_nextMsgId;
    g_nextMsgId = (g_nextMsgId % 65535) + 1;             // 1..65535, never 0
    if (toId == FRAME_BROADCAST)
        printf("  Sent message ID %d to EVERYONE, priority %d: %d bytes (24 header + %d text) on %s at %d baud.\n",
               id, h.priority, n, (int)len, g_txPort, g_baudRate);
    else
        printf("  Sent message ID %d to station %d, priority %d: %d bytes (24 header + %d text) on %s at %d baud.\n",
               id, toId, h.priority, n, (int)len, g_txPort, g_baudRate);
    return id;
}

// ---------------------------------------------------------------------------------------
// Receiving
// ---------------------------------------------------------------------------------------
int commsReceiveText(char* buf, int bufSize, int waitSeconds)
{
    HANDLE hRx = INVALID_HANDLE_VALUE;
    // Each read waits up to 1 s, so we can loop and count the seconds.
    if (!initPort(&hRx, g_rxPort, g_baudRate, DATA_BITS, 1000)) return -1;

    int received = 0;
    for (int second = 0; second < waitSeconds && received == 0; second++) {
        received = (int)inputFromPort(&hRx, buf, (DWORD)(bufSize - 1));
    }
    closePort(&hRx);

    buf[received] = '\0';             // safe even if the '\0' got lost on the wire
    return (int)strlen(buf);
}

// Prints every '\0'-separated message inside one block of received bytes.
static void printMessages(const char* data, DWORD length)
{
    DWORD start = 0;
    while (start < length) {
        const char* msg = data + start;
        DWORD len = 0;
        while (start + len < length && msg[len] != '\0') len++;
        if (len > 0) {
            SYSTEMTIME t;
            GetLocalTime(&t);
            printf("  [%02d:%02d:%02d] %.*s\n", t.wHour, t.wMinute, t.wSecond, (int)len, msg);
        }
        start += len + 1;             // skip the message and its '\0'
    }
}

void commsListen(void)
{
    HANDLE hRx = INVALID_HANDLE_VALUE;
    if (!initPort(&hRx, g_rxPort, g_baudRate, DATA_BITS, 300)) return;

    printf("  Listening on %s at %d baud. Press any key to stop.\n", g_rxPort, g_baudRate);
    char buf[1024];
    int count = 0;
    while (!_kbhit()) {
        DWORD n = inputFromPort(&hRx, buf, sizeof(buf));
        if (n > 0) {
            printMessages(buf, n);
            count++;
        }
    }
    _getch();                         // eat the key that stopped us
    closePort(&hRx);
    printf("  Stopped listening (%d message block(s) received).\n", count);
}

// ---------------------------------------------------------------------------------------
// Diagnostics
// ---------------------------------------------------------------------------------------
bool commsLoopbackTest(void)
{
    const char* testText = "Hello from CMS - RS-232 loopback test 0123456789";

    printf("  Loopback: %s -> %s at %d baud\n", g_txPort, g_rxPort, g_baudRate);
    if (strcmp(g_txPort, g_rxPort) == 0) {
        printf("  FAIL: Tx and Rx are the same port. Use the two ends of a com0com pair or a cable.\n");
        return false;
    }

    HANDLE hRx = INVALID_HANDLE_VALUE, hTx = INVALID_HANDLE_VALUE;
    if (!initPort(&hRx, g_rxPort, g_baudRate, DATA_BITS, 2000)) {
        printf("  FAIL: could not open Rx port %s\n", g_rxPort);
        return false;
    }
    if (!initPort(&hTx, g_txPort, g_baudRate, DATA_BITS, 2000)) {
        printf("  FAIL: could not open Tx port %s\n", g_txPort);
        closePort(&hRx);
        return false;
    }

    DWORD length = (DWORD)strlen(testText) + 1;
    DWORD startMs = GetTickCount();
    DWORD sent = outputToPort(&hTx, testText, length);

    char buf[256] = { 0 };
    DWORD got = inputFromPort(&hRx, buf, sizeof(buf) - 1);
    DWORD elapsedMs = GetTickCount() - startMs;

    closePort(&hTx);
    closePort(&hRx);

    printf("  Sent %lu bytes, received %lu bytes in %lu ms\n", sent, got, elapsedMs);
    printf("  Sent    : \"%s\"\n", testText);
    printf("  Received: \"%s\"\n", buf);

    bool pass = (got == length) && (memcmp(buf, testText, length) == 0);
    printf(pass ? "  PASS: link is working.\n"
                : "  FAIL: data missing or changed. Check the ports, the pair, and that both ends use the same baud rate.\n");
    return pass;
}

bool commsSinglePortLoopback(void)
{
    // Every byte value 0-255 once, then a readable string: catches stuck bits and flow control
    // that eats 0x11/0x13, not just "text gets through"
    unsigned char test[256 + 40];
    for (int i = 0; i < 256; i++) test[i] = (unsigned char)i;
    const char* tail = "CMS single-port loopback";
    DWORD length = 256 + (DWORD)strlen(tail);
    memcpy(test + 256, tail, strlen(tail));

    printf("  Single-port loopback on %s at %d baud (pins 2 and 3 must be jumpered)\n", g_txPort, g_baudRate);
    HANDLE h = INVALID_HANDLE_VALUE;
    if (!initPort(&h, g_txPort, g_baudRate, DATA_BITS, 2000)) {
        printf("  FAIL: could not open %s\n", g_txPort);
        return false;
    }
    DWORD sent = outputToPort(&h, test, length);
    unsigned char back[sizeof(test)] = { 0 };
    DWORD got = 0;
    for (int tries = 0; tries < 10 && got < length; tries++) {     // up to ~10 reads
        got += inputFromPort(&h, back + got, length - got);
    }
    closePort(&h);

    DWORD firstBad = 0;
    while (firstBad < got && back[firstBad] == test[firstBad]) firstBad++;
    printf("  Sent %lu bytes, got %lu back\n", sent, got);
    if (got == length && firstBad == length) {
        printf("  PASS: adapter and cable send and receive every byte value.\n");
        return true;
    }
    if (got == 0)
        printf("  FAIL: nothing came back. Is the jumper on pins 2 and 3? Right COM port (option 4 in settings)?\n");
    else
        printf("  FAIL: first wrong byte at position %lu (sent 0x%02X, got 0x%02X).\n",
               firstBad, firstBad < length ? test[firstBad] : 0, firstBad < got ? back[firstBad] : 0);
    return false;
}

void commsListPorts(void)
{
    // Same list Device Manager shows (see portlist.cpp): name, kind, chip, plugged in or not
    PortInfo ports[PORTLIST_MAX];
    int n = portListScan(ports, PORTLIST_MAX);
    printf("  COM ports on this PC (from Device Manager):\n");
    for (int i = 0; i < n; i++) {
        const PortInfo* p = &ports[i];
        bool ours = strcmp(p->name, g_txPort) == 0 || strcmp(p->name, g_rxPort) == 0;
        const char* state = !p->present ? "NOT PLUGGED IN" : ours ? "plugged in, this station uses it" : "plugged in";
        printf("    %-6s %-34.34s %-22s %s%s%s\n", p->name, p->description, portKindText(p->kind), state,
               p->chip[0] ? "  chip: " : "", p->chip);
    }
    if (n == 0) printf("    none found - plug in the USB-to-RS232 adapter (or install com0com for a one-PC test)\n");
    printf("  This shows the adapter, not the cable to the other PC. Use \"Who is online?\" (main menu 9) for that.\n");
}

int commsSendDamagedFrame(int toId, int what)
{
    const char* text = what == 1 ? "Test: receiver ID damaged on purpose" : "Test: text damaged on purpose";
    FrameHeader h;
    memset(&h, 0, sizeof(h));
    h.type = FRAME_TYPE_TEXT; h.receiver = (uint8_t)toId; h.sender = (uint8_t)g_stationId;
    h.priority = 0; h.msgId = (uint16_t)g_nextMsgId; h.length = (uint16_t)strlen(text);
    h.flags = (uint8_t)(g_errorCorrection ? FRAME_FLAG_ID_COPIES : 0);
    unsigned char frame[FRAME_HEADER_SIZE + FRAME_MAX_PAYLOAD];
    int n = frameBuild(&h, text, frame, sizeof(frame));
    if (what == 1) frame[6] ^= 0x10;                     // one bit of the receiver ID, after the CRCs were made
    else           frame[FRAME_HEADER_SIZE + 3] ^= 0x01; // one bit of the text
    if (!sendBytes(frame, (DWORD)n)) return -1;
    int id = (int)g_nextMsgId;
    g_nextMsgId = (g_nextMsgId % 65535) + 1;
    printf("  Sent damaged test frame %d to %s: %s. The receiver should %s.\n", id,
           toId == FRAME_BROADCAST ? "everyone" : "the station",
           what == 1 ? "receiver ID bit 4 flipped" : "one bit of the text flipped",
           what == 1 ? (g_errorCorrection ? "CORRECT it and keep the message" : "drop it (error correction is off here)")
                     : "report a CRC error and drop it");
    return id;
}

// Small frames that carry no message text (ping / pong)
static int buildControl(int type, int toId, const char* payload, unsigned char* out, int cap)
{
    FrameHeader h;
    memset(&h, 0, sizeof(h));
    h.type     = (uint8_t)type;
    h.receiver = (uint8_t)toId;
    h.sender   = (uint8_t)g_stationId;
    h.msgId    = (uint16_t)g_nextMsgId;
    h.length   = (uint16_t)strlen(payload);
    h.flags    = (uint8_t)(g_errorCorrection ? FRAME_FLAG_ID_COPIES : 0);
    g_nextMsgId = (g_nextMsgId % 65535) + 1;
    return frameBuild(&h, payload, out, cap);
}

bool commsSendPing(void)
{
    if (!g_headersOn) {
        printf("  \"Who is online?\" needs frame headers on (Settings).\n");
        return false;
    }
    char text[64];
    if (g_stationName[0]) snprintf(text, sizeof text, "who is online?;name=%s", g_stationName);   // others learn our name too
    else snprintf(text, sizeof text, "who is online?");
    unsigned char frame[FRAME_HEADER_SIZE + 64];
    int n = buildControl(FRAME_TYPE_PING, FRAME_BROADCAST, text, frame, sizeof(frame));
    if (n == 0 || !sendBytes(frame, (DWORD)n)) return false;
    printf("  Asked everyone \"who is online?\" on %s. Answers arrive in the next few seconds.\n", g_txPort);
    return true;
}

int commsBuildPong(int toId, unsigned char* out, int outCapacity)
{
    char text[64];
    if (g_stationName[0]) snprintf(text, sizeof(text), "station %d is here;name=%s", g_stationId, g_stationName);
    else snprintf(text, sizeof(text), "station %d is here", g_stationId);   // private: number only
    return buildControl(FRAME_TYPE_PONG, toId, text, out, outCapacity);
}

/*  transfer.cpp - Sending audio recordings and files over RS-232
 *  Owner: Ahmad
 *
 *  See transfer.h for the wire format. The sender writes header + data in 1 KB chunks so it
 *  can show progress; the receiver looks for the "G6TX" magic, checks the header CRC, reads
 *  exactly <length> bytes, then checks the payload CRC.
 */
#include "comms/transfer.h"
#include "comms/comms.h"
#include "comms/rs232.h"
#include "comms/crc.h"
#include "comms/codec.h"
#include "comms/crypt.h"
#include "audio/audio.h"
#include "comms/receiver.h"
#include "comms/frame.h"
#include <windows.h>
#include <conio.h>      // _kbhit(), _getch()
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const unsigned char MAGIC[4] = { 'G', '6', 'T', 'X' };
static const int  HEADER_SIZE   = 24;   // version 2: + receiver, sender, encryption (Dec 4)
static const int  MAX_NAME      = 64;
static const int  TYPE_AUDIO    = 1;
static const int  TYPE_FILE     = 2;
static const DWORD CHUNK        = 1024;   // bytes per write / read, also the progress step
static const DWORD STALL_MS     = 5000;   // give up if no byte arrives for this long mid-transfer
static const int  DATA_BITS     = 8;

static TransferProgressFn g_progress = NULL;
static volatile int g_damageMode = 0, g_damageBits = 0;   // transferDamageNext() (diagnostics)
void transferDamageNext(int mode, int bits) { g_damageBits = bits; g_damageMode = mode; }
void transferSetProgressHandler(TransferProgressFn fn) { g_progress = fn; }

// CRC-32 now lives in crc.cpp (shared with the message frames)
unsigned long transferCrc32(const void* data, unsigned long length) { return crc32Compute(data, length); }

// Little-endian helpers: write/read numbers byte by byte, so the format does not depend on
// how the compiler lays out a struct.
static void put16(unsigned char* p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void put32(unsigned char* p, unsigned long v)
{
    for (int i = 0; i < 4; i++) p[i] = (unsigned char)(v >> (8 * i));
}
static unsigned get16(const unsigned char* p) { return p[0] | (p[1] << 8); }
static unsigned long get32(const unsigned char* p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

// CRC of header bytes 0-19 followed by the name
static unsigned long headerCrc(const unsigned char* header20, const char* name, int nameLen)
{
    unsigned char tmp[20 + 64];
    memcpy(tmp, header20, 20);
    memcpy(tmp + 20, name, (size_t)nameLen);
    return transferCrc32(tmp, (unsigned long)(20 + nameLen));
}

static const char* whoText(int id) { static char b[24]; if (id == 255) return "everyone"; snprintf(b, sizeof b, "station %d", id); return b; }

// Last transfer received (read by the window). Written by the receiver thread.
static CRITICAL_SECTION g_infoLock;
static TransferInfo g_info;
struct InfoInit { InfoInit() { InitializeCriticalSection(&g_infoLock); memset(&g_info, 0, sizeof g_info); } } static g_infoInit;

static double secondsFor(unsigned long bytes, int baud);

// One line per transfer in C:\myfiles\transfer_log.csv (see transfer.h). Never stops a transfer:
// if the file cannot be written (open in Excel, say) the line is simply skipped.
static void logTransfer(bool sent, int from, int to, int kind, const char* name, unsigned long wireBytes,
                        double secs, int compression, int crypt, const char* result)
{
    CreateDirectoryA("C:\\myfiles", NULL);
    FILE* f = fopen(TRANSFER_LOG_PATH, "a+");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    if (ftell(f) == 0)
        fprintf(f, "date,time,direction,from,to,kind,name,bytes_on_wire,baud,seconds,ideal_seconds,bytes_per_s,compression,encryption,result\n");
    SYSTEMTIME t;
    GetLocalTime(&t);
    int baud = commsGetBaudRate();
    fprintf(f, "%04d-%02d-%02d,%02d:%02d:%02d,%s,%d,%d,%s,%s,%lu,%d,%.2f,%.2f,%.0f,%s,%s,%s\n",
            t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, sent ? "SENT" : "RECEIVED",
            from, to, kind == 1 ? "recording" : "file", name && name[0] ? name : "-", wireBytes, baud,
            secs, secondsFor(wireBytes + 24, baud), secs > 0.05 ? wireBytes / secs : 0.0,
            codecName(compression), cryptName(crypt), result);
    fclose(f);
}

static void saveInfo(int result, const unsigned char* header, int compression, int crypt, unsigned long wire,
                     unsigned long plain, double secs, const char* name, const char* path, int damaged = 0,
                     const char* logResult = NULL)
{
    logTransfer(false, header[17], header[16], header[4] & 0x0F, name, wire, secs, compression, crypt,
                logResult ? logResult : result == TRANSFER_FAILED ? "FAIL" : damaged ? "PLAYED WITH ERRORS" : "PASS");
    EnterCriticalSection(&g_infoLock);
    g_info.seq++;
    g_info.result = result;
    g_info.to = header[16];
    g_info.from = header[17];
    g_info.compression = compression;
    g_info.crypt = crypt;
    g_info.wireBytes = wire;
    g_info.plainBytes = plain;
    g_info.seconds = secs;
    snprintf(g_info.name, sizeof g_info.name, "%s", name ? name : "");
    snprintf(g_info.path, sizeof g_info.path, "%s", path ? path : "");
    g_info.damaged = damaged;
    LeaveCriticalSection(&g_infoLock);
}

bool transferLastReceived(TransferInfo* out)
{
    EnterCriticalSection(&g_infoLock);
    *out = g_info;
    LeaveCriticalSection(&g_infoLock);
    return out->seq > 0;
}

// Seconds to send n bytes: each byte is 10 bits on the wire (start + 8 data + stop)
static double secondsFor(unsigned long bytes, int baud) { return bytes * 10.0 / baud; }

// ---------------------------------------------------------------------------------------
// Sending
// ---------------------------------------------------------------------------------------
// Compresses the data with the method chosen in Settings (if it actually gets smaller), then sends it.
// The method goes in the top 4 bits of the type byte, so the receiver knows how to undo it.
static bool sendRaw(int type, unsigned param, const char* name, const void* data, unsigned long length, int toId, int crypt);

// 1. compress with the method chosen in Settings, if it actually gets smaller
// 2. encrypt with the method chosen in Settings
// 3. send. Both methods go in the header, so the receiver knows what to undo.
static bool sendBlock(int kind, unsigned param, const char* name, const void* data, unsigned long length, int toId)
{
    int method = commsGetCompression();
    int crypt = commsGetCryptMethod();
    if (method == CODEC_PCM8 && kind != TYPE_AUDIO) {
        // Devin's PCM8 throws away the low byte of every 16-bit sample: fine for a recording,
        // but it would ruin a file (a BMP must arrive as a perfect copy). Files use lossless RLE.
        printf("  PCM8 is for recordings only (lossy); this file is sent with lossless RLE instead.\n");
        method = CODEC_RLE;
    }
    unsigned long cap = length * 2 + 16;               // RLE can double the size in the worst case
    unsigned char* wire = (unsigned char*)malloc(cap); // our own copy: encryption changes it in place
    if (!wire) { printf("  Out of memory.\n"); return false; }
    unsigned long wireLen = length;
    int type = kind;

    if (method != CODEC_NONE && length > 0) {
        int n = codecCompress(method, (const unsigned char*)data, (int)length, wire, (int)cap);
        if (n > 0 && (unsigned long)n < length) {
            printf("  Compressed with %s: %lu -> %d bytes (%.0f%% of the original, saves %.1f s at %d baud)\n",
                   codecName(method), length, n, 100.0 * n / length, secondsFor(length - n, commsGetBaudRate()), commsGetBaudRate());
            wireLen = (unsigned long)n;
            type = kind | (method << 4);
        } else {
            if (n > 0)
                printf("  %s would make this BIGGER (%lu -> %d bytes), so it is sent uncompressed.\n", codecName(method), length, n);
            else
                printf("  %s could not compress this, so it is sent uncompressed.\n", codecName(method));
            method = CODEC_NONE;
        }
    } else method = CODEC_NONE;
    if (method == CODEC_NONE) memcpy(wire, data, length);

    if (crypt != CRYPT_NONE) {
        unsigned char before[CRYPT_SAMPLE_BYTES];
        int keep = wireLen < CRYPT_SAMPLE_BYTES ? (int)wireLen : CRYPT_SAMPLE_BYTES;
        memcpy(before, wire, (size_t)keep);
        cryptEncrypt(crypt, wire, wireLen);
        char what[48];
        if (kind == TYPE_AUDIO) snprintf(what, sizeof what, "recording%s", method ? " (compressed)" : "");
        else snprintf(what, sizeof what, "file %.30s", name ? name : "");
        cryptRecordSample(true, crypt, toId, what, wire, before, wireLen);
    }

    bool ok = sendRaw(type, param, name, wire, wireLen, toId, crypt);
    free(wire);
    return ok;
}

static bool sendRaw(int type, unsigned param, const char* name, const void* data, unsigned long length, int toId, int crypt)
{
    int nameLen = name ? (int)strlen(name) : 0;
    if (nameLen > MAX_NAME) nameLen = MAX_NAME;

    unsigned char header[24 + 64];
    memcpy(header, MAGIC, 4);
    header[4] = (unsigned char)type;
    header[5] = (unsigned char)nameLen;
    put16(header + 6, param);
    put32(header + 8, length);
    put32(header + 12, transferCrc32(data, length));
    header[16] = (unsigned char)toId;
    header[17] = (unsigned char)commsGetStationId();
    header[18] = (unsigned char)crypt;
    header[19] = 0;
    put32(header + 20, headerCrc(header, name, nameLen));
    if (nameLen > 0) memcpy(header + HEADER_SIZE, name, (size_t)nameLen);

    // Diagnostics: damage the data AFTER its CRC is in the header, like noise on the wire would
    int damage = g_damageMode;
    g_damageMode = 0;
    unsigned long sendLen = length;
    if (damage == TRANSFER_TEST_FLIP && length > 0) {
        unsigned char* d = (unsigned char*)data;                 // our own copy (sendBlock's buffer)
        for (int i = 0; i < g_damageBits; i++) d[(unsigned long)rand() * 7919UL % length] ^= (unsigned char)(1 << (rand() % 8));
        printf("  TEST: %d bits flipped on purpose after the CRC was worked out (a noisy line).\n", g_damageBits);
    } else if (damage == TRANSFER_TEST_CUT) {
        sendLen = length * 7 / 10;
        printf("  TEST: only the first 70%% will be sent (the link stops part way).\n");
    }

    int baud = commsGetBaudRate();
    unsigned long total = (unsigned long)HEADER_SIZE + nameLen + length;
    printf("  Sending %lu bytes to %s on %s at %d baud (about %.1f s). CRC-32 = %08lX\n",
           total, whoText(toId), commsGetTxPort(), baud, secondsFor(total, baud), get32(header + 12));

    HANDLE hTx = INVALID_HANDLE_VALUE;
    if (!initPort(&hTx, commsGetTxPort(), baud, DATA_BITS, 1000)) return false;

    DWORD start = GetTickCount();
    bool ok = outputToPort(&hTx, header, (DWORD)(HEADER_SIZE + nameLen)) == (DWORD)(HEADER_SIZE + nameLen);

    const unsigned char* p = (const unsigned char*)data;
    unsigned long sent = 0;
    while (ok && sent < sendLen) {
        DWORD n = (sendLen - sent > CHUNK) ? CHUNK : (DWORD)(sendLen - sent);
        DWORD w = outputToPort(&hTx, p + sent, n);   // blocks until the driver accepts the chunk
        if (w != n) ok = false;
        sent += w;
        printf("\r  Sent %lu / %lu bytes (%3lu%%)", sent, length, length ? sent * 100 / length : 100);
        if (g_progress) g_progress(sent, length, true);
    }
    printf("\n");

    // Wait until the last byte has actually left the port, adapter chip included.
    // Without this the real cable lost the last byte of every transfer (Nov 26 test).
    drainTx(&hTx);
    double secs = (GetTickCount() - start) / 1000.0;   // includes about 0.3 s of drain margin
    closePort(&hTx);

    logTransfer(true, commsGetStationId(), toId, type & 0x0F, name, length, secs, type >> 4, crypt, ok ? "SENT OK" : "WRITE FAILED");
    if (!ok) {
        printf("  FAIL: write stopped after %lu of %lu bytes. Is the cable connected and the baud rate the same on both ends?\n", sent, length);
        return false;
    }
    if (secs >= 0.5)   // under 0.5 s is only drainTx's safety wait: a virtual port
        printf("  Done in %.1f s (%.0f bytes/s). Receiver should show CRC %08lX\n", secs, total / secs, get32(header + 12));
    else   // com0com moves bytes instantly unless its baud-rate emulation is turned on
        printf("  Done instantly (virtual port, no real wire). Receiver should show CRC %08lX\n", get32(header + 12));
    return true;
}

bool transferSendAudio(int toId)
{
    long samples = audioGetRecordedSamples();
    if (samples == 0) {
        printf("  Nothing to send - record or load a recording first (Audio menu).\n");
        g_damageMode = 0;                     // a test that did not run must not damage the next send
        return false;
    }
    int rate = audioGetSampleRate();
    printf("  Recording: %ld samples at %d Hz = %.1f s of audio\n", samples, rate, (double)samples / rate);
    return sendBlock(TYPE_AUDIO, (unsigned)rate, NULL, audioGetSamples(), (unsigned long)samples * sizeof(short), toId);
}

// "C:\folder\photo.bmp" -> "photo.bmp"
static const char* fileNameOnly(const char* path)
{
    const char* a = strrchr(path, '\\');
    const char* b = strrchr(path, '/');
    const char* last = (a > b) ? a : b;
    return last ? last + 1 : path;
}

bool transferSendFile(const char* path, int toId)
{
    FILE* f = fopen(path, "rb");
    if (!f) {
        printf("  Cannot open %s\n", path);
        return false;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 0 || size > TRANSFER_MAX_BYTES) {
        printf("  %s is %ld bytes; the limit is %ld bytes.\n", path, size, TRANSFER_MAX_BYTES);
        fclose(f);
        return false;
    }
    unsigned char* data = (unsigned char*)malloc(size > 0 ? (size_t)size : 1);
    if (!data) { fclose(f); printf("  Out of memory.\n"); return false; }
    size_t got = fread(data, 1, (size_t)size, f);
    fclose(f);
    if (got != (size_t)size) {
        printf("  Could only read %zu of %ld bytes from %s\n", got, size, path);
        free(data);
        return false;
    }
    printf("  File: %s (%ld bytes)\n", fileNameOnly(path), size);
    bool ok = sendBlock(TYPE_FILE, 0, fileNameOnly(path), data, (unsigned long)size, toId);
    free(data);
    return ok;
}

// ---------------------------------------------------------------------------------------
// Receiving
// ---------------------------------------------------------------------------------------
// Reads exactly n bytes. Stops early if nothing arrives for STALL_MS. Returns bytes read.
static unsigned long readExact(HANDLE* h, unsigned char* buf, unsigned long n, bool showProgress)
{
    unsigned long got = 0;
    DWORD lastData = GetTickCount();
    while (got < n) {
        DWORD want = (n - got > CHUNK) ? CHUNK : (DWORD)(n - got);
        DWORD r = inputFromPort(h, buf + got, want);
        if (r > 0) {
            got += r;
            lastData = GetTickCount();
            if (showProgress) printf("\r  Received %lu / %lu bytes (%3lu%%)", got, n, got * 100 / n);
            if (g_progress && n > 1024) g_progress(got, n, false);   // payload reads only, not the small header reads
        } else if (GetTickCount() - lastData > STALL_MS) {
            break;
        }
    }
    if (showProgress) printf("\n");
    return got;
}

// Waits for "G6TX". Returns false on timeout or key press.
static bool waitForMagic(HANDLE* h, int waitSeconds)
{
    printf("  Waiting up to %d s on %s at %d baud (press any key to cancel)...\n",
           waitSeconds, commsGetRxPort(), commsGetBaudRate());
    DWORD start = GetTickCount();
    int matched = 0;
    while (GetTickCount() - start < (DWORD)waitSeconds * 1000) {
        if (_kbhit()) { _getch(); printf("  Cancelled.\n"); return false; }
        unsigned char c;
        if (inputFromPort(h, &c, 1) == 1) {
            // Slide along until the 4 magic bytes arrive in a row (anything before them is noise)
            if (c == MAGIC[matched]) matched++;
            else matched = (c == MAGIC[0]) ? 1 : 0;
            if (matched == 4) return true;
        }
    }
    printf("  Nothing arrived in %d s.\n", waitSeconds);
    return false;
}

static void makeFolder(const char* path)
{
    char tmp[MAX_PATH];
    strncpy(tmp, path, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    for (char* p = tmp + 3; *p; p++) {           // skip "C:\"
        if (*p == '\\') { *p = '\0'; CreateDirectoryA(tmp, NULL); *p = '\\'; }
    }
    CreateDirectoryA(tmp, NULL);
}

// Keeps only safe characters, so a received name cannot point outside the save folder
static void cleanName(char* name)
{
    for (char* p = name; *p; p++) {
        char c = *p;
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '.' || c == '-' || c == '_';
        if (!ok) *p = '_';
    }
    if (name[0] == '\0' || name[0] == '.') { memmove(name + 1, name, strlen(name) + 1); name[0] = 'f'; }
}

int transferReceive(int waitSeconds)
{
    HANDLE hRx = INVALID_HANDLE_VALUE;
    // Each read waits at most 500 ms, so the wait loop can check the keyboard
    if (!initPort(&hRx, commsGetRxPort(), commsGetBaudRate(), DATA_BITS, 500)) return TRANSFER_FAILED;

    if (!waitForMagic(&hRx, waitSeconds)) { closePort(&hRx); return TRANSFER_NOTHING; }
    int result = transferReceiveOnPort(&hRx, true);
    closePort(&hRx);
    return result;
}

// The rest of a transfer, after the "G6TX" magic has been read. Used by transferReceive() above
// and by the background receiver (comms/receiver.cpp), which finds the magic in its own stream.
int transferReceiveOnPort(void* port, bool showProgress)
{
    HANDLE* h = (HANDLE*)port;
    unsigned char header[24 + 64];
    memcpy(header, MAGIC, 4);
    if (readExact(h, header + 4, HEADER_SIZE - 4, false) != (unsigned long)(HEADER_SIZE - 4)) {
        printf("  FAIL: header cut off.\n");
        return TRANSFER_FAILED;
    }
    int type = header[4] & 0x0F;            // low 4 bits: audio or file
    int method = header[4] >> 4;            // high 4 bits: compression method (codec.h)
    int nameLen = header[5];
    unsigned param = get16(header + 6);
    unsigned long length = get32(header + 8);
    unsigned long payloadCrc = get32(header + 12);
    int toId = header[16], fromId = header[17], crypt = header[18];

    char name[64 + 8] = { 0 };
    if (nameLen > MAX_NAME ||
        (nameLen > 0 && readExact(h, (unsigned char*)name, (unsigned long)nameLen, false) != (unsigned long)nameLen)) {
        printf("  FAIL: bad or cut-off file name in header.\n");
        return TRANSFER_FAILED;
    }
    if (headerCrc(header, name, nameLen) != get32(header + 20) ||
        (type != TYPE_AUDIO && type != TYPE_FILE) || length > (unsigned long)TRANSFER_MAX_BYTES ||
        method >= CODEC_COUNT || crypt >= CRYPT_COUNT) {
        printf("  FAIL: header is corrupted (type %d, length %lu). Check both ends use the same baud rate and program version.\n", type, length);
        return TRANSFER_FAILED;
    }
    bool forMe = frameIsForStation((uint8_t)toId, commsGetStationId());   // own ID, 255 or an extra address

    printf("  Incoming %s from station %d to %s: %lu bytes%s%s (about %.1f s)%s\n",
           type == TYPE_AUDIO ? "audio recording" : "file", fromId, whoText(toId), length,
           nameLen ? ", name " : "", name, secondsFor(length, commsGetBaudRate()),
           forMe ? "" : " - not for this station, reading past it");

    unsigned char* data = (unsigned char*)malloc(length > 0 ? length : 1);
    if (!data) { printf("  Out of memory.\n"); return TRANSFER_FAILED; }
    DWORD start = GetTickCount();
    unsigned long got = readExact(h, data, length, showProgress);
    double secs = (GetTickCount() - start) / 1000.0;

    // Relay mode (comms.h): pass the transfer on exactly as it arrived, before decrypting it.
    if (commsGetRelay() && got == length) {
        if (fromId == commsGetStationId()) {
            printf("  .. This transfer came back round the ring to its sender - stops here.\n");
            free(data);
            return TRANSFER_NOT_FOR_ME;
        }
        if (toId == 255 || !frameIsForStation((uint8_t)toId, commsGetStationId())) {
            unsigned char* all = (unsigned char*)malloc(HEADER_SIZE + nameLen + length);
            if (all) {
                memcpy(all, header, HEADER_SIZE);
                memcpy(all + HEADER_SIZE, name, (size_t)nameLen);
                memcpy(all + HEADER_SIZE + nameLen, data, length);
                Sleep(800);          // as for text frames (receiver.cpp): the next station may be reopening its port
                if (commsWriteOut(h, commsGetRxPort(), all, HEADER_SIZE + nameLen + length)) {
                    receiverCountRelay();
                    printf("  -> Relayed this %s to the next station on %s.\n", type == TYPE_AUDIO ? "recording" : "file", commsGetTxPort());
                }
                free(all);
            }
        }
    }

    // Damage in an uncompressed or PCM8 recording stays where it happened (one sample per bad
    // byte), so it is still worth playing. RLE data or a file is useless after one bad bit.
    bool soft = type == TYPE_AUDIO && (method == CODEC_NONE || method == CODEC_PCM8);
    int damaged = 0;
    unsigned long valid = got;               // bytes that really arrived
    if (got != length) {
        bool keep = soft && forMe && got >= length / 2;
        printf("  %s: only %lu of %lu bytes arrived (link stopped for %lu s).\n",
               keep ? "WARNING" : "FAIL", got, length, STALL_MS / 1000);
        if (!keep) {
            free(data);
            saveInfo(TRANSFER_FAILED, header, method, crypt, length, 0, secs, name, "", 0, "CUT OFF");
            return TRANSFER_FAILED;
        }
        printf("  Playing the %.0f%% that arrived; the missing end is silence.\n", 100.0 * got / length);
        damaged = TRANSFER_DAMAGED_CUT;
    } else {
        unsigned long crc = transferCrc32(data, length);
        printf("  CRC-32: expected %08lX, calculated %08lX -> %s", payloadCrc, crc, crc == payloadCrc ? "PASS" : "FAIL");
        if (secs >= 0.1) printf(" (%.1f s, %.0f bytes/s)\n", secs, length / secs);
        else             printf(" (instant: virtual port)\n");
        if (crc != payloadCrc && forMe) {
            if (!soft) {
                printf("  Data changed on the way. Try a lower baud rate or check the cable.\n");
                free(data);
                saveInfo(TRANSFER_FAILED, header, method, crypt, length, 0, secs, name, "");
                return TRANSFER_FAILED;
            }
            printf("  Data changed on the way (noisy line?). It is a recording, so it is played anyway:\n"
                   "  each damaged byte is one short click. Try a lower baud rate for a clean copy.\n");
            damaged = TRANSFER_DAMAGED_CRC;
        }
    }
    if (!forMe) {
        printf("  .. %s for station %d ignored (this is station %d).\n",
               type == TYPE_AUDIO ? "Recording" : "File", toId, commsGetStationId());
        free(data);
        return TRANSFER_NOT_FOR_ME;
    }
    unsigned long wireLen = length;

    if (crypt != CRYPT_NONE) {               // encrypted by the sender: undo it (before decompressing)
        unsigned char raw[CRYPT_SAMPLE_BYTES];
        int keep = length < CRYPT_SAMPLE_BYTES ? (int)length : CRYPT_SAMPLE_BYTES;
        memcpy(raw, data, (size_t)keep);
        cryptDecrypt(crypt, data, valid);    // only the bytes that arrived (cut-off recording)
        char what[48];
        if (type == TYPE_AUDIO) snprintf(what, sizeof what, "recording%s", method ? " (compressed)" : "");
        else snprintf(what, sizeof what, "file %.30s", name);
        cryptRecordSample(false, crypt, fromId, what, raw, data, length);
    }
    if (valid < length) memset(data + valid, 0, length - valid);   // missing end of a recording: silence

    if (method != CODEC_NONE) {              // compressed by the sender: undo it
        if (!codecAvailable(method)) {
            printf("  FAIL: sent with %s compression, which this program does not have yet.\n", codecName(method));
            free(data);
            return TRANSFER_FAILED;
        }
        unsigned char* plain = (unsigned char*)malloc(TRANSFER_MAX_BYTES);
        int n = plain ? codecDecompress(method, data, (int)length, plain, TRANSFER_MAX_BYTES) : -1;
        if (n < 0) {
            printf("  FAIL: the %s data would not decompress%s.\n", codecName(method),
                   crypt ? " - is the encryption key the same on both stations?" : "");
            free(plain);
            free(data);
            return TRANSFER_FAILED;
        }
        printf("  Compressed with %s: %lu bytes on the wire -> %d bytes after decompressing.\n", codecName(method), length, n);
        free(data);
        data = plain;
        length = (unsigned long)n;
    }

    int result = TRANSFER_FAILED;
    char savedPath[MAX_PATH] = "";
    if (type == TYPE_AUDIO) {
        long samples = (long)(length / sizeof(short));
        if (audioSetSamples((const short*)data, samples, (int)param)) {
            printf("  Recording received: %ld samples at %u Hz (%.1f s)%s.\n",
                   samples, param, (double)samples / param,
                   damaged == TRANSFER_DAMAGED_CRC ? " - WITH ERRORS (CRC failed)" :
                   damaged == TRANSFER_DAMAGED_CUT ? " - CUT OFF, end is silence" : "");
            result = TRANSFER_AUDIO;
        } else {
            printf("  FAIL: recording does not fit the buffer or has an unsupported rate (%u Hz).\n", param);
        }
    } else {
        cleanName(name);
        char path[MAX_PATH];
        makeFolder(TRANSFER_SAVE_FOLDER);
        snprintf(path, sizeof(path), "%s\\%s", TRANSFER_SAVE_FOLDER, name);
        FILE* f = fopen(path, "wb");
        if (f && fwrite(data, 1, length, f) == length) {
            printf("  Saved %lu bytes to %s\n", length, path);
            snprintf(savedPath, sizeof savedPath, "%s", path);
            result = TRANSFER_FILE;
        } else {
            printf("  FAIL: could not write %s\n", path);
        }
        if (f) fclose(f);
    }
    free(data);
    saveInfo(result, header, method, crypt, wireLen, length, secs, name, savedPath,
             result == TRANSFER_AUDIO ? damaged : 0, damaged == TRANSFER_DAMAGED_CUT ? "CUT OFF - PLAYED" : NULL);
    return result;
}

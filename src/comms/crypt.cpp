/*  crypt.cpp - XOR and Vigenere encryption, see crypt.h
 *  Owner: Ahmad
 */
#include "comms/crypt.h"
#include "comms/comms.h"
#include "audio/xor_crypt.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>

const char* cryptName(int method)
{
    switch (method) {
    case CRYPT_XOR:      return "XOR";
    case CRYPT_VIGENERE: return "Vigenere";
    default:             return "Off";
    }
}

// Vigenere key: the password bytes. An empty password would mean "shift by nothing", so the
// settings never allow it; this fallback only protects against a bad cms.cfg.
static const unsigned char* vigKey(int* len)
{
    const char* p = commsGetPassword();
    if (!p || !*p) p = "G6";
    *len = (int)strlen(p);
    return (const unsigned char*)p;
}

void cryptEncrypt(int method, unsigned char* data, unsigned long n, unsigned long offset)
{
    if (method == CRYPT_XOR) {
        // Devin's function; output may be the same buffer as input (byte i only needs byte i)
        xorCrypt(data, (int)n, data, (int)n, (unsigned char)commsGetKey());
    } else if (method == CRYPT_VIGENERE) {
        int len;
        const unsigned char* k = vigKey(&len);
        for (unsigned long i = 0; i < n; i++)
            data[i] = (unsigned char)(data[i] + k[(offset + i) % len]);   // wraps at 256 by itself
    }
}

void cryptDecrypt(int method, unsigned char* data, unsigned long n, unsigned long offset)
{
    if (method == CRYPT_XOR) {
        xorCrypt(data, (int)n, data, (int)n, (unsigned char)commsGetKey());   // XOR twice = original
    } else if (method == CRYPT_VIGENERE) {
        int len;
        const unsigned char* k = vigKey(&len);
        for (unsigned long i = 0; i < n; i++)
            data[i] = (unsigned char)(data[i] - k[(offset + i) % len]);
    }
}

// ---- Last sample, for the "raw vs decrypted" proof ----
// Written by the receiver thread and the send worker, read by the window: guarded by a lock.
static CRITICAL_SECTION g_lock;
static bool g_lockReady = false;
static CryptSample g_last;

static void lockInit(void)
{
    if (!g_lockReady) { InitializeCriticalSection(&g_lock); g_lockReady = true; memset(&g_last, 0, sizeof g_last); }
}
struct CryptInit { CryptInit() { lockInit(); } } static g_init;   // ready before main() runs

void cryptRecordSample(bool sent, int method, int station, const char* what,
                       const unsigned char* wire, const unsigned char* plain, unsigned long total)
{
    if (method == CRYPT_NONE) return;
    EnterCriticalSection(&g_lock);
    g_last.seq++;
    g_last.sent = sent;
    g_last.method = method;
    g_last.station = station;
    snprintf(g_last.what, sizeof g_last.what, "%s", what ? what : "");
    g_last.total = total;
    g_last.n = total < CRYPT_SAMPLE_BYTES ? (int)total : CRYPT_SAMPLE_BYTES;
    memcpy(g_last.wire, wire, (size_t)g_last.n);
    memcpy(g_last.plain, plain, (size_t)g_last.n);
    LeaveCriticalSection(&g_lock);

    // Same proof in the console / activity log
    char hex[CRYPT_SAMPLE_BYTES * 3 + 1], txt[CRYPT_SAMPLE_BYTES + 1];
    int show = g_last.n < 12 ? g_last.n : 12;
    cryptHex(wire, show, hex, sizeof hex);
    printf("  %s %s with %s. On the wire: %s%s\n", sent ? "Encrypted" : "Decrypted", what, cryptName(method),
           hex, total > (unsigned long)show ? " ..." : "");
    cryptPrintable(plain, g_last.n, txt, sizeof txt);
    if (strstr(what, "text")) printf("  Plain text: \"%s\"%s\n", txt, total > (unsigned long)g_last.n ? "..." : "");
}

bool cryptLastSample(CryptSample* out)
{
    EnterCriticalSection(&g_lock);
    *out = g_last;
    LeaveCriticalSection(&g_lock);
    return out->seq > 0;
}

void cryptHex(const unsigned char* p, int n, char* out, int cap)
{
    int pos = 0;
    out[0] = '\0';
    for (int i = 0; i < n && pos + 4 < cap; i++)
        pos += snprintf(out + pos, (size_t)(cap - pos), i ? " %02X" : "%02X", p[i]);
}

void cryptPrintable(const unsigned char* p, int n, char* out, int cap)
{
    int i = 0;
    for (; i < n && i < cap - 1; i++) out[i] = (p[i] >= 32 && p[i] < 127) ? (char)p[i] : '.';
    out[i] = '\0';
}

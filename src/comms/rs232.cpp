/*  rs232.cpp - Low-level RS-232 port functions (Windows)
 *  Owner: Ahmad
 *
 *  Based on RS232Comm.cpp sample code by Michael A. Galle. See rs232.h for what changed.
 */
#include "comms/rs232.h"
#include <stdio.h>
#include <string.h>

// Opens the port file. "\\.\COMx" works for every port number (plain "COMx" fails above COM9).
static bool createPortFile(HANDLE* hCom, const char* portName, bool reportErrors)
{
    char fullName[64];
    snprintf(fullName, sizeof(fullName), "\\\\.\\%s", portName);

    *hCom = CreateFileA(
        fullName,
        GENERIC_READ | GENERIC_WRITE,   // open for read and write
        0,                              // no sharing: only one program can own a COM port
        NULL,                           // no security attributes
        OPEN_EXISTING,                  // the port must already exist
        FILE_ATTRIBUTE_NORMAL,          // synchronous (blocking) reads and writes
        NULL);

    if (*hCom == INVALID_HANDLE_VALUE) {
        if (!reportErrors) return false;
        // Error 2 = port does not exist, error 5 = another program already has it open
        printf("  [RS-232] Could not open %s (Windows error %lu)\n", portName, GetLastError());
        return false;
    }
    return true;
}

// Sets baud rate, 8 data bits, no parity, 1 stop bit, and the read timeouts.
static bool setComParms(HANDLE* hCom, int baudRate, int dataBits, DWORD readTotalTimeoutMs)
{
    DCB dcb;
    memset(&dcb, 0, sizeof(dcb));
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(*hCom, &dcb)) return false;

    dcb.BaudRate = (DWORD)baudRate;
    dcb.ByteSize = (BYTE)dataBits;
    dcb.Parity   = NOPARITY;
    dcb.StopBits = ONESTOPBIT;

    // GetCommState returns whatever the driver had before, so set every flag we depend on.
    // Binary data (audio, files) contains every byte value, including 0x00, 0x11 (XON) and
    // 0x13 (XOFF). With software flow control on, Windows would swallow those bytes.
    dcb.fBinary         = TRUE;     // Windows only supports binary mode
    dcb.fParity         = FALSE;
    dcb.fOutX           = FALSE;    // no XON/XOFF in either direction
    dcb.fInX            = FALSE;
    dcb.fNull           = FALSE;    // keep 0x00 bytes
    dcb.fErrorChar      = FALSE;
    dcb.fAbortOnError   = FALSE;
    // No hardware handshaking: a "simple TX/RX crossover" null-modem cable only wires pins
    // 2, 3 and 5, so CTS/DSR never go high and a write would wait forever.
    dcb.fOutxCtsFlow    = FALSE;
    dcb.fOutxDsrFlow    = FALSE;
    dcb.fDsrSensitivity = FALSE;
    dcb.fDtrControl     = DTR_CONTROL_ENABLE;
    dcb.fRtsControl     = RTS_CONTROL_ENABLE;
    if (!SetCommState(*hCom, &dcb)) return false;

    COMMTIMEOUTS timeout;
    memset(&timeout, 0, sizeof(timeout));
    // A read ends when the gap between two bytes is longer than this. That gap is how we
    // tell one message has finished (until we have real frames with a length field).
    timeout.ReadIntervalTimeout        = 200;
    timeout.ReadTotalTimeoutMultiplier = 1;
    timeout.ReadTotalTimeoutConstant   = readTotalTimeoutMs;  // max wait for the first byte
    // A write can take as long as the bytes need on the wire: 10 bits per byte, so
    // 10000 / baud ms per byte (about 1 ms at 9600, 8.3 ms at 1200). +1 ms of margin per byte,
    // or a 1 KB write at a slow baud rate would time out before it finished.
    timeout.WriteTotalTimeoutMultiplier = (DWORD)(10000 / baudRate) + 1;
    timeout.WriteTotalTimeoutConstant   = 2000;               // never hang forever on a write
    return SetCommTimeouts(*hCom, &timeout) != 0;
}

static bool openPort(HANDLE* hCom, const char* portName, int baudRate, int dataBits, DWORD readTotalTimeoutMs, bool reportErrors)
{
    if (!createPortFile(hCom, portName, reportErrors)) return false;
    SetupComm(*hCom, 65536, 65536);     // ask the driver for 64 KB buffers (it may round this)
    purgePort(hCom);
    if (!setComParms(hCom, baudRate, dataBits, readTotalTimeoutMs)) {
        if (reportErrors) printf("  [RS-232] Could not set parameters on %s (error %lu)\n", portName, GetLastError());
        closePort(hCom);
        return false;
    }
    purgePort(hCom);
    return true;
}

bool initPort(HANDLE* hCom, const char* portName, int baudRate, int dataBits, DWORD readTotalTimeoutMs)
{
    return openPort(hCom, portName, baudRate, dataBits, readTotalTimeoutMs, true);
}

bool initPortQuiet(HANDLE* hCom, const char* portName, int baudRate, int dataBits, DWORD readTotalTimeoutMs)
{
    return openPort(hCom, portName, baudRate, dataBits, readTotalTimeoutMs, false);
}

void purgePort(HANDLE* hCom)
{
    PurgeComm(*hCom, PURGE_RXABORT | PURGE_RXCLEAR | PURGE_TXABORT | PURGE_TXCLEAR);
}

DWORD outputToPort(HANDLE* hCom, LPCVOID buf, DWORD szBuf)
{
    DWORD bytesWritten = 0;
    if (!WriteFile(*hCom, buf, szBuf, &bytesWritten, NULL)) {
        printf("  [RS-232] Write error (Windows error %lu)\n", GetLastError());
        DWORD errors;
        ClearCommError(*hCom, &errors, NULL);   // clear the error flag so later writes work
        return 0;
    }
    return bytesWritten;
}

DWORD inputFromPort(HANDLE* hCom, LPVOID buf, DWORD szBuf)
{
    DWORD bytesRead = 0;
    if (!ReadFile(*hCom, buf, szBuf, &bytesRead, NULL)) {
        printf("  [RS-232] Read error (Windows error %lu)\n", GetLastError());
        DWORD errors;
        ClearCommError(*hCom, &errors, NULL);
        return 0;
    }
    return bytesRead;   // 0 just means nothing arrived before the timeout
}

void drainTx(HANDLE* hCom)
{
    if (*hCom == INVALID_HANDLE_VALUE || *hCom == NULL) return;
    FlushFileBuffers(*hCom);            // waits until the driver's queue is empty

    // Some drivers return from FlushFileBuffers early, so also watch the output queue
    DWORD start = GetTickCount();
    for (;;) {
        DWORD errors = 0;
        COMSTAT st;
        memset(&st, 0, sizeof(st));
        if (!ClearCommError(*hCom, &errors, &st) || st.cbOutQue == 0) break;
        if (GetTickCount() - start > 10000) break;
        Sleep(10);
    }

    // An empty driver queue still leaves bytes inside the USB adapter chip (an FTDI
    // FT232R holds up to 256). Found on the real cable Nov 26: purging here cut off the
    // last byte of every transfer. Wait long enough for 256 bytes to go out on the wire.
    DCB dcb;
    memset(&dcb, 0, sizeof(dcb));
    dcb.DCBlength = sizeof(dcb);
    DWORD baud = (GetCommState(*hCom, &dcb) && dcb.BaudRate > 0) ? dcb.BaudRate : 9600;
    Sleep((DWORD)(256UL * 10UL * 1000UL / baud) + 50);
}

void closePort(HANDLE* hCom)
{
    if (*hCom != INVALID_HANDLE_VALUE && *hCom != NULL) {
        // Only throw away unread input. Purging the send side here would cut off the
        // end of anything still on its way out.
        PurgeComm(*hCom, PURGE_RXABORT | PURGE_RXCLEAR);
        CloseHandle(*hCom);
    }
    *hCom = INVALID_HANDLE_VALUE;
}

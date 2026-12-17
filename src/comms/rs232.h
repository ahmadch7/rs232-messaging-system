/*  rs232.h - Low-level RS-232 port functions (Windows)
 *  Owner: Ahmad
 *
 *  Based on RS232Comm.h sample code by Michael A. Galle, with these changes:
 *    - Port names are plain char strings ("COM5"), so it builds with or without UNICODE.
 *    - initPort() returns true/false so callers know if the port really opened.
 *    - Timeouts are passed in, instead of being hard-coded inside SetComParms().
 *
 *  You normally do NOT call these directly. Use the higher-level functions in comms.h.
 */
#pragma once

#include <windows.h>

// Opens "COMx", sets baud rate / data bits / timeouts and clears old data.
// readTotalTimeoutMs = how long one inputFromPort() call waits for the first byte.
// Returns true if the port opened. On failure hCom is INVALID_HANDLE_VALUE.
bool initPort(HANDLE* hCom, const char* portName, int baudRate, int dataBits, DWORD readTotalTimeoutMs);

// Same as initPort() but prints nothing when the port is missing or busy. The background
// receiver retries every second until the adapter is plugged in, so it must stay quiet.
bool initPortQuiet(HANDLE* hCom, const char* portName, int baudRate, int dataBits, DWORD readTotalTimeoutMs);

// Throws away anything waiting in the port's send and receive buffers.
void purgePort(HANDLE* hCom);

// Sends szBuf bytes. Returns the number of bytes actually written (0 on error).
DWORD outputToPort(HANDLE* hCom, LPCVOID buf, DWORD szBuf);

// Reads up to szBuf bytes. Returns the number of bytes read (0 = nothing arrived before the timeout).
DWORD inputFromPort(HANDLE* hCom, LPVOID buf, DWORD szBuf);

// Waits until everything written has really left the port, including the bytes still
// inside a USB adapter's chip. Call this after the last write, before closePort().
void drainTx(HANDLE* hCom);

// Throws away unread input and closes the port, then sets hCom to INVALID_HANDLE_VALUE.
// It does NOT throw away unsent output: call drainTx() first if you just wrote data.
void closePort(HANDLE* hCom);

/*  comms.h - RS-232 messaging layer (what the menu calls)
 *  Owner: Ahmad
 *
 *  Text messages go out as frames (comms/frame.h): a 24-byte header with sender ID, receiver ID
 *  (255 = everyone), priority and message ID, then the text. Headers can be switched off for
 *  diagnostics; then the old plain '\0'-terminated text is sent. Receiving is done in the
 *  background by comms/receiver.h, so the other station never has to press "listen".
 *
 *  How to test on one PC with com0com (see docs/BUILD_AND_RUN.md):
 *    - com0com makes a linked pair, e.g. COM5 <-> COM6. Bytes written to one come out the other.
 *    - Loopback test: ONE copy of the program, send on COM5, receive on COM6.
 *    - Two-station test: run the program twice. Copy A listens on COM6, copy B sends on COM5.
 */
#pragma once

#define COMMS_MAX_TEXT 140   // spec: text messages are 140 characters

// ---- Settings (changeable from the "COM port settings" menu) ----
const char* commsGetTxPort(void);
const char* commsGetRxPort(void);
int         commsGetBaudRate(void);

void commsSetTxPort(const char* portName);   // e.g. "COM5"
void commsSetRxPort(const char* portName);   // e.g. "COM6"
bool commsSetBaudRate(int baudRate);         // returns false if it is not a standard rate

// ---- This station ----
int  commsGetStationId(void);                // 1-254
bool commsSetStationId(int id);              // returns false if not 1-254
bool commsGetHeadersOn(void);                // true = send frames with headers (normal)
void commsSetHeadersOn(bool on);             // false = plain text, for diagnostics; set BOTH stations the same

// Compression for recordings and files (codec.h: CODEC_NONE, CODEC_RLE). Only the sender's
// setting matters; the receiver reads the method from each transfer's header.
int  commsGetCompression(void);
bool commsSetCompression(int method);        // false if that method is not built yet

// Error correction: send the receiver ID 3 times, and repair a damaged one on receive
bool commsGetErrorCorrection(void);
void commsSetErrorCorrection(bool on);

// Relay mode (off by default), for more than 2 stations wired in a ring: each station's Tx pin
// goes to the next station's Rx pin. A station in relay mode passes on, out of its Tx port,
// every good frame or transfer that is not addressed only to itself (broadcasts too), unless
// it sent it itself - so a message goes round the ring until it is back at its sender.
// The name other stations see for this station ("" = private: they see only the number).
// Set when the user types a name instead of a number as the station ID. It travels in the
// "who is online?" question and answer (";name=Devin" after the normal text), so every station
// that asks, or is asked, learns it - even a name that is not in its own names.txt.
const char* commsGetStationName(void);
bool commsSetStationName(const char* name);   // printable, 1-20 characters; "" clears it

bool commsGetRelay(void);
void commsSetRelay(bool on);

// Writes bytes out of the Tx port from the receiver thread (relay, "I am here" answers).
// rxHandle is the receiver's open port (a HANDLE*); if the Tx port is that same port the bytes
// go out through it, otherwise the Tx port is opened for the write.
bool commsWriteOut(void* rxHandle, const char* rxPortName, const void* data, unsigned long n);

// Encryption of text, recordings and files (comms/crypt.h). Both stations need the same key.
int  commsGetCryptMethod(void);              // CRYPT_NONE, CRYPT_XOR or CRYPT_VIGENERE
bool commsSetCryptMethod(int method);
bool commsGetEncryption(void);               // true if a method is on
void commsSetEncryption(bool on);            // on: keeps the method (XOR if none was chosen)
int  commsGetKey(void);                      // XOR key
bool commsSetKey(int key);                   // 1-255
const char* commsGetPassword(void);          // Vigenere password
bool commsSetPassword(const char* password); // 1-32 typeable characters, no '#', no space at the ends

// ---- Finding stations ("who is online?") ----
// Sends a PING to everyone (255). Every station that is running answers with a PONG, after a
// short delay that depends on its ID (so answers on a shared line do not collide). The answers
// are collected by the background receiver: see receiverGetStations().
bool commsSendPing(void);

// Builds the PONG frame that answers a ping from station toId. Returns its length (used by the
// background receiver, which sends it on the port it already has open).
int  commsBuildPong(int toId, unsigned char* out, int outCapacity);

// Diagnostics: sends one deliberately damaged frame. what = 1: flip a bit in the receiver ID
// (error correction should repair it), 2: flip a bit in the text (CRC should catch it).
int  commsSendDamagedFrame(int toId, int what);

void commsPrintSettings(void);

// ---- Text messages ----
// Sends one text message (1-140 characters) to station toId (255 = everyone) with priority 0-7.
// With headers on it goes out as a frame; with headers off as plain text (IDs are not sent).
// Returns the message ID used (1-65535), 0 with headers off, or -1 if it could not be sent.
int commsSendMessage(int toId, int priority, const char* text);

// Early link-test functions, kept for the diagnostics menu:
// Sends one text message (plus its '\0') out of the Tx port. Returns true if every byte was written.
bool commsSendText(const char* text);

// Waits up to waitSeconds on the Rx port for one message. Copies it into buf (always '\0'-terminated).
// Returns the number of characters received, 0 if nothing arrived, -1 if the port would not open.
int commsReceiveText(char* buf, int bufSize, int waitSeconds);

// Keeps the Rx port open and prints every message that arrives until a key is pressed.
void commsListen(void);

// ---- Diagnostics ----
// Opens BOTH ports in this one program, sends a test string Tx -> Rx and checks it arrived unchanged.
// Prints PASS or FAIL and returns true on PASS.
bool commsLoopbackTest(void);

// Single-port loopback for a real USB-serial adapter with NO second port: put a jumper (or a
// paper clip) between pin 2 (RX) and pin 3 (TX) on the DB9 plug, then everything the port sends
// comes straight back into it. Uses the Tx port. Prints PASS or FAIL.
bool commsSinglePortLoopback(void);

// Lists every COM port Windows can see (COM1-COM64), so you know what to type in the settings.
void commsListPorts(void);

/*  crypt.h - Encryption for text messages, recordings and files
 *  Owner: Ahmad (XOR itself is Devin's xorCrypt in audio/xor_crypt.cpp)
 *
 *  Two methods, chosen in Settings. Both stations need the same key; the method travels with
 *  every message (frame flags) and every transfer (header byte 18), so the receiver always knows
 *  how to undo it.
 *
 *    XOR       every byte XOR an 8-bit key (1-255). Simple: the same operation encrypts and
 *              decrypts. Weak: one key byte, so the same letter always gives the same byte.
 *    Vigenere  a password of 1-32 characters. Byte i is shifted by password[i % length]
 *              (out = in + k mod 256, back: in = out - k mod 256). The classic Vigenere cipher
 *              shifts letters A-Z; this "extended" version shifts all 256 byte values, so it also
 *              works on audio and binary files. The same letter gives different bytes depending on
 *              where it is, so it is much harder to read than XOR.
 *
 *  Order on the sender: compress first, then encrypt (encrypted data has no repeats left for RLE).
 *  The receiver does the reverse: check CRC, decrypt, decompress.
 *
 *  For the demo ("prove it by showing raw and decrypted data") the last thing encrypted or
 *  decrypted is remembered: cryptLastSample() gives the bytes on the wire and the plain bytes.
 */
#pragma once

#define CRYPT_NONE      0
#define CRYPT_XOR       1
#define CRYPT_VIGENERE  2
#define CRYPT_COUNT     3

#define CRYPT_MAX_PASSWORD 32

const char* cryptName(int method);            // "Off", "XOR", "Vigenere"

// Encrypts / decrypts n bytes in place with this station's key for that method.
// offset = position of data[0] in the whole message (the Vigenere password keeps cycling).
void cryptEncrypt(int method, unsigned char* data, unsigned long n, unsigned long offset = 0);
void cryptDecrypt(int method, unsigned char* data, unsigned long n, unsigned long offset = 0);

// Proof for the demo: what went on the wire and what it really says
#define CRYPT_SAMPLE_BYTES 24
struct CryptSample {
    long seq;                       // counts up with every new sample (0 = none yet)
    bool sent;                      // true = we encrypted and sent it, false = we received and decrypted it
    int  method;
    int  station;                   // the other station (receiver if sent, sender if received)
    char what[48];                  // "text message", "recording", "file photo.bmp"
    unsigned long total;            // bytes in the whole message / transfer
    int  n;                         // bytes kept below (first CRYPT_SAMPLE_BYTES)
    unsigned char wire[CRYPT_SAMPLE_BYTES];    // encrypted, as it travelled
    unsigned char plain[CRYPT_SAMPLE_BYTES];   // decrypted
};
void cryptRecordSample(bool sent, int method, int station, const char* what,
                       const unsigned char* wire, const unsigned char* plain, unsigned long total);
bool cryptLastSample(CryptSample* out);       // false if nothing was encrypted yet

// Writes "48 65 6C 6C 6F" (hex) and "Hello" (printable, '.' for others) for a sample
void cryptHex(const unsigned char* p, int n, char* out, int cap);
void cryptPrintable(const unsigned char* p, int n, char* out, int cap);

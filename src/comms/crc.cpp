/*  crc.cpp - CRC-32 (see crc.h)
 *  Owner: Ahmad
 */
#include "comms/crc.h"

unsigned long crc32Compute(const void* data, unsigned long length)
{
    // Table built once on first use: entry i is the CRC of the single byte i
    static unsigned long table[256];
    static bool ready = false;
    if (!ready) {
        for (unsigned long i = 0; i < 256; i++) {
            unsigned long c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320UL ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        ready = true;
    }
    const unsigned char* p = (const unsigned char*)data;
    unsigned long crc = 0xFFFFFFFFUL;
    for (unsigned long i = 0; i < length; i++) crc = table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return (crc ^ 0xFFFFFFFFUL) & 0xFFFFFFFFUL;
}

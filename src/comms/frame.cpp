/*  frame.cpp - Building and checking message frames (see frame.h for the layout)
 *  Owner: Ahmad
 *
 *  No Windows code in here on purpose: tests/frame_test.cpp runs these functions on any PC.
 */
#include "comms/frame.h"
#include "comms/crc.h"
#include <string.h>

const unsigned char FRAME_MAGIC[4] = { 'G', '6', 'M', 'S' };

static void put16(unsigned char* p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void put32(unsigned char* p, unsigned long v)
{
    for (int i = 0; i < 4; i++) p[i] = (unsigned char)(v >> (8 * i));
}
static unsigned get16(const unsigned char* p) { return (unsigned)p[0] | ((unsigned)p[1] << 8); }
static unsigned long get32(const unsigned char* p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

int frameBuild(const FrameHeader* h, const void* payload, unsigned char* out, int outCapacity)
{
    if (h->length > FRAME_MAX_PAYLOAD) return 0;
    int total = FRAME_HEADER_SIZE + h->length;
    if (outCapacity < total) return 0;

    memcpy(out, FRAME_MAGIC, 4);
    out[4] = FRAME_VERSION;
    out[5] = h->type;
    out[6] = h->receiver;
    out[7] = h->sender;
    out[8] = h->priority;
    out[9] = h->flags;
    put16(out + 10, h->msgId);
    put16(out + 12, h->length);
    if (h->flags & FRAME_FLAG_ID_COPIES) {                // error correction: 2 more copies of the address
        out[14] = h->receiver;
        out[15] = h->receiver;
    } else {
        put16(out + 14, 0);
    }
    put32(out + 16, crc32Compute(payload, h->length));    // payload CRC
    put32(out + 20, crc32Compute(out, 20));               // header CRC covers bytes 0-19
    memcpy(out + FRAME_HEADER_SIZE, payload, h->length);
    return total;
}

// Bit-by-bit majority of three bytes: each bit is whatever at least two copies say
static unsigned char majority(unsigned char a, unsigned char b, unsigned char c) { return (unsigned char)((a & b) | (a & c) | (b & c)); }

int frameParseHeader(const unsigned char header[FRAME_HEADER_SIZE], FrameHeader* out, bool tryCorrect, bool* corrected)
{
    if (corrected) *corrected = false;
    if (memcmp(header, FRAME_MAGIC, 4) != 0) return FRAME_ERR_MAGIC;

    unsigned char h[FRAME_HEADER_SIZE];
    memcpy(h, header, FRAME_HEADER_SIZE);
    // CRC first: if the header is damaged, none of its fields can be trusted
    if (crc32Compute(h, 20) != get32(h + 20)) {
        if (!tryCorrect) return FRAME_ERR_HEADER_CRC;
        // Error correction: the receiver ID is the field that must survive. Rebuild all three copies
        // from their majority and check again. The CRC decides whether the repair is right, so a
        // header damaged anywhere else is still rejected, never delivered to the wrong station.
        unsigned char id = majority(h[6], h[14], h[15]);
        h[6] = h[14] = h[15] = id;
        if (crc32Compute(h, 20) != get32(h + 20)) return FRAME_ERR_HEADER_CRC;
        if (corrected) *corrected = true;
    }
    if (h[4] != FRAME_VERSION) return FRAME_ERR_VERSION;

    out->version    = h[4];
    out->type       = h[5];
    out->receiver   = h[6];
    out->sender     = h[7];
    out->priority   = h[8];
    out->flags      = h[9];
    out->msgId      = (uint16_t)get16(h + 10);
    out->length     = (uint16_t)get16(h + 12);
    out->payloadCrc = (uint32_t)get32(h + 16);
    if (out->length == 0 || out->length > FRAME_MAX_PAYLOAD) return FRAME_ERR_LENGTH;
    return FRAME_OK;
}

static int g_extra[FRAME_MAX_EXTRA];
static volatile int g_extraCount = 0;

void frameSetExtraIds(const int* ids, int n)
{
    int k = 0;
    for (int i = 0; i < n && k < FRAME_MAX_EXTRA; i++)
        if (ids[i] >= FRAME_MIN_ID && ids[i] <= FRAME_MAX_ID) g_extra[k++] = ids[i];
    g_extraCount = k;
}

int frameGetExtraIds(int* ids, int max)
{
    int n = g_extraCount < max ? g_extraCount : max;
    for (int i = 0; i < n; i++) ids[i] = g_extra[i];
    return n;
}

bool frameIsForStation(uint8_t receiverId, int myId)
{
    if (receiverId == FRAME_BROADCAST || receiverId == (uint8_t)myId) return true;
    for (int i = 0; i < g_extraCount; i++) if (receiverId == g_extra[i]) return true;   // extra addresses
    return false;
}

const char* frameErrorText(int code)
{
    switch (code) {
    case FRAME_OK:             return "OK";
    case FRAME_ERR_MAGIC:      return "no frame start";
    case FRAME_ERR_HEADER_CRC: return "header CRC failed";
    case FRAME_ERR_VERSION:    return "unknown frame version";
    case FRAME_ERR_LENGTH:     return "bad payload length";
    default:                   return "unknown error";
    }
}

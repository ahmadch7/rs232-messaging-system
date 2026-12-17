/*  frame_reader.cpp - Frame hunting and checking (see frame_reader.h)
 *  Owner: Ahmad
 *
 *  No Windows code in here: tests/frame_test.cpp runs it against byte streams in memory.
 */
#include "comms/frame_reader.h"
#include "comms/crc.h"
#include <string.h>

static const unsigned char TRANSFER_MAGIC[4] = { 'G', '6', 'T', 'X' };

void frameReaderInit(FrameReader* r, int myId, bool headersOn, int maxEmptyReads, bool correctHeaders)
{
    memset(r, 0, sizeof(*r));
    r->myId = myId;
    r->headersOn = headersOn;
    r->maxEmptyReads = maxEmptyReads > 0 ? maxEmptyReads : 25;
    r->correctHeaders = correctHeaders;
}

// Reads exactly n bytes, allowing up to maxEmptyReads empty reads in a row (a stalled link).
static bool readExact(FrameReader* r, ByteReadFn read, void* ctx, unsigned char* buf, unsigned long n)
{
    unsigned long got = 0;
    int empty = 0;
    while (got < n) {
        unsigned long k = read(ctx, buf + got, n - got);
        if (k == 0) {
            if (++empty >= r->maxEmptyReads) return false;
        } else {
            got += k;
            empty = 0;
        }
    }
    return true;
}

// Called right after the 4 magic bytes: reads and checks the other 20 header bytes and the text.
static int readFrame(FrameReader* r, ByteReadFn read, void* ctx, ReaderResult* out)
{
    unsigned char header[FRAME_HEADER_SIZE];
    memcpy(header, FRAME_MAGIC, 4);
    if (!readExact(r, read, ctx, header + 4, FRAME_HEADER_SIZE - 4)) return out->event = READER_CUT_OFF;

    int code = frameParseHeader(header, &out->header, r->correctHeaders, &out->corrected);
    if (code != FRAME_OK) {
        out->errorCode = code;
        return out->event = READER_BAD_HEADER;
    }

    unsigned char payload[FRAME_MAX_PAYLOAD];
    if (!readExact(r, read, ctx, payload, out->header.length)) return out->event = READER_CUT_OFF;
    if (crc32Compute(payload, out->header.length) != out->header.payloadCrc) return out->event = READER_BAD_PAYLOAD;

    memcpy(out->text, payload, out->header.length);
    out->text[out->header.length] = '\0';
    if (!frameIsForStation(out->header.receiver, r->myId)) return out->event = READER_NOT_FOR_ME;
    return out->event = READER_MESSAGE;
}

int frameReaderStep(FrameReader* r, ByteReadFn read, void* ctx, ReaderResult* out)
{
    memset(out, 0, sizeof(*out));
    unsigned char c;
    if (read(ctx, &c, 1) != 1) return out->event = READER_NOTHING;

    // Slide the 4-byte window along and check for either magic word
    memmove(r->window, r->window + 1, 3);
    r->window[3] = c;
    r->seen++;
    if (r->seen >= 4 && memcmp(r->window, FRAME_MAGIC, 4) == 0) {
        r->seen = 0;
        r->rawLen = 0;
        return readFrame(r, read, ctx, out);
    }
    if (r->seen >= 4 && memcmp(r->window, TRANSFER_MAGIC, 4) == 0) {
        r->seen = 0;
        r->rawLen = 0;
        return out->event = READER_TRANSFER;
    }

    // Headers OFF (diagnostic mode): plain text, each message ends with '\0'
    if (!r->headersOn) {
        if (c == '\0') {
            if (r->rawLen == 0) return out->event = READER_NOTHING;
            memcpy(out->text, r->raw, (size_t)r->rawLen);
            out->text[r->rawLen] = '\0';
            out->header.receiver = (uint8_t)r->myId;   // no header: assume it was for us
            out->header.length = (uint16_t)r->rawLen;
            r->rawLen = 0;
            return out->event = READER_RAW_TEXT;
        }
        if (r->rawLen < FRAME_MAX_PAYLOAD) r->raw[r->rawLen++] = (char)c;
    }
    return out->event = READER_NOTHING;   // byte taken, nothing complete yet
}

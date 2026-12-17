/*  frame_reader.h - Finds and checks frames in the stream of bytes coming off the cable
 *  Owner: Ahmad
 *
 *  The serial port just delivers bytes. This reader looks for the magic word at the start of
 *  each frame ("G6MS" for text messages, "G6TX" for audio / file transfers), reads the rest of
 *  the frame, checks both CRCs and the receiver ID, and reports what it found.
 *
 *  It does not touch the port itself: it pulls bytes through a read function you give it. The
 *  background receiver passes one that reads the COM port; tests/frame_test.cpp passes one that
 *  reads from memory, so all of this can be tested without a cable.
 */
#pragma once

#include "comms/frame.h"

// Reads up to n bytes into buf. May wait a short time (the port uses ~200 ms). Returns the
// number of bytes read; 0 means nothing arrived in that time.
typedef unsigned long (*ByteReadFn)(void* ctx, unsigned char* buf, unsigned long n);

// What one call to frameReaderStep() found
#define READER_NOTHING      0   // no data, or a byte that is not part of anything yet
#define READER_MESSAGE      1   // good frame for this station (or broadcast): header + text in result
#define READER_RAW_TEXT     2   // headers OFF: a plain '\0'-terminated text arrived
#define READER_TRANSFER     3   // "G6TX" seen: an audio / file transfer follows (caller reads it)
#define READER_NOT_FOR_ME   4   // good frame, but addressed to another station: ignored
#define READER_BAD_HEADER   5   // header failed its CRC / version / length check: dropped
#define READER_BAD_PAYLOAD  6   // header fine, text failed its CRC: dropped
#define READER_CUT_OFF      7   // frame started but the rest never arrived

struct ReaderResult {
    int         event;                          // one of the READER_ values
    FrameHeader header;                         // valid for MESSAGE, NOT_FOR_ME, BAD_PAYLOAD
    char        text[FRAME_MAX_PAYLOAD + 1];    // '\0'-terminated, for MESSAGE and RAW_TEXT
    int         errorCode;                      // FRAME_ERR_ value for BAD_HEADER
    bool        corrected;                      // the receiver ID was damaged and repaired (error correction)
};

struct FrameReader {
    unsigned char window[4];                    // the last 4 bytes, to spot a magic word
    int           seen;                         // how many bytes have gone through the window
    char          raw[FRAME_MAX_PAYLOAD + 1];   // headers OFF: text collected so far
    int           rawLen;
    bool          headersOn;
    bool          correctHeaders;               // try to repair a damaged receiver ID
    int           myId;
    int           maxEmptyReads;                // empty reads in a row before a frame counts as cut off
};

void frameReaderInit(FrameReader* r, int myId, bool headersOn, int maxEmptyReads, bool correctHeaders = true);

// Takes the next byte (or, once a magic word is seen, the whole frame) and reports what happened.
int frameReaderStep(FrameReader* r, ByteReadFn read, void* ctx, ReaderResult* out);

/*  frame_test.cpp - Tests for the message frame and the frame reader (no cable needed)
 *  Owner: Ahmad
 *
 *  Feeds byte streams from memory through the same reader the background receiver uses:
 *  good frames, broadcast, frames for another station, damaged header, damaged text, noise
 *  between frames, a frame cut off half way, headers-off text, and the start of a transfer.
 *
 *  Build and run from the repo folder (Developer Command Prompt):
 *    cl /EHsc /I src tests\frames\frame_test.cpp src\comms\frame.cpp src\comms\frame_reader.cpp src\comms\crc.cpp
 *    frame_test.exe
 *  or with g++:  g++ -I src tests/frames/frame_test.cpp src/comms/frame.cpp src/comms/frame_reader.cpp src/comms/crc.cpp -o frame_test
 */
#include "comms/frame.h"
#include "comms/frame_reader.h"
#include "comms/crc.h"
#include <stdio.h>
#include <string.h>

static int failures = 0;
#define CHECK(cond, what) do { if (cond) printf("  PASS  %s\n", what); \
                               else { printf("  FAIL  %s\n", what); failures++; } } while (0)

// A byte stream in memory that hands out at most `chunk` bytes per read
struct Mem { const unsigned char* data; unsigned long len, pos, chunk; };
static unsigned long memRead(void* ctx, unsigned char* buf, unsigned long n)
{
    Mem* m = (Mem*)ctx;
    unsigned long k = m->len - m->pos;
    if (k > n) k = n;
    if (k > m->chunk) k = m->chunk;
    memcpy(buf, m->data + m->pos, k);
    m->pos += k;
    return k;
}

static int g_flags = 0;   // flags for build(): FRAME_FLAG_ID_COPIES turns on error correction

static int build(unsigned char* out, int to, int from, int pri, int id, const char* text)
{
    FrameHeader h;
    memset(&h, 0, sizeof h);
    h.flags = (uint8_t)g_flags;
    h.type = FRAME_TYPE_TEXT; h.receiver = (uint8_t)to; h.sender = (uint8_t)from;
    h.priority = (uint8_t)pri; h.msgId = (uint16_t)id; h.length = (uint16_t)strlen(text);
    return frameBuild(&h, text, out, 512);
}

// Runs the reader over a stream until it runs dry; collects the events in order
static bool g_correct = true;

static int run(const unsigned char* data, int len, int myId, bool headersOn, ReaderResult* results, int maxResults)
{
    Mem m = { data, (unsigned long)len, 0, 7 };     // 7 bytes per read: frames arrive in pieces
    FrameReader r;
    frameReaderInit(&r, myId, headersOn, 3, g_correct);
    int n = 0;
    while (m.pos < m.len && n < maxResults) {
        ReaderResult res;
        if (frameReaderStep(&r, memRead, &m, &res) != READER_NOTHING) results[n++] = res;
    }
    return n;
}

int main(void)
{
    printf("CRC-32 check value\n");
    CHECK(crc32Compute("123456789", 9) == 0xCBF43926UL, "crc32(\"123456789\") = CBF43926");

    printf("\nBuild and parse\n");
    unsigned char f[512];
    int len = build(f, 2, 1, 5, 42, "Hello, world.");
    CHECK(len == FRAME_HEADER_SIZE + 13, "frame size = 24 + 13");
    FrameHeader h;
    CHECK(frameParseHeader(f, &h) == FRAME_OK, "header parses");
    CHECK(h.receiver == 2 && h.sender == 1 && h.priority == 5 && h.msgId == 42 && h.length == 13, "fields come back unchanged");
    char big[200]; memset(big, 'x', sizeof big); big[141] = '\0';
    CHECK(build(f, 2, 1, 0, 1, big) == 0, "141-character text is refused");

    printf("\nStream: noise, mine, broadcast, someone else's, damaged header, damaged text\n");
    unsigned char s[2048]; int n = 0;
    const char noise[] = "\x01\x02junk G6 G6M";             // partial magic words must not confuse it
    memcpy(s + n, noise, sizeof noise - 1); n += sizeof noise - 1;
    n += build(s + n, 2, 1, 3, 1, "for station 2");
    n += build(s + n, FRAME_BROADCAST, 1, 7, 2, "for everyone");
    n += build(s + n, 3, 1, 1, 3, "for station 3");
    int bad = n; n += build(s + n, 2, 1, 1, 4, "header hit");  s[bad + 6] ^= 0x01;   // receiver ID bit flipped
    int badp = n; n += build(s + n, 2, 1, 1, 5, "text hit");   s[badp + FRAME_HEADER_SIZE + 2] ^= 0x20;
    n += build(s + n, 2, 4, 0, 6, "last one");

    ReaderResult r[16];
    int k = run(s, n, 2, true, r, 16);
    CHECK(k == 6, "6 events from 6 frames (noise ignored)");
    CHECK(r[0].event == READER_MESSAGE && strcmp(r[0].text, "for station 2") == 0, "frame for me: delivered");
    CHECK(r[1].event == READER_MESSAGE && r[1].header.receiver == FRAME_BROADCAST, "broadcast: delivered");
    CHECK(r[2].event == READER_NOT_FOR_ME && r[2].header.receiver == 3, "frame for station 3: ignored");
    CHECK(r[3].event == READER_BAD_HEADER && r[3].errorCode == FRAME_ERR_HEADER_CRC, "flipped receiver ID: header CRC catches it");
    CHECK(r[4].event == READER_BAD_PAYLOAD && r[4].header.msgId == 5, "flipped text bit: payload CRC catches it");
    CHECK(r[5].event == READER_MESSAGE && r[5].header.sender == 4 && strcmp(r[5].text, "last one") == 0,
          "reader recovers and gets the next frame");

    printf("\nError correction on the receiver ID (sent 3 times)\n");
    g_flags = FRAME_FLAG_ID_COPIES;
    n = 0;
    int f1 = n; n += build(s + n, 2, 1, 4, 20, "address bit flipped");   s[f1 + 6]  ^= 0x08;              // main copy damaged
    int f2 = n; n += build(s + n, 2, 1, 4, 21, "copy flipped");          s[f2 + 15] ^= 0x41;              // a spare copy damaged
    int f3 = n; n += build(s + n, 2, 1, 4, 22, "two copies hit");        s[f3 + 6] ^= 0x01; s[f3 + 14] ^= 0x01;   // majority wrong
    int f4 = n; n += build(s + n, 2, 1, 4, 23, "priority hit");          s[f4 + 8]  ^= 0x02;              // not the address
    n += build(s + n, 2, 1, 4, 24, "clean");
    k = run(s, n, 2, true, r, 8);
    CHECK(k == 5, "5 events from 5 frames");
    CHECK(r[0].event == READER_MESSAGE && r[0].corrected && r[0].header.receiver == 2, "damaged receiver ID corrected, delivered to station 2");
    CHECK(r[1].event == READER_MESSAGE && r[1].corrected, "damaged spare copy corrected");
    CHECK(r[2].event == READER_BAD_HEADER, "same bit hit in 2 of 3 copies: rejected, never sent to the wrong station");
    CHECK(r[3].event == READER_BAD_HEADER, "damage outside the address: still rejected by the CRC");
    CHECK(r[4].event == READER_MESSAGE && !r[4].corrected, "clean frame: delivered, nothing corrected");
    g_correct = false;
    n = build(s, 2, 1, 4, 25, "correction off");  s[6] ^= 0x08;
    k = run(s, n, 2, true, r, 2);
    CHECK(k == 1 && r[0].event == READER_BAD_HEADER, "correction switched off at the receiver: damaged frame dropped");
    g_correct = true;
    g_flags = 0;

    printf("\nCut-off frame\n");
    n = build(s, 2, 1, 0, 7, "this frame stops half way");
    k = run(s, n - 10, 2, true, r, 4);
    CHECK(k == 1 && r[0].event == READER_CUT_OFF, "missing bytes reported as cut off");

    printf("\nHeaders OFF (plain text)\n");
    const char plain[] = "first\0second\0";
    k = run((const unsigned char*)plain, sizeof plain - 1, 2, false, r, 4);
    CHECK(k == 2 && r[0].event == READER_RAW_TEXT && strcmp(r[0].text, "first") == 0 && strcmp(r[1].text, "second") == 0,
          "two plain texts split at '\\0'");

    printf("\nTransfer start\n");
    const char tx[] = "..G6TX";
    k = run((const unsigned char*)tx, sizeof tx - 1, 2, true, r, 4);
    CHECK(k == 1 && r[0].event == READER_TRANSFER, "\"G6TX\" hands over to the transfer code");

    printf("\n%s: %d failure(s)\n", failures ? "FAILED" : "ALL PASSED", failures);
    return failures ? 1 : 0;
}

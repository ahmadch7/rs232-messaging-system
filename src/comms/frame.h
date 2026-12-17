/*  frame.h - Message frame: the header in front of every text message
 *  Owner: Ahmad
 *
 *  Every text message goes out as  [24-byte header][payload]. The header says who it is from,
 *  who it is for, how urgent it is and how long it is, and carries two CRC-32 checksums so the
 *  receiver can throw away anything damaged on the wire.
 *
 *  Wire format (all numbers little-endian, written byte by byte so the layout never depends
 *  on the compiler):
 *
 *    offset  size  field
 *    0       4     magic "G6MS"       - lets the receiver find the start of a frame in the byte stream
 *    4       1     version            - 1 for this layout
 *    5       1     type               - 0 = text, 3 = "who is online?" ping, 4 = "I am here" reply
 *                                         (1 = audio, 2 = file reserved)
 *    6       1     receiver ID        - 1-254 = one station, 255 (0xFF) = broadcast to everyone
 *    7       1     sender ID          - 1-254, the station that sent it
 *    8       1     priority           - 0-7, 7 = most urgent
 *    9       1     flags              - bit 1 = text encrypted, bit 2 = receiver ID sent 3 times,
 *                                         bit 3 = the encryption is Vigenere (else XOR)
 *    10      2     message ID         - counts up on the sender, so each message can be told apart
 *    12      2     payload length     - bytes after the header (text: 1-140)
 *    14      2     receiver ID copies - with flag bit 2: two more copies of byte 6, so a damaged
 *                                         address can be CORRECTED by majority vote (else 0)
 *    16      4     payload CRC-32     - checks the text
 *    20      4     header CRC-32      - CRC of bytes 0-19, checks the header itself
 *    24      n     payload            - the text, no '\0'
 *
 *  Error correction (Dec 4): the receiver ID decides who keeps a message, so it is sent three
 *  times (bytes 6, 14, 15). If the header CRC fails, the receiver takes a bit-by-bit majority of
 *  the three copies and checks the CRC again: if it now passes, the address was corrected.
 */
#pragma once

#include <stdint.h>

#define FRAME_HEADER_SIZE   24
#define FRAME_VERSION       1
#define FRAME_TYPE_TEXT     0
#define FRAME_TYPE_PING     3      // "who is online?" - every station that gets it answers
#define FRAME_TYPE_PONG     4      // the answer: "station n is here", sent back to the asker
#define FRAME_BROADCAST     255      // receiver ID that every station accepts
#define FRAME_MAX_PAYLOAD   140      // spec: text messages are 140 characters
#define FRAME_MIN_ID        1
#define FRAME_MAX_ID        254

#define FRAME_FLAG_ENCRYPTED  0x02   // text XOR-encrypted (comms decides the key)
#define FRAME_FLAG_ID_COPIES  0x04   // receiver ID repeated in bytes 14 and 15 (error correction)
#define FRAME_FLAG_VIGENERE   0x08   // with FRAME_FLAG_ENCRYPTED: Vigenere instead of XOR (comms/crypt.h)

extern const unsigned char FRAME_MAGIC[4];   // 'G' '6' 'M' 'S'

struct FrameHeader {
    uint8_t  version;
    uint8_t  type;
    uint8_t  receiver;
    uint8_t  sender;
    uint8_t  priority;
    uint8_t  flags;
    uint16_t msgId;
    uint16_t length;
    uint32_t payloadCrc;   // filled in by frameBuild()
};

// Builds a complete frame (header + payload) into out. Fills in version, magic and both CRCs.
// If h->flags has FRAME_FLAG_ID_COPIES, the receiver ID is also written to bytes 14 and 15.
// Returns the number of bytes written, or 0 if the payload is too long or out is too small.
int frameBuild(const FrameHeader* h, const void* payload, unsigned char* out, int outCapacity);

// Result codes for frameParseHeader()
#define FRAME_OK              0
#define FRAME_ERR_MAGIC      -1   // does not start with "G6MS"
#define FRAME_ERR_HEADER_CRC -2   // header damaged on the wire
#define FRAME_ERR_VERSION    -3   // sent by a newer / different program
#define FRAME_ERR_LENGTH     -4   // payload length out of range

// Checks and decodes the 24 header bytes (magic included). Returns FRAME_OK or an error code.
// tryCorrect: if the header CRC fails, try to repair the receiver ID from its 3 copies.
// *corrected (may be NULL) is set true when that repair made the CRC pass.
int frameParseHeader(const unsigned char header[FRAME_HEADER_SIZE], FrameHeader* out,
                     bool tryCorrect = false, bool* corrected = 0);

// True if a frame with this receiver ID should be kept by station myId: its own ID, broadcast,
// or one of the extra addresses below.
bool frameIsForStation(uint8_t receiverId, int myId);

// COULD (spec): "A receiver can be configured to respond to more than one page address (for
// example, to allow a secretary to monitor messages for several people)". cms.cfg: also_ids=5,7
// Up to FRAME_MAX_EXTRA IDs. Text, recordings and files all use frameIsForStation().
#define FRAME_MAX_EXTRA 8
void frameSetExtraIds(const int* ids, int n);
int  frameGetExtraIds(int* ids, int max);   // returns how many

// Short text for an error code, for the screen ("header CRC failed", ...)
const char* frameErrorText(int code);

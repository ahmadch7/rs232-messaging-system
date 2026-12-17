/*  transfer.h - Sending audio recordings and files over RS-232
 *  Owner: Ahmad
 *
 *  Text messages end with '\0', which cannot work for audio or files: their data contains
 *  every byte value, 0x00 included. So a transfer starts with a small header that says what
 *  is coming and how many bytes, followed by the data, and a CRC-32 to check it arrived intact.
 *
 *  Wire format (all numbers little-endian), version 2 (Dec 4: station IDs and encryption):
 *
 *    offset  size  field
 *    0       4     magic "G6TX"        - lets the receiver find the start of a transfer
 *    4       1     type                - low 4 bits: 1 = audio recording, 2 = file
 *                                          high 4 bits: compression method (codec.h, 0 = none, 1 = RLE)
 *    5       1     name length (0-64)  - file name for type 2, 0 for audio
 *    6       2     param               - sample rate for audio (8000 / 16000), 0 for files
 *    8       4     payload length      - bytes on the wire (after compression and encryption)
 *    12      4     payload CRC-32      - of the bytes on the wire
 *    16      1     receiver ID         - 1-254 = one station, 255 = everyone (same as text frames)
 *    17      1     sender ID
 *    18      1     encryption method   - comms/crypt.h: 0 = none, 1 = XOR, 2 = Vigenere
 *    19      1     reserved (0)
 *    20      4     header CRC-32       - CRC of bytes 0-19 plus the name, rejects garbage headers
 *    24      n     name (n = name length, no '\0')
 *    24+n    ...   payload
 *
 *  Sender: compress (if it gets smaller), then encrypt, then CRC. Receiver: CRC, decrypt,
 *  decompress. A transfer for another station is still read to the end (so the receiver stays
 *  in step with the byte stream) and then thrown away.
 */
#pragma once

#define TRANSFER_MAX_BYTES (1024L * 1024L)   // 1 MB: ~17 min at 9600 baud, ~90 s at 115200

// Sends the recording currently in the audio buffer (record or load it first) out of the Tx port.
// toId: one station (1-254) or 255 = everyone.
bool transferSendAudio(int toId = 255);

// Diagnostics: the NEXT recording or file sent is damaged on purpose after its CRC has been
// worked out, the way a noisy line would do it, so the receiver's handling can be shown.
// mode TRANSFER_TEST_FLIP: flip `bits` random bits. mode TRANSFER_TEST_CUT: stop after 70%.
#define TRANSFER_TEST_FLIP 1
#define TRANSFER_TEST_CUT  2
void transferDamageNext(int mode, int bits);

// Sends any file (up to TRANSFER_MAX_BYTES) out of the Tx port to station toId (255 = everyone).
bool transferSendFile(const char* path, int toId = 255);

// What transferReceive() got
#define TRANSFER_NOTHING  0      // nothing arrived, or cancelled with a key
#define TRANSFER_AUDIO    1      // recording is now in the audio buffer (audioPlay() plays it)
#define TRANSFER_FILE     2      // file saved in TRANSFER_SAVE_FOLDER
#define TRANSFER_NOT_FOR_ME 3    // read to the end, but it was for another station: thrown away
#define TRANSFER_FAILED  -1      // port error, data cut off, or CRC mismatch (recordings: see TRANSFER_DAMAGED_*)

#define TRANSFER_SAVE_FOLDER "C:\\myfiles\\received"

// Waits up to waitSeconds on the Rx port for an audio recording or a file (press a key to cancel).
// Audio is loaded into the audio buffer at the sample rate it was recorded at.
// Files are saved in TRANSFER_SAVE_FOLDER under the sender's file name.
int transferReceive(int waitSeconds);

// Reads the rest of a transfer from an already-open port, after the "G6TX" magic has been read.
// port is a HANDLE* (void* so this header does not need windows.h). Does not close the port.
// The background receiver calls this when it sees "G6TX", so nobody has to press Receive.
int transferReceiveOnPort(void* port, bool showProgress);

// CRC-32 (IEEE 802.3, the one zip and Ethernet use). Exposed so diagnostics can print it.
unsigned long transferCrc32(const void* data, unsigned long length);

// Optional: called as a recording or file is sent or received, so a window can show a
// progress bar. done/total are bytes of data; sending is true for sends. Called from whatever
// thread does the transfer, so keep it short (store the numbers, draw them later).
typedef void (*TransferProgressFn)(unsigned long done, unsigned long total, bool sending);
void transferSetProgressHandler(TransferProgressFn fn);

// What the last transfer that arrived was (for the window: show a BMP, time the transfer).
struct TransferInfo {
    long seq;                    // counts up with every transfer received for this station (0 = none)
    int  result;                 // TRANSFER_AUDIO, TRANSFER_FILE or TRANSFER_FAILED
    int  from, to;               // sender and receiver IDs
    int  compression, crypt;     // methods used (codec.h, crypt.h)
    unsigned long wireBytes;     // bytes on the wire
    unsigned long plainBytes;    // bytes after decrypting and decompressing
    double seconds;              // time from the header to the last byte
    char name[72];               // file name ("" for audio)
    char path[260];              // where the file was saved ("" for audio)
    int  damaged;                // recordings only: 0 = perfect, TRANSFER_DAMAGED_CRC, TRANSFER_DAMAGED_CUT
};

// A recording sent uncompressed or with PCM8 is still played when it arrives damaged (noisy
// power bar): one flipped bit is one click in the sound, not a lost broadcast. Files and RLE
// data are still thrown away on a CRC failure, because there one bad bit ruins everything after it.
#define TRANSFER_DAMAGED_CRC 1   // all bytes arrived but the CRC failed: played with clicks
#define TRANSFER_DAMAGED_CUT 2   // link stopped part way (over half arrived): the rest is silence

// Every transfer sent or received is added to this file (Excel opens it). Used for the
// "errors at various speeds" table: send the test file a few times at each baud rate,
// then read the times and PASS/FAIL results from here.
#define TRANSFER_LOG_PATH "C:\\myfiles\\transfer_log.csv"

bool transferLastReceived(TransferInfo* out);   // false if nothing arrived yet

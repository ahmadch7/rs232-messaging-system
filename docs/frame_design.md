# Message frame design

Coded Messaging System. Author: Ahmad Chahoud.
Code: `src/comms/frame.h`, `frame.cpp`, `frame_reader.cpp`. Tests: `tests/frames/frame_test.cpp`.

## Why a frame

A serial port only delivers a stream of bytes. It does not say where a message starts, who it is for,
or whether a byte was changed by noise. So every text message is sent as a **frame**: a fixed 24-byte header,
then the text. The header lets every station on the line find the start of each message, keep only the
ones addressed to it, and throw away anything damaged.

## Layout (24-byte header + 1 to 140 bytes of text)

All numbers are little-endian and written byte by byte, so the layout does not depend on the compiler.

| Offset | Size | Field | Values / purpose |
|---|---|---|---|
| 0 | 4 | Magic | `G6MS`. The receiver slides a 4-byte window over the stream until it sees this. |
| 4 | 1 | Version | 1. A station rejects a version it does not know instead of misreading it. |
| 5 | 1 | Type | 0 = text, 3 = "who is online?" ping, 4 = "I am here" answer. 1 = audio and 2 = file are reserved. |
| 6 | 1 | Receiver ID | 1-254 = one station, **255 = broadcast** to every station. |
| 7 | 1 | Sender ID | 1-254, the sending station (from Settings or cms.cfg). |
| 8 | 1 | Priority | 0-7, 7 = most urgent. Used by the queue's priority listing. |
| 9 | 1 | Flags | bit 1 = text encrypted (XOR), bit 2 = receiver ID sent three times (error correction). |
| 10 | 2 | Message ID | Counts up on the sender (1-65535), so messages can be told apart and duplicates spotted. |
| 12 | 2 | Payload length | Bytes of text after the header, 1-140. |
| 14 | 2 | Receiver ID copies | With flag bit 2: two more copies of the receiver ID, for error correction. Otherwise 0. |
| 16 | 4 | Payload CRC-32 | Checks the text. |
| 20 | 4 | Header CRC-32 | CRC of bytes 0-19. Checks the header itself, including the address. |
| 24 | n | Payload | The text, no terminating `\0` (the length field says where it ends). |

Example: "Hello" from station 1 to station 2, priority 5, is 24 + 5 = 29 bytes, about 30 ms at 9600 baud.

## What the receiver does with each frame

1. Hunt for `G6MS` (any other bytes are noise and are skipped).
2. Read the other 20 header bytes. Header CRC wrong, unknown version or length out of range: **drop it and say so on screen**.
3. Read the text. Payload CRC wrong: **drop it and say so**, naming the sender and message ID.
4. Receiver ID is not this station and not 255: **ignore it** (counted in the statistics, one line on screen).
5. Otherwise put it in the message queue with sender, receiver, priority, message ID and arrival time,
   and print `>> New message from station n ... - k waiting`.

If the link stops in the middle of a frame for 5 s, the frame is reported as cut off and the hunt starts again.

All of this runs in a **background thread** from the moment the program starts, so the receiving station does
not have to be in a "listen" menu. The only limit is physical: RS-232 has no memory, so the receiving program
has to be running.

## Design choices

- **CRC-32 rather than a simple checksum.** A sum misses two errors that cancel out and any reordering of bytes;
  CRC-32 catches every burst of up to 32 bits. It costs 4 bytes per check.
- **A separate CRC on the header.** The receiver ID decides who keeps the message, so an error in the address is the
  worst case: a damaged header must never deliver a message to the wrong station. Tested: flipping one bit of the
  receiver ID is caught and the frame is dropped.
- **Length field instead of an end marker.** Text could later be compressed or encrypted, and those bytes can
  contain any value, including `\0`.
- **One byte for station IDs.** The spec allows 1 or 2 bytes; 254 stations is far more than needed and
  keeps the header small.
- **Headers on/off switch** (Settings > 6). With headers off, plain `\0`-terminated text is sent, as in the first version. This
  separates a framing fault from a link fault. Both stations must use the same setting.

## Error correction on the receiver ID (added Nov 27)

The receiver ID decides who keeps a message, so it is the field that must survive noise. With error
correction on, the sender writes it three times (bytes 6, 14 and 15). If the header CRC fails, the
receiver takes a bit-by-bit majority vote of the three copies, writes the result into all three and
checks the CRC again:

- CRC now passes: the address was the only damage and it has been **corrected**; the message is kept and
  the screen says so.
- CRC still fails: something else in the header is damaged, or two copies were hit in the same bit;
  the frame is **dropped**. The CRC is the final judge, so a repair can never deliver a message to the
  wrong station.

Tested in tests/frames/frame_test.cpp (damaged main copy, damaged spare copy, two copies hit, damage
outside the address, correction switched off) and with the "Damaged receiver ID" diagnostic.

## Finding other stations ("who is online?", added Dec 1)

A station that does not know anyone's ID sends a type 3 frame to 255. Every running station answers
with a type 4 frame to the asker, after 0.7 s + (its ID x 0.12 s) so that answers on a shared line do
not collide. The asker lists the IDs that answered; every message received also adds its sender to
that list. The window app shows them in the To box, and Reply on a received message fills in the
sender's ID.

## Encryption (optional item)

With encryption on, only the text is XOR-ed with an 8-bit key (Devin's xorCrypt); the header stays
readable so every station can still see who the message is for. Flag bit 1 tells the receiver to
decrypt with its key. Both stations need the same key (Settings).

## Compression of recordings and files

Recordings and files use the transfer header (transfer.h). Its type byte now carries the compression
method in the top 4 bits (0 none, 1 RLE), so the receiver decompresses whatever arrives without being
told. The sender only compresses when the result is smaller: plain RLE usually makes 16-bit audio
bigger, so the program says so and sends it uncompressed.
Library RLE (and Huffman), which drops in behind the same two functions.

## Test results (Nov 27)

`tests/frames/frame_test.cpp`, no cable needed: 15 of 15 PASS (good frame, broadcast, frame for another station
ignored, flipped receiver-ID bit caught by the header CRC, flipped text bit caught by the payload CRC, noise and
partial magic words skipped, recovery after errors, cut-off frame, headers-off text, transfer start).

Two copies of cms.exe on com0com (station 1 on COM5, station 2 on COM6), station 2 sitting in the main menu:
message to station 2 kept, message to station 3 ignored, broadcast kept, 5 fortune messages kept and listed in
priority order, reply from station 2 to station 1 kept, 20 KB file and a 10 s recording received in the
background with CRC PASS (the recording played on its own).

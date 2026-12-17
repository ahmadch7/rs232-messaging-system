# src/comms - RS-232 link and frames

**Author: Ahmad Chahoud**

| File | What it is |
|---|---|
| `rs232.h / rs232.cpp` | Low-level port code (open, write, read, close). Based on RS232Comm sample code by Michael A. Galle. |
| `comms.h / comms.cpp` | What the menu calls: send text, receive text, listen, loopback tests (two-port and single-port with pins 2-3 jumpered), list ports, change port/baud. |
| `frame.h / frame.cpp` | The message frame: 24-byte header (magic "G6MS", version, type, receiver ID, sender ID, priority, flags, message ID, length, payload CRC-32, header CRC-32) + text. Layout in frame.h and docs/designs/frame_design.md. |
| `frame_reader.h / frame_reader.cpp` | Finds frames in the byte stream, checks both CRCs and the receiver ID. No Windows code, tested by tests/frames/frame_test.cpp. |
| `receiver.h / receiver.cpp` | Background receiver thread: always listening from program start, queues messages for this station or 255, ignores the rest, reports damaged frames, receives recordings/files on its own, reconnects if the adapter is unplugged. |
| `crc.h / crc.cpp` | CRC-32 shared by frames and transfers. |
| `transfer.h / transfer.cpp` | Sends and receives an audio recording or a file: 20-byte header (magic "G6TX", type, name length, sample rate, length, payload CRC-32, header CRC-32), then the data in 1 KB chunks with progress. Format is described at the top of transfer.h. |

Port settings (rs232.cpp): 8N1, no XON/XOFF and no hardware handshake, because binary data contains 0x11/0x13
and a simple null-modem cable has no CTS/DSR wires. Write timeout scales with the baud rate.


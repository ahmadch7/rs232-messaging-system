# Coded Messaging System

Two or more Windows PCs exchanging text messages, voice recordings and files over an RS-232 serial cable,
with framing, CRC-32 error detection, compression and encryption. Written in C/C++ with the plain Win32 API:
no frameworks, nothing to install on the target PC.

![Messages page of the window version](docs/images/01_messages_inbox.png)

## What it does

- **Text messages** up to 140 characters with a priority (0-7), to one station or to everyone (ID 255).
- **Voice recordings** (5-15 s at 8 or 16 kHz) recorded, sent and played on the other station.
- **Any file up to 1 MB**, checked end to end with CRC-32. A received BMP opens in its own window.
- **Background receiver thread**: each station listens from start-up, keeps frames addressed to its own ID or 255,
  ignores the rest and reports damaged frames. No "start the receiver first".
- **Priority queue** of incoming messages (by arrival or by priority) and a **binary-search-tree phonebook**
  of senders, both saved to disk.
- **Compression**: lossless RLE, or lossy 8-bit PCM for recordings (half the bytes on the wire).
- **Encryption**: XOR (1-byte key) or Vigenere (password) on text, recordings and files, with a raw vs. decrypted view.
- **Names instead of numbers**: a station name hashes (djb2) to an ID 1-254; collisions are refused.
- **Live COM port table** that follows USB adapters being plugged in and unplugged.
- Two front ends on the same modules: a console program (`cms.exe`) and a window program (`cms_gui.exe`).

| Audio & files | Settings | Phonebook |
|---|---|---|
| ![Audio and files page](docs/images/02_audio_files.png) | ![Settings page](docs/images/03_settings.png) | ![Phonebook window](docs/images/06_phonebook.png) |

## How it works

![Block diagram](docs/images/block_diagram.png)

**Message frame** (`src/comms/frame.h`, full layout in [docs/frame_design.md](docs/frame_design.md)):
a 24-byte header (magic, version, type, receiver ID, sender ID, priority, flags, message ID, length,
payload CRC-32, header CRC-32) followed by the text. The receiver slides a 4-byte window over the byte stream
to find the magic, then checks both CRCs before it trusts anything in the header. With error correction on, the receiver ID
is sent three times so a station can repair it when noise damages one copy.

**Transfers** (`src/comms/transfer.h`): a 20-byte header (name, length, sample rate, payload CRC-32,
header CRC-32), then the data in 1 KB chunks with progress reporting.

**Port settings**: 8N1 with no XON/XOFF and no hardware handshake, because binary data contains 0x11/0x13
and a 3-wire null-modem cable has no CTS/DSR lines. Write timeouts scale with the baud rate.

## Tested on real hardware

Two PCs, FTDI USB-to-RS-232 adapters and a null-modem cable:

- Text, a 20 KB file containing all 256 byte values, and a 10 s voice clip all arrived with **CRC PASS** and
  identical SHA-256 hashes on both ends.
- A 160 KB recording took **166.7 s at 9600 baud**, matching the 10 bits per byte on the wire (8N1).
- **115200 baud** was the fastest rate that passed in both directions on the real cable.
- The real cable exposed a bug the virtual COM ports hid: closing the port discarded the last byte still in
  the FTDI chip's buffer. Fixed by draining the transmit buffer before closing the port.

## Tech stack

C / C++17 · Win32 API (serial I/O, waveIn/waveOut audio, SetupAPI, common controls) · CMake ·
Visual Studio 2022 · multithreading · CRC-32 · RLE / PCM8 compression · Git

## Build and run

Requirements: Windows 10/11 and Visual Studio 2022 with *Desktop development with C++* (includes CMake).

1. *File > Open > Folder...* and pick the repo folder. Wait for **CMake generation finished**.
2. Pick `cms_gui.exe` (window) or `cms.exe` (console) as the startup item and press **Ctrl+F5**.

The build makes three programs: `cms_gui.exe`, `cms.exe` and `home_station.exe` (the early C prototype).
The C runtime is linked statically, so the .exe can be copied to a second PC and run there.

No serial hardware? Install [com0com](https://sourceforge.net/projects/com0com/) to get two virtual COM ports
joined by a virtual cable, run two copies of the program and give each its own station ID and port.
Step-by-step setup and tests: [docs/BUILD_AND_RUN.md](docs/BUILD_AND_RUN.md).

Default Vigenere key: `cms-demo` (set your own under Settings; both stations must match).

## Repository layout

```
CMakeLists.txt     builds cms.exe, cms_gui.exe and home_station.exe
gui/               window version (Win32)
src/
  main.cpp         console entry point
  comms/           RS-232 port, frames, CRC-32, background receiver, transfers, codecs, encryption
  audio/           recording/playback, RLE, XOR
  data/            queue, phonebook (BST), settings file, saved inbox, station names
  ui/              console menus
prototypes/        first home station prototype in C
tests/             stand-alone tests (frames, RLE/XOR, PCM8)
docs/              frame design, build and test guide, images
```

## My role

I built the communication layer and the window application, and put the modules together:

- **RS-232 link** (`src/comms/rs232`, `comms`, `portlist`): port setup, loopback tests, live COM port table.
- **Frame format and parser** (`frame`, `frame_reader`, `crc`): 24-byte header, double CRC-32, receiver-ID repair.
- **Background receiver thread** (`receiver`) and the **file/audio transfer protocol** (`transfer`).
- **Encryption and codec layer** (`crypt`, `codec`): Vigenere, and the plumbing that lets the receiver
  decode whatever compression/encryption method a message arrived with.
- **Window version** (`gui/gui_main.cpp`), **station names** (`names`), **saved inbox** (`inbox_store`),
  relay mode, the real-cable testing and the fix for the FTDI last-byte bug.
- Project plan, schedule and weekly status reporting.

## Credits

Built as a three-person team project.

- **Devin**: audio recording/playback, RLE compression, XOR encryption and the PCM8 lossy codec
  (`src/audio`, PCM8 in `src/comms/codec.cpp`, `tests/compression`, `tests/pcm8`).
- **Aaron**: message queue, BST phonebook, console menus, settings file format and the first home station
  prototype (`src/data/queue*`, `src/data/phonebook*`, `src/ui`, `prototypes/home_station`).
- `src/audio/sound.*` and `src/comms/rs232.*` are based on Windows sample code by Michael A. Galle.
- `src/audio/bcl_rle.*` is the RLE coder from Marcus Geelnard's Basic Compression Library (zlib license, notice kept in the files).

## Limitations

- XOR and Vigenere are classical ciphers: they show where encryption sits in the pipeline, not real security.
  A real system would use an authenticated cipher such as AES-GCM with a proper key exchange.
- Windows only (Win32 serial and audio APIs).
- One sender at a time per link; a station's receiver pauses while it is sending a long transfer.

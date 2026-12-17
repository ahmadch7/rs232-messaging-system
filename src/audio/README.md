# src/audio - recording, playback, compression, XOR

**Author: Devin** (integration into the main program by Ahmad)

| File | What it is |
|---|---|
| `sound.h / sound.cpp` | Windows waveIn / waveOut wrapper. Based on sample code by Michael Galle; Devin made the sample rate adjustable and sized the buffer for 15 s at 16 kHz. |
| `audio.h / audio.cpp` | What the menus call: record, play, save, load, set duration (10-15 s) and sample rate (8000/16000 Hz). |
| `rle.h / rle.cpp` | Run-length encoding: `rleCompress` / `rleDecompress`, (count, value) pairs, runs up to 255. Returns bytes written or -1. Output can be up to 2x the input. |
| `bcl_rle.h / bcl_rle.cpp` | RLE coder from Marcus Geelnard's Basic Compression Library (zlib license), used by `rle.cpp`. |
| `xor_crypt.h / xor_crypt.cpp` | `xorCrypt`: XOR every byte with a 1-byte key; the same call encrypts and decrypts. |

Measured: on a 10 s, 8 kHz recording RLE gives 160,000 -> 294,864 bytes (0.54:1). 16-bit audio rarely repeats the
same byte, so RLE makes speech bigger; that is why the lossy PCM8 codec (`src/comms/codec.cpp`) exists.
Stand-alone tests: `tests/compression`, `tests/pcm8`.

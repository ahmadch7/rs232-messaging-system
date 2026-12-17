# tests/compression - stand-alone tests for RLE and XOR

**Author: Devin**

Each file has its own `main()`, so they live here and are NOT part of the main program
(the CMake build only compiles `src/`).

| Test | What it checks |
|---|---|
| `rle_test.cpp` | 600 zero bytes (runs longer than 255) compress to 6 bytes and decompress back unchanged |
| `xor_test.cpp` | XOR with key 15 gives the expected bytes, and XOR again gives the original back |
| `audio_compression_test.cpp` | RLE on `C:\myfiles\recording.dat` (10 s at 8 kHz = 160,000 bytes): sizes, ratio, round trip |

Build and run from the repository root (Developer Command Prompt for VS):

    cl /EHsc /I. tests\compression\rle_test.cpp src\audio\rle.cpp src\audio\bcl_rle.cpp
    cl /EHsc /I. tests\compression\xor_test.cpp src\audio\xor_crypt.cpp
    cl /EHsc /I. tests\compression\audio_compression_test.cpp src\audio\rle.cpp src\audio\bcl_rle.cpp

Results: rle_test PASS, xor_test PASS, audio RLE 160,000 -> 294,864 bytes (ratio 0.54:1), round trip PASS.

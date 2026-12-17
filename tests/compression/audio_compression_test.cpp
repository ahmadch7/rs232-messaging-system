/*
File: audio_compression_test.cpp
Author: Devin
Date: November 26, 2026
Description: Tests RLE compression on a 10-second audio recording, calculates the compression ratio and verifies lossless data recovery.
*/

#include <stdio.h>
#include <string.h>
#include "src/audio/rle.h"

int main()
{
    // Allocate audio buffers
    static unsigned char original[160000];
    static unsigned char compressed[320000];
    static unsigned char decompressed[160000];

    // Open recorded audio file
    FILE* file = fopen("C:\\myfiles\\recording.dat", "rb");

    if (file == nullptr)
    {
        printf("Unable to open recording.dat\n");
        return 1;
    }

    // Read recorded audio
    int originalSize = fread(original, 1, sizeof(original), file);

    // Verify recording size
    if (originalSize != sizeof(original) || fgetc(file) != EOF || ferror(file))
    {
        printf("Unexpected recording size or read error.\n");
        fclose(file);
        return 1;
    }

    fclose(file);

    // Compress recorded audio
    int compressedSize = rleCompress(original, originalSize, compressed, sizeof(compressed));

    if (compressedSize <= 0)
    {
        printf("Compression failed.\n");
        return 1;
    }

    // Decompress recorded audio
    int decompressedSize = rleDecompress(compressed, compressedSize, decompressed, sizeof(decompressed));

    if (decompressedSize < 0)
    {
        printf("Decompression failed.\n");
        return 1;
    }

    // Calculate compression results
    double ratio = (double)originalSize / compressedSize;

    double reduction =
        ((double)originalSize - compressedSize)
        / originalSize * 100;

    // Verify data integrity
    bool pass = (originalSize == decompressedSize) &&
        (memcmp(original, decompressed, originalSize) == 0);

    // Display results
    printf("\n--- Audio RLE Compression Test ---\n");
    printf("Recording duration: 10 seconds\n");
    printf("Sample rate: 8000 Hz\n");
    printf("Bits per sample: 16\n");

    printf("Original size: %d bytes\n", originalSize);
    printf("Compressed size: %d bytes\n", compressedSize);
    printf("Decompressed size: %d bytes\n", decompressedSize);

    printf("Compression ratio: %.2f:1\n", ratio);
    printf("Percentage reduction: %.2f%%\n", reduction);

    if (pass)
        printf("Data integrity: PASS\n");
    else
        printf("Data integrity: FAIL\n");

    return pass ? 0 : 1;
}
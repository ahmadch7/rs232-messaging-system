/*
File: rle_test.cpp
Author: Devin
Date: November 26, 2026
Description: Standalone test program for verifying RLE compression and decompression functionality.
*/



#include <stdio.h>
#include <string.h>
#include "src/audio/rle.h"

int main()
{
    // Test 4 - Run exceeding 255 bytes
    unsigned char original[600] = {0};

    // Allocate output buffers
    unsigned char compressed[1200];
    unsigned char decompressed[600];

    int originalSize = sizeof(original);

    // Compress original data
    int compressedSize = rleCompress(original, originalSize, compressed, sizeof(compressed));

    if (compressedSize <= 0)
    {
        printf("Compression failed.\n");
        return 1;
    }

    // Decompress data
    int decompressedSize = rleDecompress(
        compressed, compressedSize,
        decompressed, sizeof(decompressed));

    if (decompressedSize < 0)
    {
        printf("Decompression failed.\n");
        return 1;
    }

    // Display original data
    printf("Original data: ");

    for (int i = 0; i < originalSize; i++)
        printf("%d ", original[i]);

    // Display compressed data
    printf("\nCompressed data: ");

    for (int i = 0; i < compressedSize; i++)
        printf("%d ", compressed[i]);

    // Display decompressed data
    printf("\nDecompressed data: ");

    for (int i = 0; i < decompressedSize; i++)
        printf("%d ", decompressed[i]);

    // Display buffer sizes
    printf("\nOriginal size: %d bytes\n", originalSize);
    printf("Compressed size: %d bytes\n", compressedSize);
    printf("Decompressed size: %d bytes\n", decompressedSize);

    // Calculate compression ratio
    double ratio = (double)originalSize / compressedSize;           // double converts the integer to a floating point value so that the division retains decimal places. 

    printf("Compression ratio: %.2f:1\n", ratio);

    // Verify lossless compression
    bool pass = (originalSize == decompressedSize) && (memcmp(original, decompressed, originalSize) == 0);      // memcmp function compares the contents of two memory buffers byte by byte. Returns 0 when both buffer are identical. 

    if (pass)
        printf("Data integrity: PASS\n");
    else
        printf("Data integrity: FAIL\n");

    return pass ? 0 : 1;
}

/*
 pcm8_test.cpp
 Author: Devin
 
 Tests the 8-bit PCM lossy compression implementation.

 The purpose of this test is to verify:
 1. Compression reduces the original data size by 50%.
 2. Decompression restores the original data size.
 3. The most significant byte of each sample is preserved.
 4. The least significant byte is replaced with zero.
 */

#include <stdio.h>
#include "comms/codec.h"

// Displays the contents of a byte array in hexadecimal.
void printBytes(const unsigned char* data, int size)
{
    for (int i = 0; i < size; i++)
    {
        printf("%02X ", (unsigned int)data[i]);
    }

    printf("\n");
}

int main()
{
    // Four 16-bit PCM samples.
    // Each sample occupies two bytes in little-endian format.
    unsigned char original[] = {
        0xC3, 0x5A,
        0x81, 0x24,
        0xF2, 0x73,
        0x19, 0x42
    };

    // Buffers for compressed and decompressed data.
    unsigned char compressed[8];
    unsigned char decompressed[8];

    // Determine the original data size in bytes.
    int originalSize = sizeof(original);

    // Compress the original data using method 3 (PCM8).
    int compressedSize = codecCompress(
        CODEC_PCM8,
        original,
        originalSize,
        compressed,
        sizeof(compressed)
    );

    // Check whether compression was successful.
    if (compressedSize == -1)
    {
        printf("Compression failed.\n");
        return 1;
    }

    // Decompress the compressed data back into 16-bit PCM.
    int decompressedSize = codecDecompress(
        CODEC_PCM8,
        compressed,
        compressedSize,
        decompressed,
        sizeof(decompressed)
    );

    // Check whether decompression was successful.
    if (decompressedSize == -1)
    {
        printf("Decompression failed.\n");
        return 1;
    }

    // Display the results.
    printf("===== PCM8 COMPRESSION TEST =====\n\n");

    printf("Compression method: %s\n\n",
           codecName(CODEC_PCM8));

    printf("Original size: %d bytes\n", originalSize);
    printf("Compressed size: %d bytes\n", compressedSize);
    printf("Decompressed size: %d bytes\n\n", decompressedSize);

    // Display the contents of each array.
    printf("Original bytes:     ");
    printBytes(original, originalSize);

    printf("Compressed bytes:   ");
    printBytes(compressed, compressedSize);

    printf("Decompressed bytes: ");
    printBytes(decompressed, decompressedSize);

    // Calculate the compression ratio.
    double ratio = (double)originalSize / compressedSize;

    // Calculate the percentage reduction in data size.
    double reduction =
        (1.0 - (double)compressedSize / originalSize) * 100;

    printf("\nCompression ratio: %.2f:1\n", ratio);
    printf("Data reduction: %.2f%%\n\n", reduction);

    // Verify the compressed and decompressed sizes.
    bool passed = compressedSize == originalSize / 2 &&
                  decompressedSize == originalSize;

    // Verify that the upper byte is preserved and
    // the lower byte is replaced with zero.
    for (int i = 0; i < originalSize / 2; i++)
    {
        if (decompressed[2 * i] != 0 ||
            decompressed[2 * i + 1] != original[2 * i + 1])
        {
            passed = false;
        }
    }

    // Display the final test result.
    if (passed)
    {
        printf("PCM8 TEST: PASS\n");
    }
    else
    {
        printf("PCM8 TEST: FAIL\n");
    }

    return passed ? 0 : 1;
}


/*
 File: pcm8_audio_test.cpp
 Author: Devin
 Description: Tests 8-bit PCM lossy compression on a 10-second audio recording.

 Displays original, compressed and decompressed sizes, compression ratio and first bytes.
 */

 
#include <stdio.h>
#include "comms/codec.h"

// Displays the first 16 bytes of a data buffer.
void printBytes(const unsigned char* data, int size)
{
    for (int i = 0; i < 16 && i < size; i++)
    {
        printf("%02X ", (unsigned int)data[i]);
    }

    printf("\n");
}

int main()
{
    // Recording parameters
    const int seconds = 10;
    const int sampleRate = 8000;
    const int bytesPerSample = 2;

    // Calculate the original audio size.
    // 10 seconds * 8000 samples/sec * 2 bytes/sample
    const int audioSize =
        seconds * sampleRate * bytesPerSample;

    // Allocate memory for the audio data.
    // PCM8 compression reduces the size by half.
    static unsigned char original[audioSize];
    static unsigned char compressed[audioSize / 2];
    static unsigned char decompressed[audioSize];

    // Open the existing recording in binary read mode.
    FILE* file = fopen("C:\\myfiles\\recording.dat", "rb");

    // Check whether the file opened successfully.
    if (file == nullptr)
    {
        printf("Unable to open recording.dat\n");
        return 1;
    }

    // Read the recorded audio into the original buffer.
    int originalSize = fread(
        original, 1, sizeof(original), file
    );

    // Verify that the file contains exactly 160,000 bytes.
    // EOF confirms that there are no additional bytes.
    if (originalSize != audioSize ||
        fgetc(file) != EOF || ferror(file))
    {
        printf("Unexpected recording size or read error.\n");
        fclose(file);
        return 1;
    }

    fclose(file);

    // Compress the original 16-bit PCM audio
    // using our new PCM8 compression method.
    int compressedSize = codecCompress(
        CODEC_PCM8,
        original,
        originalSize,
        compressed,
        sizeof(compressed)
    );

    // Check whether compression was successful.
    if (compressedSize <= 0)
    {
        printf("Compression failed.\n");
        return 1;
    }

    // Decompress the 8-bit audio back into 16-bit PCM.
    int decompressedSize = codecDecompress(
        CODEC_PCM8,
        compressed,
        compressedSize,
        decompressed,
        sizeof(decompressed)
    );

    // Check whether decompression was successful.
    if (decompressedSize <= 0)
    {
        printf("Decompression failed.\n");
        return 1;
    }

    // Calculate the compression ratio.
    double ratio =
        (double)originalSize / compressedSize;

    // Calculate the percentage reduction in data size.
    double reduction =
        ((double)originalSize - compressedSize)
        / originalSize * 100;

    // Estimate serial transmission time.
    // 8N1 uses 10 transmitted bits per data byte:
    // 1 start bit + 8 data bits + 1 stop bit.
    double originalTime =
        originalSize * 10.0 / 115200;

    double compressedTime =
        compressedSize * 10.0 / 115200;

    // Display the recording information.
    printf("\n===== PCM8 AUDIO COMPRESSION TEST =====\n\n");

    printf("Recording duration: %d seconds\n", seconds);
    printf("Sample rate: %d Hz\n", sampleRate);
    printf("Original bits per sample: 16\n");
    printf("Compressed bits per sample: 8\n");

    // Display the data sizes.
    printf("\nOriginal size: %d bytes\n", originalSize);
    printf("Compressed size: %d bytes\n", compressedSize);
    printf("Decompressed size: %d bytes\n", decompressedSize);

    // Display the first bytes for comparison.
    printf("\nOriginal first bytes:\n");
    printBytes(original, originalSize);

    printf("\nCompressed first bytes:\n");
    printBytes(compressed, compressedSize);

    printf("\nDecompressed first bytes:\n");
    printBytes(decompressed, decompressedSize);

    // Display compression performance.
    printf("\nCompression ratio: %.2f:1\n", ratio);
    printf("Data reduction: %.2f%%\n", reduction);

    printf("\nEstimated transmission times at 115200 baud:\n");
    printf("Original: %.2f seconds\n", originalTime);
    printf("Compressed: %.2f seconds\n", compressedTime);
    printf("Time saved: %.2f seconds\n",
           originalTime - compressedTime);

    // Verify the expected data sizes.
    bool passed =
        compressedSize == originalSize / 2 &&
        decompressedSize == originalSize;

    // Verify every reconstructed audio sample.
    // The upper byte must match the original.
    // The lower byte must be zero.
    for (int i = 0; i < originalSize / 2; i++)
    {
        if (decompressed[2 * i] != 0 ||
            decompressed[2 * i + 1] != original[2 * i + 1])
        {
            passed = false;
        }
    }

    printf("\nPCM8 AUDIO TEST: %s\n",
           passed ? "PASS" : "FAIL");

    if (!passed)
    {
        return 1;
    }

    // Save the reconstructed audio to a separate file.
    // This preserves the original recording.
    FILE* output = fopen(
        "C:\\myfiles\\pcm8_decompressed.dat", "wb"
    );

    if (output == nullptr)
    {
        printf("Unable to save decompressed audio.\n");
        return 1;
    }

    int written = fwrite(
        decompressed, 1, decompressedSize, output
    );

    int closeResult = fclose(output);

    if (written != decompressedSize || closeResult != 0)
    {
        printf("Error saving decompressed audio.\n");
        return 1;
    }

    printf("\nDecompressed audio saved successfully.\n");

    return 0;
}

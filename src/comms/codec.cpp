
/*  codec.cpp - Compression method table (see codec.h)
 *  Owner: Ahmad
 */

#include "comms/codec.h"
#include "audio/rle.h"
#include <string.h>


// ============================================================
// Devin: 8-bit PCM lossy audio compression
// ============================================================


/*

PCM - Pulse Code Modulation. PCM represents an analog audio signal as a series of digital samples. Our audio system uses 16 bit PCM, meaning each audio sample occupies 16 bits (2 bytes) of memory

To reduce transmission times, we compress each sample from 16 bits to 8 bits by discarding its least significant byte. 16 bits gets compressed to 8 bits for example
Compression ratio: 2:1 50% data reduction

This is consideered lossy compression becuase some of the orignial audio information is permanently removed. This method is intended for signed 16 bit, little endian PCM audio only. 

*/

// Compresses 16-bit PCM audio into 8-bit PCM data. Each original audio sample contains two bytes. We keep the most significant byte and discard the least significant byte, reducing the data size by 50%.

// in  = original audio data. n   = number of input bytes
// out = compressed audio data. cap = output buffer capacity in bytes

/*
    Compression Function:

 in is a pointer to the original audio data. n is the total number of input bytes
 out is the pointer to the compressed output buffer. cap is the maximum capacity of the output buffer in bytes
 
 Returns:
 Number of compressed bytes, or -1 if an error occurs. The static keyword makes this function private to this source file.
 
*/
static int pcm8Compress(const unsigned char* in, int n, unsigned char* out, int cap)
{
    // Check that the input and output buffers are valid. Each original sample must contain exactly two bytes
    if (!in || !out || n < 2 || n % 2 != 0 || cap < n / 2)
        return -1;

    // Calculate the number of original audio samples
    int samples = n / 2;

    // Loop through the each original audio samples. Keep only the most significant byte of each sample
    for (int i = 0; i < samples; i++)
    {
        out[i] = in[2 * i + 1];                 // in[2 * i] = least significant byte (LSB). in[2 * i + 1] = most significant byte (MSB). Keep MSB and discard the LSB
    }

    // Return the compressed size in bytes
    return samples;

    // Each compressed sample now occupies one byte. Consequently, the number of compressed bytes will be equal to the number of original smaples. The compressed data is half the original size. 
}


// Decompresses 8-bit PCM data back into 16-bit PCM audio.
// The discarded least significant byte is replaced with zero.The original audio size is restored, but some precision is permanently lost.

/*
 Function parameters:
 
 in is a pointer to the compressed audio data. n is the number of compressed bytes
 out is the pointer to the reconstructed audio buffer. cap is the maximum capacity of the output buffer in bytes
 
 Returns: Number of decompressed bytes, or -1 if an error occurs.
 
 Decompression converts each 8-bit compressed sample back into a 16-bit PCM sample. The discarded lower byte cannot be recovered. Instead, it is replaced with zero.
 */

static int pcm8Decompress(const unsigned char* in, int n, unsigned char* out, int cap)
{
    // Check that the output buffer can hold the restored audio.
    if (!in || !out || n <= 0 || n > cap / 2)                      // Checks if the pointers are valid (not NULL), ensure there is compressed audio data, and enough space for the decompressed data.
        return -1;

    // Loop through each compressed 8-bit audio sample to reconstruct each 16-bit audio sample.
    for (int i = 0; i < n; i++)
    {
        out[2 * i] = 0;           // Restore least significant byte with zero. The original value of this byte has been lost. 
        out[2 * i + 1] = in[i];   // Restore the most significant byte using the value retained during the compression
    }

    // Return the decompressed size in bytes.
    return n * 2;

      // Example:
    
        // Original sample:      0x5AC3
        // Compressed sample:    0x5A
        // Decompressed sample:  0x5A00
        // The reconstructed sample is approximately equal to the original, but has reduced precision.
}

// ============================================================
// End of Devin's PCM8 compression implementation
// ============================================================


// Determines whether a compresssion method is implemented. Returns true if the selected method is available. Huffman is not currenlty implemented. 
bool codecAvailable(int method)
{
    return method == CODEC_NONE || method == CODEC_RLE || method == CODEC_PCM8;         // Includes Devin's newly added PCM8
}

const char* codecName(int method)
{
    switch (method) {
    case CODEC_NONE:    return "none";
    case CODEC_RLE:     return "RLE";
    case CODEC_HUFFMAN: return "Huffman";
    case CODEC_PCM8:    return "PCM8";
    default:            return "unknown";
    }
}


// Calls the appropriate compression function according to the selected compresssion method. 
int codecCompress(int method, const unsigned char* in, int n, unsigned char* out, int cap)
{
    switch (method) {
    case CODEC_NONE:
        if (n > cap) return -1;
        memcpy(out, in, (size_t)n);
        return n;

    case CODEC_RLE:
        return rleCompress(in, n, out, cap);            // Existing BCL RLE lossless compression

    case CODEC_PCM8:
        return pcm8Compress(in, n, out, cap);           // Devin's 16-bit to 8-bit compression

    default:
        return -1;          // Selected compresssion method is not supported. 
    }
}

// Calls the appropriate decompression function according to the compression method identified in the transfer header.

int codecDecompress(int method, const unsigned char* in, int n, unsigned char* out, int cap)
{
    switch (method) {
    case CODEC_NONE:
        if (n > cap) return -1;
        memcpy(out, in, (size_t)n);
        return n;

    case CODEC_RLE:
        return rleDecompress(in, n, out, cap);          // Existing BCL RLE lossless decompression

    case CODEC_PCM8:
        return pcm8Decompress(in, n, out, cap);         // Devin's 8-bit to 16-bit decompression

    default:
        return -1;              // Selected method is not supported
    }
}


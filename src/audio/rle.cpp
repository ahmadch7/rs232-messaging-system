/*
File: rle.cpp
Author: Devin
Date Created: November 26, 2026
Last Updated: November 30, 2026
Description: Implementation of lossless Run-Length Encoding (RLE) compression and decompression. Utilizing using the Basic Compression Library (BCL)
// RLE algorithm developed by Marcus Geelnard.
*/
#include "rle.h"
#include "bcl_rle.h"

// Compress the data using the Basic Compression Library (BCL)
// RLE algorithm developed by Marcus Geelnard.

int rleCompress(const unsigned char* input, int inputSize, unsigned char* output, int outputCapacity)
// Const unsigned char* is the pointer to the original data. inputsize is the numbver of original bytes.
// unsigned char8 is the pointer to the ouptut buffer storing the compressed data. output capacity is the maximum number of bytes that the output buffer can hold. 

// Returns: the total number of compressed bytes, including the 4 byte header. Returns -1 if compression fails or the parameters are invalid. 

{
    // Validate pointers and buffer sizes
    if (input == nullptr || output == nullptr)                     // Prevent accessing invalid memory locations
        return -1;

    if (inputSize < 0 || outputCapacity < 4)                       // Ensure the input size is valid and the output buffer has at least 4 bytes available for the orignial size
        return -1;

    // Convert original size to unsigned integer
    unsigned int originalSize = static_cast<unsigned int>(inputSize);             // BLC uses unsigned integers to represent bufffer sizes.

    // Calculate worst-case BCL compressed size
    unsigned int requiredSize = originalSize + originalSize / 256 + 1;      // RLE does not always reduce the size of the original data. BCL's maximum compressed size is: (257 / 256) * originalSize + 1

        // This accounts for the possible expansion of the data and the marker byte used by the BCL algorithm
    
    
   

    // Ensure sufficient output space
    if (originalSize > 0 && requiredSize > static_cast<unsigned int>(outputCapacity - 4))     // Worst case compresssed data, excludiing the 4-byte header. This prevents BCL from writing beyond the allocated buffer      
        return -1;

    // Store original size in the first four bytes
    output[0] = originalSize & 0xFF;
    output[1] = (originalSize >> 8) & 0xFF;             // The bitwise operation (& 0xFF) isolates 8 bits. 
    output[2] = (originalSize >> 16) & 0xFF;            // The right shift operattion (>>) moves the desired byte into the least significant postion
    output[3] = (originalSize >> 24) & 0xFF;

         // The bytes are stored in little-endian order: Least significant byte first, most significant byte last.

    // Handle empty input
    if (originalSize == 0)              // No compression is necessary if the input contains zero bytes. Only the 4-byte original size header is returned. 
        return 4;

    // Compress using the Basic Compression Library

    // None repeating bytes are generally just copied directly. Const_cast removes the const qualifier to BCL's function decleration. Output + 4 starts writting after our orignial size header. 
    // outputCapacity - 4 reserves those first 4 bytes
    unsigned int compressedSize = RLE_Compress(const_cast<unsigned char*>(input), originalSize, output + 4, static_cast<unsigned int>(outputCapacity - 4));

    // Check whether compression failed
    if (compressedSize == 0)                    // BCL returns 0 if compression fails. Our wrapper returns -1 to maintian the originla CMS interface. 
        return -1;

    // Return compressed size including the four-byte header
    return static_cast<int>(compressedSize + 4);                // The total includes both the BCL compressed data and the 4 byte orginal size header
}

// Decompresses data using the Basic Compression Library (BCL)
// RLE algorithm developed by Marcus Geelnard.

// input is the pointer to the compressed data. inputSize is the total compressed size, including the 4-byte header.
// output is the buffer used to store the reconstructed original data. outputCapacity is the maximum number of bytes the output buffer can hold.

// It returns the number of decompressed bytes. Returns -1 if decompression fails or the input is invalid.

int rleDecompress(const unsigned char* input, int inputSize,
                  unsigned char* output, int outputCapacity)
{
    // Validate input and output pointers.
    if (input == nullptr || output == nullptr)              // Prevent accessing invalid memory locations.
        return -1;

    // The compressed input must contain at least the
    if (inputSize < 4 || outputCapacity < 0)                // 4-byte original-size header.
        return -1;


    // Reconstruct the original uncompressed size. Read the first four bytes in little endian order. Each byte is converted to an unsigned integer before
    // shifting it into its original 32 bit position.
    unsigned int originalSize = static_cast<unsigned int>(input[0]) | (static_cast<unsigned int>(input[1]) << 8) | (static_cast<unsigned int>(input[2]) << 16) | (static_cast<unsigned int>(input[3]) << 24);  // The bitwise OR operator (|) combines the four bytes.


    // Validate the output buffer capacity. The reconstructed data must fit inside the output buffer.
    // This prevents writing beyond allocated memory.

    if (originalSize > static_cast<unsigned int>(outputCapacity))
        return -1;


    // Handle empty input. An empty original message should contain only the 4-byte size header.

    if (originalSize == 0)
        return inputSize == 4 ? 0 : -1;

    // Non-empty BCL data requires at least a marker byte and one additional encoded byte.
    if (inputSize < 6)
        return -1;


    // Validate the BCL compressed data.

    // BCL does not fully check for truncated input. We examine the encoded structure before decompression to prevent invalid memory access. This section validates the data without writing anything into the decompressed output buffer.

    unsigned char marker = input[4];

    int pos = 5;                   // Current compressed byte index
    unsigned int decodedSize = 0; // Expected decompressed size

    while (pos < inputSize)
    {
        unsigned char symbol = input[pos++];
        unsigned int count = 1;

        // A marker indicates a specially encoded sequence.
        if (symbol == marker)
        {
            // Ensure that the repetition count exists
            if (pos >= inputSize)
                return -1;

            count = input[pos++];

            // Counts 0, 1 and 2 represent repetitions of the marker byte itself.
            if (count > 2)
            {
                // If the highest bit is set, BCL uses two bytes to represent the repetition count
                if (count & 0x80)
                {
                    if (pos >= inputSize)
                        return -1;

                    count = ((count & 0x7F) << 8)
                            | input[pos++];
                }

                // Ensure that the repeated symbol exists.
                if (pos >= inputSize)
                    return -1;

                ++pos;
            }

            // BCL stores repetition counts as count minus one. Add one to recover the actual repetition count.
            ++count;
        }

        // Ensure that the decoded sequence does not exceed the original size stored in the header
        if (count > originalSize - decodedSize)
            return -1;

        decodedSize += count;
    }

    // The compressed data must reconstruct exactly the number of bytes specified in the original-size header.
    if (decodedSize != originalSize)
        return -1;


    // Decompress using the BCL RLE algorithm.

    // input + 4 skips our original-size header. inputSize - 4 gives the actual BCL compressed size.originalSize specifies the expected decompressed size
    // const_cast matches BCL's non-const pointer parameter.BCL does not modify the compressed input data

    unsigned int decompressedSize = RLE_Uncompress(const_cast<unsigned char*>(input + 4), static_cast<unsigned int>(inputSize - 4), output, originalSize);


    // Verify the successful decompression.
    if (decompressedSize != originalSize)           // The number of reconstructed bytes must match the original size stored in the header.
        return -1;


    // Return the total number of decompressed bytes
    return static_cast<int>(decompressedSize);
}




/*
File: xor_crypt.cpp
Author: Devin
Date: November 26, 2026
Description: Implementation of XOR encryption and decryption using a single-byte key.
*/

#include "xor_crypt.h"

int xorCrypt(const unsigned char* input, int inputSize, unsigned char* output, int outputCapacity, unsigned char key)
{
    // Check buffer sizes
    if (inputSize < 0 || outputCapacity < inputSize)
        return -1;

        // Unlike the RLE, XOR produces no additional ouput. The output is exactly the same size as its input. Consequently, we can check whether sufficient memory is available before processing any data


    // Check pointers
    if (input == nullptr || output == nullptr)
        return -1;

    // Apply XOR to each byte
    for (int i = 0; i < inputSize; i++)     // iterates through every byte in the input array, performing the XOR opperation with the key
    {
        output[i] = input[i] ^ key;     // Store the result in the output array
    }

    return inputSize;       // Every input byte produces exactly one output byte, so the number of bytes processed is equal to inputSize
}
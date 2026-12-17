/*
File: xor_crypt.h
Author: Devin
Date: November 26, 2026
Description: Function declaration for XOR encryption and decryption.
*/

#pragma once

// XOR encryption and decryption
int xorCrypt(const unsigned char* input, int inputSize, unsigned char* output, int outputCapacity, unsigned char key);
/*
    - input is the pointer to the original or encyrpted data. input size is the number of input bytes. 
    - ouput is the pointer to the deination buffer. outputCapacity is the Available output memory in bytes. 
    - key is the 8-bit encyrption or decryption key
This is very similar to the RLE function decleration. The only new parameter being the key.
*/







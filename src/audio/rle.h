/*
File: rle.h
Author: Devin
Date: November 26, 2026
Description: Function declarations for RLE compression and decompression.
*/

#pragma once        // Prevents repeated inclusion of the header.

// RLE compression 
// Returning int represetning the nuimber of bytes written, or -1 on faliure. 
int rleCompress(const unsigned char* input, int inputSize, unsigned char* output, int outputCapacity);    // unassigned char represents the indavidual byte (0-255 on our system). Const prevents the modification of the orginial data through the input pointer

// RLE decompression
int rleDecompress(const unsigned char* input, int inputSize, unsigned char* output, int outputCapacity);

/*  codec.h - Compression methods for recordings and files sent over RS-232
 *  Owner: Ahmad (plumbing). The compression code itself is Devin's.
 *
 *  Every transfer header says which method was used (top 4 bits of the type byte), so the
 *  receiver decompresses whatever arrives without being told: the spec's "receiving software
 *  must dynamically determine the compression method in use". The sender's setting only decides
 *  what it sends.
 *
 *  To add a method (for example Huffman): give it a number below, add a case in codec.cpp to
 *  codecCompress / codecDecompress / codecName.
 */
#pragma once


// Compression method numbers. Each algorithm has its own unique identifier

#define CODEC_NONE      0
#define CODEC_RLE       1     // Basic Compression Library RLE
#define CODEC_HUFFMAN   2     // reserved: not built yet
#define CODEC_PCM8      3     // Devin: 8-bit lossy audio compression
#define CODEC_COUNT     4     // Total number of identifiers

// Compresses n bytes into out (capacity cap). Returns the compressed size, or -1 if the method is not available or out is too small (the caller then sends the data uncompressed).
int codecCompress(int method, const unsigned char* in, int n, unsigned char* out, int cap);

// Returns the reconstructed size, or -1 on invalid data / too small a buffer. PCM8 is lossy, so reconstructed sample values may differ from the original
int codecDecompress(int method, const unsigned char* in, int n, unsigned char* out, int cap);

const char* codecName(int method);        // "none", "RLE", "Huffman", "PCM8"
bool        codecAvailable(int method);   // false for methods not built yet
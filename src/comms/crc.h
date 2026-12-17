/*  crc.h - CRC-32 used by every frame and transfer
 *  Owner: Ahmad
 *
 *  Standard CRC-32 (IEEE 802.3, the one in zip and Ethernet): reflected, polynomial
 *  0xEDB88320, start 0xFFFFFFFF, final XOR 0xFFFFFFFF. Check value: "123456789" -> CBF43926.
 *  Kept in its own file with no Windows code, so the frame tests can run on any PC.
 */
#pragma once

unsigned long crc32Compute(const void* data, unsigned long length);

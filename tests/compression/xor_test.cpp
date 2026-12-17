/*
File: xor_test.cpp
Author: Devin
Date: November 26, 2026
Description: Standalone test program for verifying XOR encryption, decryption and data integrity.
*/



#include <stdio.h>
#include <string.h>
#include "src/audio/xor_crypt.h"

int main()
{
    // Original test data
    unsigned char original[] = {10, 20, 30, 40, 50};
    unsigned char key = 15;

    // Allocate output buffers
    unsigned char encrypted[5];
    unsigned char decrypted[5];

    int originalSize = sizeof(original);

    // Encrypt original data
    int encryptedSize = xorCrypt(original, originalSize, encrypted, sizeof(encrypted), key);

    if (encryptedSize < 0)
    {
        printf("Encryption failed.\n");
        return 1;
    }

    // Decrypt using the same key
    int decryptedSize = xorCrypt(encrypted, encryptedSize, decrypted, sizeof(decrypted), key);

    if (decryptedSize < 0)
    {
        printf("Decryption failed.\n");
        return 1;
    }

    // Display original data
    printf("Original data: ");

    for (int i = 0; i < originalSize; i++)
        printf("%d ", original[i]);

    // Display encrypted data
    printf("\nEncrypted data: ");

    for (int i = 0; i < encryptedSize; i++)
        printf("%d ", encrypted[i]);

    // Display decrypted data
    printf("\nDecrypted data: ");

    for (int i = 0; i < decryptedSize; i++)
        printf("%d ", decrypted[i]);

    // Display key and buffer sizes
    printf("\nEncryption key: %d\n", key);
    printf("Original size: %d bytes\n", originalSize);
    printf("Encrypted size: %d bytes\n", encryptedSize);
    printf("Decrypted size: %d bytes\n", decryptedSize);

    // Verify expected encrypted data
    unsigned char expected[] = {5, 27, 17, 39, 61};

    bool encryptionPass =
        (encryptedSize == sizeof(expected)) && (memcmp(encrypted, expected, sizeof(expected)) == 0);

    // Verify recovered data
    bool pass = (originalSize == decryptedSize) && (memcmp(original, decrypted, originalSize) == 0);

    if (encryptionPass)
        printf("Encryption test: PASS\n");
    else
        printf("Encryption test: FAIL\n");

    if (pass)
        printf("Data integrity: PASS\n");
    else
        printf("Data integrity: FAIL\n");

    return (pass && encryptionPass) ? 0 : 1;
}

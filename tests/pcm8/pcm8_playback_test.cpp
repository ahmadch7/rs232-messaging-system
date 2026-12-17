
/*
 pcm8_playback_test.cpp
 Author: Devin

 Compares the original audio recording with  the reconstructed PCM8 recording.
 */

#include <stdio.h>
#include "audio/sound.h"

// Plays a raw 16-bit PCM audio file.
bool playFile(const char* filename)
{
    // Ten seconds of audio at 8000 samples per second.
    const int samples = 80000;

    static short buffer[samples];

    // Open the audio file.
    FILE* file = fopen(filename, "rb");

    if (file == nullptr)
    {
        printf("Unable to open audio file.\n");
        return false;
    }

    // Read the 16-bit audio samples into memory.
    int samplesRead = fread(
        buffer, sizeof(short), samples, file
    );

    fclose(file);

    // Verify the expected number of samples.
    if (samplesRead != samples)
    {
        printf("Unexpected number of samples.\n");
        return false;
    }

    // Configure playback at 8000 Hz.
    SetSampleRate(8000);

    // Initialize the Windows playback device.
    if (!InitializePlayback())
    {
        printf("Playback initialization failed.\n");
        return false;
    }

    // Play the audio using the existing sound functions.
    int result = PlayBuffer(buffer, samplesRead);

    // Release the playback device.
    ClosePlayback();

    return result != 0;
}

int main()
{
    printf("===== PCM8 AUDIO QUALITY TEST =====\n");

    printf("\nPress ENTER to play the original recording.");
    getchar();

    if (!playFile("C:\\myfiles\\recording.dat"))
        return 1;

    printf("\nPress ENTER to play the decompressed recording.");
    getchar();

    if (!playFile("C:\\myfiles\\pcm8_decompressed.dat"))
        return 1;

    printf("\nPlayback comparison completed.\n");

    return 0;
}

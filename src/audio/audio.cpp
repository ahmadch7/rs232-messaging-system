/*  audio.cpp - Audio functions the menu calls
 *  Owner: Devin
 *
 *  Logic from Devin's test main.cpp (Nov 19): duration 10-15 s, sample rate 8000/16000 Hz,
 *  record, play back, save to C:\myfiles\recording.dat and load it again.
 *  Integrated into the shared program by Ahmad: same steps, split into functions,
 *  and C:\myfiles is created automatically if it does not exist.
 */
#include "audio/audio.h"
#include "audio/sound.h"
#include "audio/recordings.h"   // option 7 (Ahmad, Dec 3)
#include "ui/menu.h"          // readInt(), readLine()
#include <windows.h>
#include <stdio.h>
#include <string.h>

// Buffer defined in sound.cpp, sized for the longest recording (RECORD_TIME s at MAX_SAMPLES_SEC)
extern short iBigBuf[];
extern long  lBigBufSize;

static int  g_recordSeconds   = AUDIO_DEFAULT_SECONDS;
static int  g_sampleRate      = SAMPLES_SEC;
static long g_recordedSamples = 0;   // how many samples in iBigBuf are real audio

// ---------------------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------------------
bool audioSetRecordSeconds(int seconds)
{
    if (seconds < AUDIO_MIN_SECONDS || seconds > RECORD_TIME) return false;
    g_recordSeconds = seconds;
    return true;
}

bool audioSetSampleRate(int samplesPerSec)
{
    if (samplesPerSec != SAMPLES_SEC && samplesPerSec != MAX_SAMPLES_SEC) return false;
    g_sampleRate = samplesPerSec;
    return true;
}

int  audioGetRecordSeconds(void)   { return g_recordSeconds; }
int  audioGetSampleRate(void)      { return g_sampleRate; }
long audioGetRecordedSamples(void) { return g_recordedSamples; }

// ---------------------------------------------------------------------------------------
// Record / play
// ---------------------------------------------------------------------------------------
bool audioRecord(void)
{
    long samples = (long)g_recordSeconds * g_sampleRate;   // fits: buffer is RECORD_TIME * MAX_SAMPLES_SEC
    SetSampleRate(g_sampleRate);                           // must be set before the device is opened

    if (!InitializeRecording()) {
        printf("\n  Recording device failed to initialize. Is a microphone connected?\n");
        return false;
    }
    printf("  Recording %d s at %d Hz - speak now.\n  ", g_recordSeconds, g_sampleRate);
    int ok = RecordBuffer(iBigBuf, samples);
    CloseRecording();

    g_recordedSamples = ok ? samples : 0;
    printf(ok ? "\n  Recording done (%ld samples).\n" : "\n  Recording timed out.\n", samples);
    return ok != 0;
}

bool audioPlay(void)
{
    if (g_recordedSamples == 0) {
        printf("  Nothing to play yet - record or load first.\n");
        return false;
    }
    SetSampleRate(g_sampleRate);
    if (!InitializePlayback()) {
        printf("  Playback device failed to initialize.\n");
        return false;
    }
    printf("  Playing %ld samples at %d Hz...\n", g_recordedSamples, g_sampleRate);
    int ok = PlayBuffer(iBigBuf, g_recordedSamples);
    ClosePlayback();
    return ok != 0;
}

// ---------------------------------------------------------------------------------------
// Save / load (raw 16-bit samples, no header - same as Devin's test program)
// ---------------------------------------------------------------------------------------
// Creates the folder part of a path like C:\myfiles\recording.dat if it is missing
static void makeFolderFor(const char* path)
{
    char folder[MAX_PATH];
    strncpy(folder, path, sizeof(folder) - 1);
    folder[sizeof(folder) - 1] = '\0';
    char* lastSlash = strrchr(folder, '\\');
    if (lastSlash != NULL) {
        *lastSlash = '\0';
        CreateDirectoryA(folder, NULL);   // does nothing if it already exists
    }
}

bool audioSaveToFile(const char* path)
{
    if (g_recordedSamples == 0) {
        printf("  Nothing to save yet - record first.\n");
        return false;
    }
    makeFolderFor(path);
    FILE* f = fopen(path, "wb");
    if (!f) {
        printf("  Unable to open %s for writing.\n", path);
        return false;
    }
    size_t written = fwrite(iBigBuf, sizeof(short), (size_t)g_recordedSamples, f);
    fclose(f);
    printf("  Saved %zu samples (%d Hz) to %s\n", written, g_sampleRate, path);
    return written == (size_t)g_recordedSamples;
}

bool audioLoadFromFile(const char* path)
{
    FILE* f = fopen(path, "rb");
    if (!f) {
        printf("  Unable to open %s - save a recording first.\n", path);
        return false;
    }
    size_t samplesRead = fread(iBigBuf, sizeof(short), (size_t)lBigBufSize, f);
    fclose(f);
    g_recordedSamples = (long)samplesRead;
    printf("  Loaded %zu samples from %s\n", samplesRead, path);
    printf("  (Plays at the current rate, %d Hz - use the rate it was recorded at.)\n", g_sampleRate);
    return samplesRead > 0;
}

// ---------------------------------------------------------------------------------------
// Buffer access for the RS-232 transfer (added by Ahmad, Nov 24)
// ---------------------------------------------------------------------------------------
const short* audioGetSamples(void) { return iBigBuf; }
long audioGetMaxSamples(void)      { return lBigBufSize; }

bool audioSetSamples(const short* samples, long count, int sampleRate)
{
    if (count <= 0 || count > lBigBufSize) return false;
    if (!audioSetSampleRate(sampleRate))   return false;   // 8000 or 16000 only
    memcpy(iBigBuf, samples, (size_t)count * sizeof(short));
    g_recordedSamples = count;
    return true;
}

// ---------------------------------------------------------------------------------------
// Menus
// ---------------------------------------------------------------------------------------
void audioRecordPlayTest(void)
{
    if (audioRecord()) audioPlay();
}

void audioMenu(void)
{
    for (;;) {
        printf("\n--- Audio ---\n");
        printf("  Duration: %d s | Sample rate: %d Hz | In buffer: %ld samples\n",
               g_recordSeconds, g_sampleRate, g_recordedSamples);
        printf(" 1. Record\n");
        printf(" 2. Play back\n");
        printf(" 3. Save recording to %s\n", AUDIO_DEFAULT_FILE);
        printf(" 4. Load recording from file and play it\n");
        printf(" 5. Set recording duration (%d-%d s)\n", AUDIO_MIN_SECONDS, RECORD_TIME);
        printf(" 6. Set sample rate (%d or %d Hz)\n", SAMPLES_SEC, MAX_SAMPLES_SEC);
        printf(" 7. Received recordings (every one that arrived, play any of them)\n");
        printf(" 0. Back\n");

        int choice = readInt("Choice: ");
        switch (choice) {
        case 1: audioRecord(); break;
        case 2: audioPlay(); break;
        case 3: audioSaveToFile(AUDIO_DEFAULT_FILE); break;
        case 4: if (audioLoadFromFile(AUDIO_DEFAULT_FILE)) audioPlay(); break;
        case 5: {
            int s = readInt("Seconds to record: ");
            if (!audioSetRecordSeconds(s)) printf("  Choose %d to %d seconds.\n", AUDIO_MIN_SECONDS, RECORD_TIME);
            break;
        }
        case 6: {
            int r = readInt("Sample rate (8000 or 16000): ");
            if (!audioSetSampleRate(r)) printf("  Choose 8000 or 16000 Hz.\n");
            break;
        }
        case 7: recordingsMenu(); break;
        case 0: return;
        default: printf("  Not an option.\n");
        }
    }
}

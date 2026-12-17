/*  audio.h - Audio functions the menu calls
 *  Owner: Devin
 *
 *  The Windows sound code is in sound.h / sound.cpp (Devin's version of Michael Galle's sample code:
 *  adjustable sample rate, buffer sized for 15 s at 16 kHz).
 *  These functions are Devin's test program (record, play, save, load, choose duration and
 *  sample rate) split into pieces the menu can call. Integrated by Ahmad, Nov 19.
 */
#pragma once

#define AUDIO_MIN_SECONDS 5        // 5, 8, 10 or 15 s in the window
#define AUDIO_DEFAULT_SECONDS 10
#define AUDIO_DEFAULT_FILE "C:\\myfiles\\recording.dat"

// ---- Settings ----
bool audioSetRecordSeconds(int seconds);      // 5 to 15, returns false if out of range
bool audioSetSampleRate(int samplesPerSec);   // 8000 or 16000, returns false otherwise
int  audioGetRecordSeconds(void);
int  audioGetSampleRate(void);
long audioGetRecordedSamples(void);           // 0 = nothing recorded or loaded yet

// ---- Actions ----
bool audioRecord(void);                       // records into the buffer with the current settings
bool audioPlay(void);                         // plays whatever is in the buffer
bool audioSaveToFile(const char* path);       // raw 16-bit samples, same format as Devin's test program
bool audioLoadFromFile(const char* path);     // loads raw samples into the buffer (plays at the current sample rate)

// ---- Buffer access (used by comms/transfer.cpp to send / receive a recording) ----
const short* audioGetSamples(void);           // the recorded samples (audioGetRecordedSamples() of them)
long audioGetMaxSamples(void);                // buffer size in samples (15 s at 16 kHz)
// Copies received samples into the buffer and switches to their sample rate, so they play
// at the right speed. Returns false if count is too big or the rate is not 8000/16000.
bool audioSetSamples(const short* samples, long count, int sampleRate);

// ---- Menus ----
void audioMenu(void);                         // audio submenu (main menu option 4)
void audioRecordPlayTest(void);               // diagnostic: record, then play straight back

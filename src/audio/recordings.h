/*  recordings.h - every recording that arrives is kept, so it can be played again any time
 *  Owner: Ahmad
 *
 *  Before this, a received recording went into the one audio buffer: it played once and the
 *  next recording (or your own) replaced it. Now the receiver also saves each one as a .wav
 *  file in RECORDINGS_FOLDER, named by the time it arrived. The app lists them on the
 *  Audio & files page (Received recordings) and the console in Audio menu option 7.
 *
 *  .wav (16-bit mono PCM) so the files also open in any music player, Audacity, etc.
 *  Playing one uses its own buffer: your own recording in the audio buffer is left alone.
 */
#pragma once

#define RECORDINGS_FOLDER "C:\\myfiles\\received\\recordings"
#define RECORDINGS_MAX    200

struct RecordingInfo {
    char   path[260];     // full path of the .wav file
    char   when[40];      // "Dec 3, 6:19:05 PM" (from the file name)
    double seconds;       // length
    int    rate;          // samples per second (8000 or 16000)
};

// Saves samples as RECORDINGS_FOLDER\rec_YYYY-MM-DD_HH-MM-SS.wav. savedPath (optional) gets
// the file name. Returns false if the folder or file could not be written.
bool recordingsSave(const short* samples, long count, int sampleRate, char* savedPath = 0, int cap = 0);

// Fills out[] with the saved recordings, newest first; returns how many.
int  recordingsList(RecordingInfo* out, int max);

// Plays one saved recording (blocks until it has finished).
bool recordingsPlay(const char* path);

bool recordingsDelete(const char* path);

// Goes up by one every time a recording is saved or deleted (the app refreshes its list then).
long recordingsVersion(void);

// Console: list the received recordings and play one (Audio menu option 7).
void recordingsMenu(void);

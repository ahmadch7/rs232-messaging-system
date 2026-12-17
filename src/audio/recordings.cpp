/*  recordings.cpp - keeps every received recording as a .wav file (see recordings.h)
 *  Owner: Ahmad
 */
#include "audio/recordings.h"
#include "audio/audio.h"
#include "audio/sound.h"
#include "ui/menu.h"          // readInt() for the console menu

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static volatile LONG g_version = 0;

long recordingsVersion(void) { return g_version; }

static void makeFolders(void)
{
    CreateDirectoryA("C:\\myfiles", NULL);
    CreateDirectoryA("C:\\myfiles\\received", NULL);
    CreateDirectoryA(RECORDINGS_FOLDER, NULL);
}

static void put16(unsigned char* p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void put32(unsigned char* p, unsigned long v) { put16(p, v & 0xFFFF); put16(p + 2, (unsigned)(v >> 16)); }
static unsigned get16(const unsigned char* p) { return p[0] | (p[1] << 8); }
static unsigned long get32(const unsigned char* p) { return get16(p) | ((unsigned long)get16(p + 2) << 16); }

bool recordingsSave(const short* samples, long count, int sampleRate, char* savedPath, int cap)
{
    if (!samples || count <= 0 || sampleRate <= 0) return false;
    makeFolders();
    time_t now = time(NULL);
    struct tm t;
    localtime_s(&t, &now);
    char base[MAX_PATH], path[MAX_PATH];
    snprintf(base, sizeof base, "%s\\rec_%04d-%02d-%02d_%02d-%02d-%02d", RECORDINGS_FOLDER,
             t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
    snprintf(path, sizeof path, "%s.wav", base);
    for (int n = 2; GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES && n < 100; n++)   // two in one second
        snprintf(path, sizeof path, "%s_%d.wav", base, n);

    // 44-byte WAV header: RIFF / WAVE / "fmt " (PCM, mono, 16-bit) / "data"
    unsigned long dataBytes = (unsigned long)count * 2;
    unsigned char h[44];
    memcpy(h, "RIFF", 4);      put32(h + 4, 36 + dataBytes);
    memcpy(h + 8, "WAVE", 4);  memcpy(h + 12, "fmt ", 4);
    put32(h + 16, 16);         put16(h + 20, 1);  put16(h + 22, 1);
    put32(h + 24, (unsigned long)sampleRate);     put32(h + 28, (unsigned long)sampleRate * 2);
    put16(h + 32, 2);          put16(h + 34, 16);
    memcpy(h + 36, "data", 4); put32(h + 40, dataBytes);

    FILE* f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(h, 1, 44, f) == 44 && fwrite(samples, 2, (size_t)count, f) == (size_t)count;
    ok = (fclose(f) == 0) && ok;
    if (!ok) { DeleteFileA(path); return false; }
    if (savedPath && cap > 0) snprintf(savedPath, (size_t)cap, "%s", path);
    InterlockedIncrement(&g_version);
    return true;
}

// Reads the format and the position of the samples. Returns false if it is not 16-bit mono PCM.
static bool readWavInfo(FILE* f, int* rate, unsigned long* dataBytes, long* dataOffset)
{
    unsigned char h[12];
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return false;
    bool fmtOk = false;
    for (;;) {
        unsigned char c[8];
        if (fread(c, 1, 8, f) != 8) return false;
        unsigned long size = get32(c + 4);
        if (!memcmp(c, "fmt ", 4)) {
            unsigned char fmt[16];
            if (size < 16 || fread(fmt, 1, 16, f) != 16) return false;
            fmtOk = get16(fmt) == 1 && get16(fmt + 2) == 1 && get16(fmt + 14) == 16;
            *rate = (int)get32(fmt + 4);
            if (size > 16) fseek(f, (long)(size - 16 + (size & 1)), SEEK_CUR);
        } else if (!memcmp(c, "data", 4)) {
            *dataBytes = size;
            *dataOffset = ftell(f);
            return fmtOk;
        } else {
            fseek(f, (long)(size + (size & 1)), SEEK_CUR);
        }
    }
}

// "rec_2026-12-03_18-19-05.wav" -> "Dec 3, 6:19:05 PM"
static void whenFromName(const char* name, char* out, int cap)
{
    int y, mo, d, hh, mi, ss;
    static const char* const MON[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    if (sscanf(name, "rec_%d-%d-%d_%d-%d-%d", &y, &mo, &d, &hh, &mi, &ss) == 6 && mo >= 1 && mo <= 12)
        snprintf(out, (size_t)cap, "%s %d, %d:%02d:%02d %s", MON[mo - 1], d, hh % 12 == 0 ? 12 : hh % 12, mi, ss, hh < 12 ? "AM" : "PM");
    else
        snprintf(out, (size_t)cap, "%s", name);
}

static int newestFirst(const void* a, const void* b)
{
    return strcmp(((const RecordingInfo*)b)->path, ((const RecordingInfo*)a)->path);   // names are timestamps
}

int recordingsList(RecordingInfo* out, int max)
{
    int n = 0;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(RECORDINGS_FOLDER "\\*.wav", &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (n >= max) break;
        RecordingInfo* r = &out[n];
        snprintf(r->path, sizeof r->path, "%s\\%s", RECORDINGS_FOLDER, fd.cFileName);
        FILE* f = fopen(r->path, "rb");
        int rate = 0;
        unsigned long bytes = 0;
        long off = 0;
        bool ok = f && readWavInfo(f, &rate, &bytes, &off) && rate > 0;
        if (f) fclose(f);
        if (!ok) continue;
        r->rate = rate;
        r->seconds = (double)(bytes / 2) / rate;
        whenFromName(fd.cFileName, r->when, sizeof r->when);
        n++;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    qsort(out, (size_t)n, sizeof(RecordingInfo), newestFirst);
    return n;
}

bool recordingsPlay(const char* path)
{
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    int rate = 0;
    unsigned long bytes = 0;
    long off = 0;
    if (!readWavInfo(f, &rate, &bytes, &off) || (rate != SAMPLES_SEC && rate != MAX_SAMPLES_SEC)) { fclose(f); return false; }
    long count = (long)(bytes / 2);
    short* buf = (short*)malloc((size_t)count * 2 + 2);
    bool ok = buf && fseek(f, off, SEEK_SET) == 0 && fread(buf, 2, (size_t)count, f) == (size_t)count;
    fclose(f);
    if (ok) {
        SetSampleRate(rate);                      // its own rate; put ours back afterwards
        ok = InitializePlayback() != 0;
        if (ok) { ok = PlayBuffer(buf, count) != 0; ClosePlayback(); }
        SetSampleRate(audioGetSampleRate());
    }
    free(buf);
    return ok;
}

bool recordingsDelete(const char* path)
{
    if (!DeleteFileA(path)) return false;
    InterlockedIncrement(&g_version);
    return true;
}

void recordingsMenu(void)
{
    static RecordingInfo list[RECORDINGS_MAX];
    for (;;) {
        int n = recordingsList(list, RECORDINGS_MAX);
        printf("\n--- Received recordings (%s) ---\n", RECORDINGS_FOLDER);
        if (n == 0) { printf("  None yet. Every recording that arrives is saved here.\n"); return; }
        for (int i = 0; i < n && i < 20; i++)
            printf(" %2d. %-22s %4.1f s  %5d Hz\n", i + 1, list[i].when, list[i].seconds, list[i].rate);
        if (n > 20) printf("     (%d older ones in the folder)\n", n - 20);
        int c = readInt("Number to play (0 = back): ");
        if (c <= 0) return;
        if (c > n || c > 20) { printf("  Not on the list.\n"); continue; }
        printf("  Playing the recording from %s...\n", list[c - 1].when);
        if (!recordingsPlay(list[c - 1].path)) printf("  Could not play it.\n");
    }
}

/*  names.cpp - Names instead of station numbers (spec SHOULD S1). See names.h.
 *  Owner: Ahmad
 */
#include "data/names.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>

static char g_name[NAMES_MAX][NAMES_LEN];
static int  g_id[NAMES_MAX];
static int  g_count = 0;
static char g_refused[NAMES_MAX][NAMES_LEN + 40];   // "Name (ID 57 is already Devin)"
static int  g_refusedCount = 0;
static bool g_loaded = false;

// Copies s without spaces at the start or end
static void trimCopy(char* out, int cap, const char* s)
{
    while (*s == ' ' || *s == '\t') s++;
    int n = (int)strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) n--;
    if (n > cap - 1) n = cap - 1;
    memcpy(out, s, (size_t)n);
    out[n] = '\0';
}

int namesHash(const char* name)
{
    char t[NAMES_LEN];
    trimCopy(t, sizeof t, name ? name : "");
    if (!t[0]) return -1;
    unsigned long h = 5381;                                  // djb2 (Dan Bernstein)
    for (const char* p = t; *p; p++) h = h * 33 + (unsigned char)tolower((unsigned char)*p);
    return (int)(h % 254) + 1;                               // 1-254: 0 unused, 255 = everyone
}

static void writeStarterFile(void)
{
    CreateDirectoryA("C:\\myfiles", NULL);
    FILE* f = fopen(NAMES_FILE, "w");
    if (!f) return;
    fprintf(f, "# CMS - station names (names instead of numbers)\n"
               "# One name per line. Each name is turned into a station ID 1-254 by a hash (djb2).\n"
               "# Two names that give the same ID are a collision: the second one is refused.\n"
               "# Use the same file on every station. To use a name: type it as the Station ID\n"
               "# in Settings on that PC, and type it in the To box on the PC that sends.\n"
               "Alice\nBob\nCarol\nDave\n");
    fclose(f);
}

int namesLoad(void)
{
    g_count = 0;
    g_refusedCount = 0;
    g_loaded = true;
    FILE* f = fopen(NAMES_FILE, "r");
    if (!f) { writeStarterFile(); f = fopen(NAMES_FILE, "r"); }
    if (!f) return 0;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        char n[NAMES_LEN];
        trimCopy(n, sizeof n, line);
        if (!n[0] || n[0] == '#' || isdigit((unsigned char)n[0])) continue;
        int id = namesHash(n);
        int clash = -1;
        bool same = false;
        for (int i = 0; i < g_count; i++) {
            if (_stricmp(g_name[i], n) == 0) { same = true; break; }   // listed twice: ignore
            if (g_id[i] == id) { clash = i; break; }
        }
        if (same) continue;
        if (clash >= 0) {
            if (g_refusedCount < NAMES_MAX)
                snprintf(g_refused[g_refusedCount++], sizeof g_refused[0], "%s (ID %d is already %s)", n, id, g_name[clash]);
            continue;
        }
        if (g_count < NAMES_MAX) {
            snprintf(g_name[g_count], NAMES_LEN, "%s", n);
            g_id[g_count++] = id;
        }
    }
    fclose(f);
    return g_count;
}

static void ensure(void) { if (!g_loaded) namesLoad(); }

int namesCount(void) { ensure(); return g_count; }

const char* namesGet(int i, int* id)
{
    ensure();
    if (i < 0 || i >= g_count) return NULL;
    if (id) *id = g_id[i];
    return g_name[i];
}

const char* namesFor(int id)
{
    ensure();
    for (int i = 0; i < g_count; i++) if (g_id[i] == id) return g_name[i];
    return NULL;
}

int namesLookup(const char* text, char* why, int whyCap)
{
    ensure();
    char t[NAMES_LEN];
    trimCopy(t, sizeof t, text ? text : "");
    if (!t[0] || isdigit((unsigned char)t[0])) {
        if (why) snprintf(why, (size_t)whyCap, "not a name");
        return -1;
    }
    for (int i = 0; i < g_count; i++) if (_stricmp(g_name[i], t) == 0) return g_id[i];
    int id = namesHash(t);
    const char* owner = namesFor(id);
    if (owner) {
        if (why) snprintf(why, (size_t)whyCap, "\"%s\" gives ID %d, which is already %s (collision)", t, id, owner);
        return -1;
    }
    return id;
}

int namesCollisions(char* report, int cap)
{
    ensure();
    if (report && cap > 0) {
        report[0] = '\0';
        for (int i = 0; i < g_refusedCount; i++) {
            size_t len = strlen(report);
            snprintf(report + len, (size_t)cap - len, "%s%s", i ? ", " : "", g_refused[i]);
        }
    }
    return g_refusedCount;
}

void namesPrint(void)
{
    ensure();
    printf("  Names from %s (hash: djb2 of the name in lower case, %% 254 + 1)\n", NAMES_FILE);
    if (g_count == 0) printf("  (no names)\n");
    for (int i = 0; i < g_count; i++) printf("    %-20s -> station %d\n", g_name[i], g_id[i]);
    for (int i = 0; i < g_refusedCount; i++) printf("    REFUSED: %s\n", g_refused[i]);
}

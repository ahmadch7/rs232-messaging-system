/*  config.cpp - Reading and writing cms.cfg (see config.h)
 *  Owner: Aaron (format) / Ahmad (main program loader)
 */
#include "data/config.h"
#include "comms/comms.h"
#include "comms/receiver.h"
#include "comms/codec.h"
#include "comms/crypt.h"
#include "data/names.h"
#include "comms/frame.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static char g_path[MAX_PATH] = "";
static char g_fortune[MAX_PATH] = "";
static char g_fortuneName[128] = "fortunes.txt";

// Folder of cms.exe, with a trailing backslash
static void exeFolder(char* out, size_t size)
{
    char exe[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, exe, sizeof(exe));
    if (n == 0 || n >= sizeof(exe)) { snprintf(out, size, ".\\"); return; }
    char* slash = strrchr(exe, '\\');
    if (slash) slash[1] = '\0';
    snprintf(out, size, "%s", exe);
}

static bool fileExists(const char* path)
{
    DWORD a = GetFileAttributesA(path);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static void resolvePaths(void)
{
    char folder[MAX_PATH];
    exeFolder(folder, sizeof(folder));
    if (g_path[0] == '\0') {
        snprintf(g_path, sizeof(g_path), "%scms.cfg", folder);
        if (!fileExists(g_path) && fileExists("cms.cfg")) {
            GetFullPathNameA("cms.cfg", sizeof(g_path), g_path, NULL);   // fall back to the current folder
        }
    }
    // fortune file: absolute path as given, otherwise next to cms.exe
    if (strchr(g_fortuneName, ':') || g_fortuneName[0] == '\\') snprintf(g_fortune, sizeof(g_fortune), "%s", g_fortuneName);
    else snprintf(g_fortune, sizeof(g_fortune), "%s%s", folder, g_fortuneName);
}

static char* trim(char* s)
{
    while (isspace((unsigned char)*s)) s++;
    char* e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = '\0';
    return s;
}

static bool isOn(const char* v) { return !_stricmp(v, "on") || !_stricmp(v, "1") || !_stricmp(v, "yes") || !_stricmp(v, "true"); }

bool configLoad(void)
{
    resolvePaths();
    FILE* f = fopen(g_path, "r");
    if (!f) {
        printf("  No cms.cfg yet - using defaults. Settings (7) -> Save settings creates one.\n");
        return false;
    }
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char* hash = strchr(line, '#');
        if (hash) *hash = '\0';
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char* key = trim(line);
        char* val = trim(eq + 1);
        if (!*key || !*val) continue;

        if      (!_stricmp(key, "station_id")) {
            bool byName = !(val[0] >= '0' && val[0] <= '9');
            int id = byName ? namesLookup(val) : atoi(val);   // a number or a name (hashed, names.txt)
            if (!commsSetStationId(id)) printf("  cms.cfg: station_id %s is not 1-254 or a usable name, ignored.\n", val);
            else if (byName) commsSetStationName(val);       // a name typed here is also shown to others
        }
        else if (!_stricmp(key, "station_name")) {         // the name shown to others ("" = number only)
            if (!commsSetStationName(val)) printf("  cms.cfg: station_name %s has characters that cannot be sent, ignored.\n", val);
        }
        else if (!_stricmp(key, "relay"))      commsSetRelay(isOn(val));
        else if (!_stricmp(key, "also_ids")) {           // extra addresses: "5,7" (numbers or names)
            int ids[FRAME_MAX_EXTRA], n = 0;
            for (char* tok = strtok(val, ", "); tok && n < FRAME_MAX_EXTRA; tok = strtok(NULL, ", ")) {
                int id = (tok[0] >= '0' && tok[0] <= '9') ? atoi(tok) : namesLookup(tok);
                if (id >= FRAME_MIN_ID && id <= FRAME_MAX_ID) ids[n++] = id;
                else printf("  cms.cfg: also_ids entry %s is not 1-254 or a usable name, ignored.\n", tok);
            }
            frameSetExtraIds(ids, n);
        }
        else if (!_stricmp(key, "com_port"))   { commsSetTxPort(val); commsSetRxPort(val); }
        else if (!_stricmp(key, "tx_port"))    commsSetTxPort(val);
        else if (!_stricmp(key, "rx_port"))    commsSetRxPort(val);
        else if (!_stricmp(key, "baud"))       { if (!commsSetBaudRate(atoi(val))) printf("  cms.cfg: baud %s is not a standard rate, ignored.\n", val); }
        else if (!_stricmp(key, "headers"))    commsSetHeadersOn(isOn(val));
        else if (!_stricmp(key, "auto_play"))  receiverSetAutoPlay(isOn(val));
        else if (!_stricmp(key, "compression")) { for (int m = 0; m < CODEC_COUNT; m++) if (!_stricmp(val, codecName(m))) commsSetCompression(m); }
        else if (!_stricmp(key, "error_correction")) commsSetErrorCorrection(isOn(val));
        else if (!_stricmp(key, "encryption")) {          // off / xor / vigenere ("on" = xor, older files)
            if (!_stricmp(val, "vigenere")) commsSetCryptMethod(CRYPT_VIGENERE);
            else if (!_stricmp(val, "xor")) commsSetCryptMethod(CRYPT_XOR);
            else commsSetEncryption(isOn(val));
        }
        else if (!_stricmp(key, "password")) { if (!commsSetPassword(val)) printf("  cms.cfg: password must be 1-32 characters, ignored.\n"); }
        else if (!_stricmp(key, "key"))        commsSetKey(atoi(val));
        else if (!_stricmp(key, "fortune_file")) snprintf(g_fortuneName, sizeof(g_fortuneName), "%s", val);
    }
    fclose(f);
    resolvePaths();
    printf("  Loaded %s: station %d, Tx %s, Rx %s, %d baud, headers %s.\n", g_path, commsGetStationId(),
           commsGetTxPort(), commsGetRxPort(), commsGetBaudRate(), commsGetHeadersOn() ? "on" : "off");
    return true;
}

bool configSave(void)
{
    resolvePaths();
    FILE* f = fopen(g_path, "w");
    if (!f) {
        printf("  Could not write %s\n", g_path);
        return false;
    }
    fprintf(f, "# CMS settings - written by cms.exe (Settings -> Save settings)\n");
    const char* myName = namesFor(commsGetStationId());
    if (myName) fprintf(f, "station_id=%d   # = %s in names.txt\n", commsGetStationId(), myName);
    else        fprintf(f, "station_id=%d\n", commsGetStationId());
    fprintf(f, "station_name=%s   # shown to others in Who's online; empty = number only\n", commsGetStationName());
    if (strcmp(commsGetTxPort(), commsGetRxPort()) == 0) {
        fprintf(f, "com_port=%s\n", commsGetTxPort());
    } else {
        fprintf(f, "tx_port=%s\n", commsGetTxPort());
        fprintf(f, "rx_port=%s\n", commsGetRxPort());
    }
    fprintf(f, "baud=%d\n", commsGetBaudRate());
    fprintf(f, "headers=%s\n", commsGetHeadersOn() ? "on" : "off");
    fprintf(f, "auto_play=%s\n", receiverGetAutoPlay() ? "on" : "off");
    fprintf(f, "compression=%s\n", codecName(commsGetCompression()));
    fprintf(f, "error_correction=%s\n", commsGetErrorCorrection() ? "on" : "off");
    fprintf(f, "relay=%s\n", commsGetRelay() ? "on" : "off");
    {
        int ids[FRAME_MAX_EXTRA], n = frameGetExtraIds(ids, FRAME_MAX_EXTRA);
        if (n) {
            fprintf(f, "also_ids=");
            for (int i = 0; i < n; i++) fprintf(f, "%s%d", i ? "," : "", ids[i]);
            fprintf(f, "   # extra addresses this station also answers to\n");
        }
    }
    fprintf(f, "encryption=%s\n", commsGetCryptMethod() == CRYPT_VIGENERE ? "vigenere" : commsGetCryptMethod() == CRYPT_XOR ? "xor" : "off");
    fprintf(f, "key=%d\n", commsGetKey());
    fprintf(f, "password=%s\n", commsGetPassword());
    fprintf(f, "fortune_file=%s\n", g_fortuneName);
    fclose(f);
    printf("  Saved %s. These settings load every time cms.exe starts.\n", g_path);
    return true;
}

const char* configPath(void)        { resolvePaths(); return g_path; }
const char* configFortuneFile(void) { resolvePaths(); return g_fortune; }

void configPrint(void)
{
    resolvePaths();
    printf("  Config file: %s\n", g_path);
    FILE* f = fopen(g_path, "r");
    if (!f) { printf("  (not created yet)\n"); return; }
    char line[256];
    while (fgets(line, sizeof(line), f)) printf("    %s", line);
    fclose(f);
    printf("\n  Fortune file: %s\n", g_fortune);
}

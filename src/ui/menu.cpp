/*  menu.cpp - Console menus for the home / receive station
 *  Owner: Aaron
 *
 *  Starter version by Ahmad (Nov 18). Nov 27 (Ahmad): one program is both stations. Station
 *  ID, send-to ID and priority on every message; a background receiver puts incoming messages
 *  in the queue without anyone pressing "listen"; settings saved in cms.cfg; fortune-cookie
 *  burst for diagnostics; headers on/off switch.
 *
 *  Rule for everyone: menus only ASK and SHOW. The real work happens in comms/, audio/, data/.
 *  Anything here that opens a COM port must sit between receiverPause() and receiverResume().
 */
#include "ui/menu.h"
#include "comms/comms.h"
#include "comms/frame.h"
#include "comms/receiver.h"
#include "comms/transfer.h"
#include "audio/audio.h"
#include "data/queue.h"
#include "data/queue_demo.h"
#include "data/config.h"
#include "data/phonebook.h"
#include "data/names.h"
#include "data/inbox_store.h"
#include "comms/codec.h"
#include "comms/crypt.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---------------------------------------------------------------------------------------
// Input helpers
// ---------------------------------------------------------------------------------------
bool readLine(char* buf, int bufSize)
{
    if (fgets(buf, bufSize, stdin) == NULL) {
        buf[0] = '\0';
        return false;
    }
    size_t len = strlen(buf);
    if (len > 0 && buf[len - 1] == '\n') {
        buf[len - 1] = '\0';
    } else {
        int c;                                   // line was too long: throw the rest away
        while ((c = getchar()) != '\n' && c != EOF) {}
    }
    return true;
}

int readInt(const char* prompt)
{
    char line[64];
    for (;;) {
        printf("%s", prompt);
        if (!readLine(line, sizeof(line))) exit(0);   // input closed: quit cleanly
        char* end;
        long value = strtol(line, &end, 10);
        if (end != line && *end == '\0') return (int)value;
        printf("  Please type a number.\n");
    }
}

// Like readInt, but Enter on its own keeps the default (shown in [brackets])
static int readIntDefault(const char* prompt, int def)
{
    char line[64];
    for (;;) {
        printf("%s [%d]: ", prompt, def);
        if (!readLine(line, sizeof(line))) exit(0);
        if (line[0] == '\0') return def;
        char* end;
        long value = strtol(line, &end, 10);
        if (end != line && *end == '\0') return (int)value;
        printf("  Please type a number, or just Enter for %d.\n", def);
    }
}

static void pause(void)
{
    char dummy[8];
    printf("\nPress Enter to go back to the menu...");
    readLine(dummy, sizeof(dummy));
}

// Runs fn with the background receiver paused, because fn opens a COM port itself.
static void withPortFree(void (*fn)(void))
{
    if (!receiverPause()) return;
    fn();
    receiverResume();
}

// ---------------------------------------------------------------------------------------
// Sending text messages (Ahmad - comms)
// ---------------------------------------------------------------------------------------
static int g_lastTo = FRAME_BROADCAST;
static int g_lastPriority = 3;

// Asks for a station ID: 1-254 for one station, 255 for everyone. Returns -1 if invalid.
// Prints the stations this PC has heard from, so the user knows which IDs exist
// A station: a number, or a name from names.txt (SHOULD S1: hashed to an ID, collisions refused).
// Enter keeps def. Returns -1 for a name that cannot be used.
static char g_typedName[32] = "";   // the name readStation() last got ("" = a number was typed)
static bool g_keptDefault = false;   // readStation(): the user just pressed Enter

static int readStation(const char* prompt, int def)
{
    char line[64];
    g_typedName[0] = '\0';
    g_keptDefault = false;
    const char* defName = namesFor(def);
    if (defName) printf("%s [%d = %s]: ", prompt, def, defName);
    else printf("%s [%d]: ", prompt, def);
    if (!readLine(line, sizeof(line))) exit(0);
    if (line[0] == '\0') { g_keptDefault = true; return def; }
    if (line[0] >= '0' && line[0] <= '9') return atoi(line);
    if (!_stricmp(line, "everyone") || !_stricmp(line, "all")) return FRAME_BROADCAST;
    char why[96] = "";
    int id = namesLookup(line, why, sizeof why);
    if (id >= 0) snprintf(g_typedName, sizeof g_typedName, "%s", line);
    if (id < 0) printf("  %s.\n", why);
    else printf("  \"%s\" = station %d\n", line, id);
    return id;
}

static void printKnownStations(void)
{
    int ids[64]; long long when[64];
    int n = receiverGetStations(ids, when, 64);
    if (n == 0) { printf("  No stations heard yet. Main menu 9 asks \"who is online?\".\n"); return; }
    printf("  Stations heard from:");
    for (int i = 0; i < n; i++) { char lb[40]; stationLabel(ids[i], lb, sizeof lb); printf("%s %s", i ? "," : "", lb); }
    printf("   (255 = everyone)\n");
}

static int askReceiver(void)
{
    printKnownStations();
    int to = readStation("Send to station ID or name (1-254, 255 = everyone)", g_lastTo);
    if (to != FRAME_BROADCAST && (to < FRAME_MIN_ID || to > FRAME_MAX_ID)) {
        printf("  Station IDs are 1 to 254, or 255 for everyone.\n");
        return -1;
    }
    if (to == commsGetStationId()) printf("  Note: %d is this station's own ID.\n", to);
    return to;
}

static void menuSendText(void)
{
    int to = -1, priority = g_lastPriority;
    if (commsGetHeadersOn()) {
        to = askReceiver();
        if (to < 0) return;
        priority = readIntDefault("Priority (0-7, 7 = most urgent)", g_lastPriority);
        if (priority < 0 || priority > 7) { printf("  Priority is 0 to 7.\n"); return; }
    } else {
        printf("  Headers are OFF: plain text, no IDs or priority (Settings to turn them on).\n");
    }

    char text[COMMS_MAX_TEXT + 2];
    printf("Message (max %d characters):\n> ", COMMS_MAX_TEXT);
    readLine(text, sizeof(text));
    if (strlen(text) > COMMS_MAX_TEXT) {
        text[COMMS_MAX_TEXT] = '\0';
        printf("  Cut to %d characters.\n", COMMS_MAX_TEXT);
    }
    if (text[0] == '\0') { printf("  Empty message, nothing sent.\n"); return; }

    if (!receiverPause()) return;
    int id = commsSendMessage(to < 0 ? FRAME_BROADCAST : to, priority, text);
    receiverResume();
    if (id >= 0 && to >= 0) { g_lastTo = to; g_lastPriority = priority; }
}

// Diagnostic: sends several messages from the fortune-cookie file
static void menuSendFortunes(void)
{
    const char* path = configFortuneFile();
    FILE* f = fopen(path, "r");
    if (!f) { printf("  Cannot open the fortune file %s\n", path); return; }
    static char lines[64][COMMS_MAX_TEXT + 1];
    int count = 0;
    char line[512];
    while (count < 64 && fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '\0') continue;
        snprintf(lines[count++], COMMS_MAX_TEXT + 1, "%s", line);   // longer lines are cut to 140
    }
    fclose(f);
    if (count == 0) { printf("  %s has no fortunes in it.\n", path); return; }
    printf("  %d fortunes in %s\n", count, path);

    int to = commsGetHeadersOn() ? askReceiver() : FRAME_BROADCAST;
    if (to < 0) return;
    int n = readIntDefault("How many messages to send", 5);
    if (n < 1 || n > 100) { printf("  Pick 1 to 100.\n"); return; }

    if (!receiverPause()) return;
    int sent = 0;
    for (int i = 0; i < n; i++) {
        int priority = rand() % 8;                       // mixed priorities to test priority order
        if (commsSendMessage(to, priority, lines[rand() % count]) >= 0) sent++;
        Sleep(100);                                      // small gap so the receiver shows them one by one
    }
    receiverResume();
    printf("  Fortune burst done: %d of %d messages sent.\n", sent, n);
}

// ---------------------------------------------------------------------------------------
// Audio and file transfer over RS-232 (Ahmad - comms/transfer.cpp)
// ---------------------------------------------------------------------------------------
static int askTo(void)   // station for a recording or file: one station or everyone
{
    int to = readStation("Send to station ID or name (1-254, 255 = everyone)", g_lastTo);
    if (to < 1 || to > 255) { printf("  Station must be 1 to 254, or 255 for everyone.\n"); return -1; }
    g_lastTo = to;
    return to;
}
static int g_audioTo = FRAME_BROADCAST;
static void doSendAudio(void) { transferSendAudio(g_audioTo); }

static void menuSendFile(void)
{
    char path[260];
    printf("Full path of the file to send (e.g. C:\\myfiles\\test.bmp): ");
    readLine(path, sizeof(path));
    if (path[0] == '\0') { printf("  No file given.\n"); return; }
    int to = askTo();
    if (to < 0) return;
    if (!receiverPause()) return;
    transferSendFile(path, to);
    receiverResume();
}

// The old way: this menu waits for one transfer itself (the background receiver is paused).
// Normally not needed any more - the background receiver catches recordings and files.
static void menuReceiveTransfer(void)
{
    int seconds = readInt("How many seconds should I wait for the sender? ");
    if (!receiverPause()) return;
    int result = transferReceive(seconds);
    receiverResume();
    if (result == TRANSFER_AUDIO) {
        char answer[8];
        printf("Play it now? (y/n): ");
        readLine(answer, sizeof(answer));
        if (answer[0] == 'y' || answer[0] == 'Y') audioPlay();
    }
}

// ---------------------------------------------------------------------------------------
// Settings (paused receiver while in here, so port / ID / baud changes take effect on exit)
// ---------------------------------------------------------------------------------------
static void menuSettings(void)
{
    if (!receiverPause()) return;
    for (;;) {
        printf("\n--- Settings ---\n");
        commsPrintSettings();
        printf("  Auto-play recordings: %s\n", receiverGetAutoPlay() ? "ON" : "OFF");
        printf("  Background receiver : %s\n", receiverIsRunning() ? "ON" : "OFF");
        printf("\n 1. This station's ID (1-254) or name (names.txt)\n");
        printf(" 2. COM port for both Tx and Rx (one adapter + cable)\n");
        printf(" 3. Tx port only\n 4. Rx port only\n");
        printf(" 5. Baud rate\n");
        printf(" 6. Headers on / off (diagnostics - set both stations the same)\n");
        printf(" 7. Auto-play received recordings on / off\n");
        printf(" 8. Background receiver on / off\n");
        printf(" 9. List COM ports on this PC\n");
        printf("10. Save settings to cms.cfg (loaded every start)\n");
        printf("11. Show cms.cfg\n");
        printf("12. Compression for recordings and files (now %s)\n", codecName(commsGetCompression()));
        printf("13. Error correction on / off (receiver ID sent 3 times)\n");
        printf("14. Encryption: off / XOR / Vigenere, and key (same on both stations)\n");
        printf("15. Relay mode on / off (3+ stations in a ring; now %s)\n", commsGetRelay() ? "ON" : "off");
        printf("16. Extra addresses this station also answers to (e.g. a secretary)\n");
        printf(" 0. Back\n");
        int choice = readInt("Choice: ");
        char name[16];
        switch (choice) {
        case 1: {
            int id = readStation("This station's ID (1-254) or name", commsGetStationId());
            if (!commsSetStationId(id)) { printf("  IDs are 1 to 254 (255 means everyone).\n"); break; }
            if (g_keptDefault) break;            // Enter: nothing changed
            commsSetStationName(g_typedName);    // a name is shown to others; a number keeps it private
            if (g_typedName[0]) printf("  Others will see \"%s (%d)\" in Who's online.\n", g_typedName, id);
            else printf("  Others will see only the number %d (no name).\n", id);
            break;
        }
        case 2:
            printf("COM port (e.g. COM9): ");
            readLine(name, sizeof(name));
            if (name[0] != '\0') { commsSetTxPort(name); commsSetRxPort(name); }
            break;
        case 3:
            printf("New Tx port (e.g. COM5): ");
            readLine(name, sizeof(name));
            if (name[0] != '\0') commsSetTxPort(name);
            break;
        case 4:
            printf("New Rx port (e.g. COM6): ");
            readLine(name, sizeof(name));
            if (name[0] != '\0') commsSetRxPort(name);
            break;
        case 5: {
            int baud = readInt("New baud rate (1200 ... 115200, or 230400, 460800, 921600 on USB adapters): ");
            if (!commsSetBaudRate(baud)) printf("  %d is not a standard rate, kept %d.\n", baud, commsGetBaudRate());
            break;
        }
        case 6:
            commsSetHeadersOn(!commsGetHeadersOn());
            printf("  Headers are now %s. Set the other station the same.\n", commsGetHeadersOn() ? "ON" : "OFF");
            break;
        case 7:
            receiverSetAutoPlay(!receiverGetAutoPlay());
            printf("  Auto-play is now %s.\n", receiverGetAutoPlay() ? "ON" : "OFF");
            break;
        case 8:
            if (receiverIsRunning()) {
                receiverResume();                // let the thread go before stopping it
                receiverStop();
                printf("  Background receiver OFF. Messages sent to this PC are lost until it is on again.\n");
            } else {
                receiverStart();
                receiverPause();                 // stays paused until you leave Settings
                printf("  Background receiver ON.\n");
            }
            break;
        case 9:  commsListPorts(); break;
        case 10: configSave();     break;
        case 11: configPrint();    break;
        case 12: {
            // Off -> RLE -> PCM8 -> Off. PCM8 (Devin) is lossy and only used for recordings.
            int c = commsGetCompression();
            commsSetCompression(c == CODEC_NONE ? CODEC_RLE : c == CODEC_RLE ? CODEC_PCM8 : CODEC_NONE);
            printf("  Compression is now %s. The receiver reads the method from each transfer by itself.\n", codecName(commsGetCompression()));
            break;
        }
        case 13:
            commsSetErrorCorrection(!commsGetErrorCorrection());
            printf("  Error correction is now %s.\n", commsGetErrorCorrection() ? "ON" : "OFF");
            break;
        case 14: {
            int m = readIntDefault("Encryption: 0 = off, 1 = XOR, 2 = Vigenere", commsGetCryptMethod());
            if (!commsSetCryptMethod(m)) { printf("  Choose 0, 1 or 2.\n"); break; }
            if (m == CRYPT_XOR) {
                int k = readIntDefault("XOR key (1-255, the same on both stations)", commsGetKey());
                if (!commsSetKey(k)) printf("  Key must be 1 to 255, kept %d.\n", commsGetKey());
            } else if (m == CRYPT_VIGENERE) {
                char pw[64];
                printf("Vigenere password (1-32 characters, the same on both stations) [%s]: ", commsGetPassword());
                readLine(pw, sizeof(pw));
                if (pw[0] && !commsSetPassword(pw)) printf("  Password must be 1-32 characters without '#', kept the old one.\n");
            }
            printf("  Encryption is now %s (text, recordings and files).\n", cryptName(commsGetCryptMethod()));
            break;
        }
        case 16: {
            char line[128];
            printf("Extra station IDs or names, separated by commas (Enter = none): ");
            readLine(line, sizeof line);
            int ids[FRAME_MAX_EXTRA], n = 0;
            for (char* tok = strtok(line, ", "); tok && n < FRAME_MAX_EXTRA; tok = strtok(NULL, ", ")) {
                int id = (tok[0] >= '0' && tok[0] <= '9') ? atoi(tok) : namesLookup(tok);
                if (id >= FRAME_MIN_ID && id <= FRAME_MAX_ID && id != commsGetStationId()) ids[n++] = id;
                else printf("  %s skipped (not 1-254, a usable name, or this station's own ID).\n", tok);
            }
            frameSetExtraIds(ids, n);
            printf("  This station now also keeps messages for %d other address(es). Save (10) to keep it.\n", n);
            break;
        }
        case 15:
            commsSetRelay(!commsGetRelay());
            printf("  Relay mode is now %s.%s\n", commsGetRelay() ? "ON" : "OFF",
                   commsGetRelay() ? " Frames for other stations go on out of the Tx port (to the next station)." : "");
            break;
        case 0:
            receiverResume();
            return;
        default:
            printf("  Not an option.\n");
        }
    }
}

// ---------------------------------------------------------------------------------------
// Test / diagnostics menu - every diagnostic in docs/diagnostics.md gets an option here
// ---------------------------------------------------------------------------------------
static void doLoopback(void)        { commsLoopbackTest(); }
static void doSinglePort(void)      { commsSinglePortLoopback(); }
static void doListenRaw(void)       { commsListen(); }

static void menuDiagnostics(void)
{
    for (;;) {
        printf("\n--- Test / diagnostics ---\n");
        printf(" 1. RS-232 loopback test (send Tx -> Rx in this program)      [Ahmad]\n");
        printf(" 2. Local audio record + playback (no serial link)            [Devin]\n");
        printf(" 3. Queue demo (scripted - clears the queue)                  [Aaron]\n");
        printf(" 4. Show current settings\n");
        printf(" 5. Send a file over RS-232 (binary transfer test)            [Ahmad]\n");
        printf(" 6. Receive a file or recording by hand (old way)             [Ahmad]\n");
        printf(" 7. Single-port loopback (jumper on DB9 pins 2 and 3)         [Ahmad]\n");
        printf(" 8. Send fortune-cookie messages (burst test)                 [Aaron/Ahmad]\n");
        printf(" 9. Receiver statistics (kept, ignored, damaged frames)       [Ahmad]\n");
        printf("10. Show raw bytes as they arrive (receiver paused)           [Ahmad]\n");
        printf("11. Send a frame with a damaged receiver ID (correction test)  [Ahmad]\n");
        printf("12. Send a frame with damaged text (CRC test)                 [Ahmad]\n");
        printf("13. Show the phonebook                                        [Aaron]\n");
        printf("14. Names and their station IDs (names.txt, hash collisions)  [Ahmad]\n");
        printf("15. Show the transfer log (cable test: times and CRC results)  [Ahmad]\n");
        printf("16. Send the recording with 24 bits flipped (noisy-line test)   [Ahmad]\n");
        printf("17. Send the recording but stop at 70%% (cut-off test)           [Ahmad]\n");
        printf(" 0. Back\n");
        int choice = readInt("Choice: ");
        switch (choice) {
        case 1:  withPortFree(doLoopback);    pause(); break;
        case 2:  audioRecordPlayTest();       pause(); break;
        case 3:  queueDemo();                 pause(); break;
        case 4:  commsPrintSettings();        pause(); break;
        case 5:  menuSendFile();              pause(); break;
        case 6:  menuReceiveTransfer();       pause(); break;
        case 7:  withPortFree(doSinglePort);  pause(); break;
        case 8:  menuSendFortunes();          pause(); break;
        case 9:  receiverPrintStats();        pause(); break;
        case 10: withPortFree(doListenRaw);   pause(); break;
        case 11: case 12: {
            int to = askReceiver();
            if (to >= 0 && receiverPause()) { commsSendDamagedFrame(to, choice == 11 ? 1 : 2); receiverResume(); }
            pause();
            break;
        }
        case 13: phonebook_print();           pause(); break;
        case 14: namesLoad(); namesPrint();   pause(); break;
        case 16: case 17:
            if ((g_audioTo = askTo()) > 0) {
                transferDamageNext(choice == 16 ? TRANSFER_TEST_FLIP : TRANSFER_TEST_CUT, 24);
                withPortFree(doSendAudio);
            }
            pause();
            break;
        case 15: {
            FILE* f = fopen(TRANSFER_LOG_PATH, "r");
            if (!f) { printf("  No transfers logged yet (%s).\n", TRANSFER_LOG_PATH); pause(); break; }
            char line[300];
            printf("  %s - open it in Excel for the report table\n", TRANSFER_LOG_PATH);
            while (fgets(line, sizeof line, f)) printf("  %s", line);
            fclose(f);
            pause();
            break;
        }
        case 0: return;
        default: printf("  Not an option.\n");
        }
    }
}

// ---------------------------------------------------------------------------------------
// Main menu
// ---------------------------------------------------------------------------------------
void runMainMenu(void)
{
    printf("Coded Messaging System\n");
    srand(GetTickCount());              // fortune burst picks random lines and priorities
    namesLoad();                 // before configLoad: station_id may be a name
    { char r[300]; if (namesCollisions(r, sizeof r)) printf("  names.txt: refused (hash collision): %s\n", r); }
    configLoad();
    phonebook_load();
    inboxLoad();                        // messages waiting when the program last stopped
    receiverStart();

    for (;;) {
        char status[96];
        receiverStatusText(status, sizeof(status));
        printf("\n==============================================================\n");
        if (commsGetStationName()[0])
            printf("  Coded Messaging System                    This is STATION %d (%s)\n", commsGetStationId(), commsGetStationName());
        else
            printf("  Coded Messaging System                    This is STATION %d\n", commsGetStationId());
        printf("  Tx %s | Rx %s | %d baud | headers %s\n", commsGetTxPort(), commsGetRxPort(),
               commsGetBaudRate(), commsGetHeadersOn() ? "ON" : "OFF");
        printf("  Receiver: %s\n", status);
        printf("  Messages waiting: %d\n", queue_count());
        printf("==============================================================\n");
        printf(" 1. Send a text message (to one station or everyone)\n");
        printf(" 2. Read messages (queue: list, show, remove, by priority)\n");
        printf(" 3. Send fortune-cookie messages (diagnostic burst)\n");
        printf(" 4. Audio (record, play, save, load)\n");
        printf(" 5. Send the audio recording (to one station or everyone)\n");
        printf(" 6. Test / diagnostics\n");
        printf(" 7. Settings (station ID, COM port, baud, headers, save)\n");
        printf(" 8. Phonebook (who sent how many messages)\n");
        printf(" 9. Who is online? (find the other stations' IDs)\n");
        printf(" 0. Quit\n");

        int choice = readInt("Choice: ");
        switch (choice) {
        case 1: menuSendText();                 pause(); break;
        case 2: queueMenu();                             break;
        case 3: menuSendFortunes();             pause(); break;
        case 4: audioMenu();                             break;
        case 5: if ((g_audioTo = askTo()) > 0) withPortFree(doSendAudio); pause(); break;
        case 6: menuDiagnostics();                       break;
        case 7: menuSettings();                          break;
        case 8: phonebook_print();              pause(); break;
        case 9:
            if (receiverPause()) {
                bool ok = commsSendPing();
                receiverResume();
                if (ok) {
                    printf("  Listening for answers for 4 seconds...\n");
                    Sleep(4000);                  // the background receiver collects the answers
                    printKnownStations();
                }
            }
            pause();
            break;
        case 0:
            receiverStop();
            printf("Bye.\n");
            return;
        default: printf("  Not an option.\n");
        }
    }
}

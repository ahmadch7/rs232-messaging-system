/*  receiver.cpp - Background receiver thread (see receiver.h)
 *  Owner: Ahmad
 *
 *  Threads in one sentence: the menu runs on the main thread and waits for the keyboard; this
 *  file runs a second thread that waits for the serial port. They share the message queue
 *  (which has a lock, see data/queue.cpp) and a few flags below.
 */
#include "comms/receiver.h"
#include "comms/comms.h"
#include "comms/rs232.h"
#include "comms/frame_reader.h"
#include "comms/transfer.h"
#include "audio/audio.h"
#include "audio/recordings.h"
#include "data/queue.h"
#include "data/phonebook.h"
#include "data/inbox_store.h"
#include "data/names.h"
#include "comms/crypt.h"
#include <windows.h>
#include <process.h>    // _beginthreadex
#include <stdio.h>
#include <string.h>
#include <time.h>

static const DWORD READ_WAIT_MS   = 200;   // one read waits this long, so the thread can check its flags
static const int   STALL_READS    = 25;    // 25 x 200 ms = 5 s without a byte mid-frame = cut off
static const DWORD RETRY_OPEN_MS  = 1000;  // try to open a missing port once a second

// Flags shared between the two threads. volatile + Interlocked = both threads see changes at once.
static HANDLE        g_thread     = NULL;
static volatile LONG g_running    = 0;     // main -> thread: keep going
static volatile LONG g_wantPause  = 0;     // main -> thread: close the port
static volatile LONG g_paused     = 0;     // thread -> main: port is closed
static volatile LONG g_busy       = 0;     // thread -> main: in the middle of a transfer
static volatile LONG g_portOpen   = 0;     // thread -> main: for the status line
static int           g_pauseDepth = 0;     // main thread only
static volatile LONG g_autoPlay   = 1;
static char          g_portName[16] = "";  // port the thread is using (for the status line)

static time_t g_heard[256];                // when each station ID was last heard (0 = never)
static char   g_heardName[256][24];         // name each station announced in "who is online?" ("" = number only)
static volatile LONG g_idClashes = 0;
static CRITICAL_SECTION g_statsLock;
static ReceiverStats    g_stats;
static bool             g_statsReady = false;

static void statsAdd(unsigned long ReceiverStats::*field)
{
    EnterCriticalSection(&g_statsLock);
    g_stats.*field += 1;
    LeaveCriticalSection(&g_statsLock);
}

// ---------------------------------------------------------------------------------------
// Reading the port. Uses ReadFile directly (not inputFromPort) so a dead port - adapter pulled
// out - is noticed and the thread can close it and retry, instead of printing errors forever.
// ---------------------------------------------------------------------------------------
struct PortCtx {
    HANDLE h;
    bool   failed;
};

static unsigned long portRead(void* ctx, unsigned char* buf, unsigned long n)
{
    PortCtx* pc = (PortCtx*)ctx;
    if (pc->failed) return 0;
    DWORD got = 0;
    if (!ReadFile(pc->h, buf, n, &got, NULL)) {
        pc->failed = true;
        return 0;
    }
    return got;
}

// ---------------------------------------------------------------------------------------
// What to do with each thing the frame reader finds
// ---------------------------------------------------------------------------------------
static void heard(int id)
{
    if (id <= 0 || id >= 255) return;
    EnterCriticalSection(&g_statsLock);
    g_heard[id] = time(NULL);
    LeaveCriticalSection(&g_statsLock);
}

// "who is online?;name=Devin" / "station 80 is here;name=Devin": remember (or forget) the name
static void learnName(const ReaderResult* r)
{
    int id = r->header.sender;
    if (id <= 0 || id >= 255) return;
    const char* p = strstr(r->text, ";name=");
    EnterCriticalSection(&g_statsLock);
    if (p) snprintf(g_heardName[id], sizeof g_heardName[id], "%s", p + 6);
    else g_heardName[id][0] = '\0';          // answered without a name: it wants to be a number only
    LeaveCriticalSection(&g_statsLock);
}

void receiverStationName(int id, char* out, int cap)
{
    out[0] = '\0';
    if (id <= 0 || id >= 255 || !g_statsReady) return;
    EnterCriticalSection(&g_statsLock);
    snprintf(out, (size_t)cap, "%s", g_heardName[id]);
    LeaveCriticalSection(&g_statsLock);
}

void stationLabel(int id, char* out, int cap)
{
    char nm[24];
    if (id == FRAME_BROADCAST) { snprintf(out, (size_t)cap, "Everyone"); return; }
    if (id == commsGetStationId() && commsGetStationName()[0]) snprintf(nm, sizeof nm, "%s", commsGetStationName());
    else receiverStationName(id, nm, sizeof nm);
    if (!nm[0]) { const char* listed = namesFor(id); if (listed) snprintf(nm, sizeof nm, "%s", listed); }
    if (nm[0]) snprintf(out, (size_t)cap, "%s (%d)", nm, id);
    else snprintf(out, (size_t)cap, "Station %d", id);
}

unsigned long receiverIdClashes(void) { return (unsigned long)g_idClashes; }

int receiverGetStations(int* ids, long long* lastHeard, int max)
{
    if (!g_statsReady) return 0;
    int n = 0;
    EnterCriticalSection(&g_statsLock);
    for (int id = 1; id < 255 && n < max; id++)
        if (g_heard[id]) { ids[n] = id; lastHeard[n] = (long long)g_heard[id]; n++; }
    LeaveCriticalSection(&g_statsLock);
    for (int i = 1; i < n; i++) {                 // newest first
        int id = ids[i]; long long t = lastHeard[i]; int j = i - 1;
        while (j >= 0 && lastHeard[j] < t) { ids[j + 1] = ids[j]; lastHeard[j + 1] = lastHeard[j]; j--; }
        ids[j + 1] = id; lastHeard[j + 1] = t;
    }
    return n;
}

// "Who is online?" from another station: answer it on the port we already hold
static void answerPing(const ReaderResult* r, PortCtx* pc)
{
    heard(r->header.sender);
    learnName(r);
    char who[40];
    stationLabel(r->header.sender, who, sizeof who);
    printf("\n  << %s asked \"who is online?\" - answering.\n", who);
    if (r->header.sender == commsGetStationId() && !commsGetRelay()) {   // another PC uses our ID
        InterlockedIncrement(&g_idClashes);
        printf("  !! That station uses THIS station's ID %d - two PCs share one ID. Change one of them.\n", commsGetStationId());
    }
    // Wait before answering: the asker needs a moment to reopen its port after sending, and
    // stations answer at different times (by ID) so their answers do not collide on a shared line.
    Sleep(700 + (DWORD)(commsGetStationId() % 20) * 120);
    unsigned char frame[FRAME_HEADER_SIZE + 40];
    int n = commsBuildPong(r->header.sender, frame, sizeof(frame));
    if (n <= 0) return;
    commsWriteOut(&pc->h, g_portName, frame, (unsigned long)n);   // same port, or the separate Tx port
}

// When the program starts, or this station's ID or name changes, tell everyone once ("station 80
// is here;name=Devin", sent to 255): the others learn the name without pressing Who's online.
// Not after every send - the port reopens then too, but the ID and name have not changed.
static void announceIfChanged(PortCtx* pc)
{
    static char last[48] = "";
    char now[48];
    snprintf(now, sizeof now, "%d;%s", commsGetStationId(), commsGetStationName());
    if (strcmp(now, last) == 0 || !commsGetHeadersOn()) return;
    unsigned char frame[FRAME_HEADER_SIZE + 64];
    int n = commsBuildPong(FRAME_BROADCAST, frame, sizeof frame);
    if (n > 0 && commsWriteOut(&pc->h, g_portName, frame, (unsigned long)n)) {
        snprintf(last, sizeof last, "%s", now);
        char me[40];
        stationLabel(commsGetStationId(), me, sizeof me);
        printf("  Told everyone on %s that %s is here.\n", g_portName, me);
    }
}

static void deliver(const ReaderResult* r, bool plain)
{
    Message m;
    memset(&m, 0, sizeof(m));
    m.msg_id   = r->header.msgId;
    m.sender   = r->header.sender;
    m.receiver = r->header.receiver;
    m.priority = r->header.priority;
    m.type     = 0;                                       // text
    if (!plain && (r->header.flags & FRAME_FLAG_ENCRYPTED)) {
        // encrypted text: the flags say which method; this station's key undoes it
        int method = (r->header.flags & FRAME_FLAG_VIGENERE) ? CRYPT_VIGENERE : CRYPT_XOR;
        unsigned char clear[FRAME_MAX_PAYLOAD];
        int n = r->header.length > FRAME_MAX_PAYLOAD ? FRAME_MAX_PAYLOAD : r->header.length;
        memcpy(clear, r->text, (size_t)n);
        cryptDecrypt(method, clear, (unsigned long)n);
        cryptRecordSample(false, method, r->header.sender, "text message", (const unsigned char*)r->text, clear, (unsigned long)n);
        memcpy(m.text, clear, (size_t)n);
        m.text[n] = '\0';
    } else {
        strncpy(m.text, r->text, QUEUE_MAX_TEXT);
        m.text[QUEUE_MAX_TEXT] = '\0';
    }

    if (queue_enqueue(&m) != 0) {
        printf("\n  !! Message arrived but the queue is out of memory - dropped.\n");
        return;
    }
    int waiting = queue_count();
    if (plain) {
        statsAdd(&ReceiverStats::plainTexts);
        printf("\n  >> New plain-text message (headers off): \"%s\" - %d waiting.\n", m.text, waiting);
        return;
    }
    statsAdd(&ReceiverStats::messages);
    if (r->header.receiver == 255) statsAdd(&ReceiverStats::broadcasts);
    if (r->corrected) {
        statsAdd(&ReceiverStats::corrected);
        printf("\n  ** Receiver ID was damaged on the way and has been CORRECTED (error correction).\n");
    }
    phonebook_record(m.sender, time(NULL));   // Aaron's phonebook (data/phonebook.h)
    phonebook_save();                         // so it survives a restart
    char forAddr[32] = "";
    if (m.receiver != 255 && m.receiver != commsGetStationId())
        snprintf(forAddr, sizeof forAddr, " for address %u", (unsigned)m.receiver);   // an extra address
    char who[40];
    stationLabel(m.sender, who, sizeof who);
    printf("\n  >> New message from %s%s%s%s (priority %u, ID %u) - %d waiting.\n",
           who, m.receiver == 255 ? " to EVERYONE" : "", forAddr,
           (r->header.flags & FRAME_FLAG_ENCRYPTED) ? ((r->header.flags & FRAME_FLAG_VIGENERE) ? ", decrypted (Vigenere)" : ", decrypted (XOR)") : "",
           (unsigned)m.priority, (unsigned)m.msg_id, waiting);
}

static void handleTransfer(PortCtx* pc)
{
    InterlockedExchange(&g_busy, 1);
    printf("\n  >> A recording or file is arriving on %s...\n", g_portName);
    int result = transferReceiveOnPort(&pc->h, false);
    if (result == TRANSFER_AUDIO || result == TRANSFER_FILE) {   // the phonebook counts recordings and files too
        TransferInfo ti;
        if (transferLastReceived(&ti) && ti.from >= 1 && ti.from <= 254) {
            heard(ti.from);
            phonebook_record(ti.from, time(NULL));
            phonebook_save();
        }
    }
    if (result == TRANSFER_AUDIO) {
        TransferInfo ti;
        if (transferLastReceived(&ti) && ti.damaged) {
            statsAdd(&ReceiverStats::transfersDamaged);
            printf("  >> This recording arrived %s - it is played anyway (clicks or a silent end).\n",
                   ti.damaged == TRANSFER_DAMAGED_CRC ? "with bit errors" : "cut off");
        } else {
            statsAdd(&ReceiverStats::transfersOk);
        }
        // Keep it: saved as a .wav, so it can be played again any time (Received recordings)
        char saved[MAX_PATH] = "";
        if (recordingsSave(audioGetSamples(), audioGetRecordedSamples(), audioGetSampleRate(), saved, sizeof saved))
            printf("  >> Saved as %s - play it again any time from Received recordings.\n", saved);
        else
            printf("  >> Could not save the recording in %s.\n", RECORDINGS_FOLDER);
        if (g_autoPlay) {
            printf("  >> Playing the recording now.\n");
            audioPlay();
        } else {
            printf("  >> Recording ready: press Play, or pick it in Received recordings.\n");
        }
    } else if (result == TRANSFER_FILE) {
        statsAdd(&ReceiverStats::transfersOk);
    } else if (result == TRANSFER_NOT_FOR_ME) {
        statsAdd(&ReceiverStats::notForMe);
    } else {
        statsAdd(&ReceiverStats::transfersBad);
    }
    InterlockedExchange(&g_busy, 0);
}

// A station that has just sent closes and reopens its port; bytes that arrive in that gap are lost.
// The sender keeps its port open ~0.3 s after the last byte (drainTx) and then reopens it for
// listening, so wait 0.8 s - the same margin the "I am here" answer uses. It only adds 0.8 s per hop.
static const DWORD RELAY_DELAY_MS = 800;

void receiverCountRelay(void) { statsAdd(&ReceiverStats::relayed); }

// Relay mode (comms.h): pass a good frame on to the next station in the ring, unless it was for
// this station only, or this station sent it (it has gone all the way round).
static void relayFrame(const ReaderResult* r, PortCtx* pc)
{
    if (!commsGetRelay()) return;
    int me = commsGetStationId();
    if (r->header.sender == me) return;
    if (r->header.receiver != FRAME_BROADCAST && frameIsForStation(r->header.receiver, me)) return;   // ours: stops here
    unsigned char frame[FRAME_HEADER_SIZE + FRAME_MAX_PAYLOAD];
    int n = frameBuild(&r->header, r->text, frame, sizeof frame);   // same bytes (a corrected ID stays corrected)
    Sleep(RELAY_DELAY_MS);   // the next station may be one that just sent: give it time to reopen its port
    if (n > 0 && commsWriteOut(&pc->h, g_portName, frame, (unsigned long)n)) {
        receiverCountRelay();
        printf("  -> Relayed frame %u from station %u to %s on %s.\n", (unsigned)r->header.msgId,
               (unsigned)r->header.sender, r->header.receiver == 255 ? "everyone" : "the next station", commsGetTxPort());
    }
}

static void handle(int event, const ReaderResult* r, PortCtx* pc)
{
    if ((event == READER_MESSAGE || event == READER_NOT_FOR_ME) && commsGetRelay() &&
        r->header.sender == commsGetStationId()) {
        printf("\n  .. Frame %u came back round the ring to its sender - stops here.\n", (unsigned)r->header.msgId);
        return;
    }
    if (event == READER_MESSAGE || event == READER_NOT_FOR_ME) relayFrame(r, pc);   // relay first: least delay
    if (event == READER_MESSAGE && r->header.type == FRAME_TYPE_PING) { answerPing(r, pc); return; }
    if (event == READER_MESSAGE && r->header.type == FRAME_TYPE_PONG) {
        heard(r->header.sender);
        learnName(r);
        char who[40];
        stationLabel(r->header.sender, who, sizeof who);
        if (r->header.sender == commsGetStationId() && !commsGetRelay()) {   // another PC uses our ID
            InterlockedIncrement(&g_idClashes);
            printf("\n  !! Another station answered with THIS station's ID %d - two PCs share one ID. Change one of them.\n",
                   commsGetStationId());
        } else {
            if (r->header.receiver == FRAME_BROADCAST)
                printf("\n  >> %s is here (it just started listening or changed its name).\n", who);
            else
                printf("\n  >> %s is online (answered \"who is online?\").\n", who);
        }
        return;
    }
    if (event == READER_MESSAGE) heard(r->header.sender);
    switch (event) {
    case READER_MESSAGE:  deliver(r, false); break;
    case READER_RAW_TEXT: deliver(r, true);  break;
    case READER_TRANSFER: handleTransfer(pc); break;
    case READER_NOT_FOR_ME:
        statsAdd(&ReceiverStats::notForMe);
        printf("\n  .. Message for station %u ignored (this is station %d).\n",
               (unsigned)r->header.receiver, commsGetStationId());
        break;
    case READER_BAD_HEADER:
        statsAdd(&ReceiverStats::badHeader);
        printf("\n  !! Damaged frame dropped: %s.\n", frameErrorText(r->errorCode));
        break;
    case READER_BAD_PAYLOAD:
        statsAdd(&ReceiverStats::badPayload);
        printf("\n  !! Message %u from station %u failed its CRC (text damaged) - dropped.\n",
               (unsigned)r->header.msgId, (unsigned)r->header.sender);
        break;
    case READER_CUT_OFF:
        statsAdd(&ReceiverStats::cutOff);
        printf("\n  !! A frame was cut off half way (link stopped) - dropped.\n");
        break;
    default: break;
    }
}

// ---------------------------------------------------------------------------------------
// The thread
// ---------------------------------------------------------------------------------------
static unsigned __stdcall receiverThread(void*)
{
    PortCtx pc;
    pc.h = INVALID_HANDLE_VALUE;
    pc.failed = false;
    FrameReader reader;
    DWORD lastTry = 0;
    bool  tried = false;

    DWORD lastSync = GetTickCount();
    while (g_running) {
        // 0. Keep the inbox file in step with the queue (COULD: survives a restart), twice a second
        if (GetTickCount() - lastSync >= 500) { lastSync = GetTickCount(); inboxSync(); }

        // 1. The menu wants the port: let go of it and wait
        if (g_wantPause) {
            if (pc.h != INVALID_HANDLE_VALUE) closePort(&pc.h);
            InterlockedExchange(&g_portOpen, 0);
            InterlockedExchange(&g_paused, 1);
            tried = false;                      // reopen straight away after the pause
            Sleep(20);
            continue;
        }
        InterlockedExchange(&g_paused, 0);

        // 2. No port yet (or it died): try to open it, quietly, once a second
        if (pc.h == INVALID_HANDLE_VALUE) {
            if (tried && GetTickCount() - lastTry < RETRY_OPEN_MS) { Sleep(50); continue; }
            tried = true;
            lastTry = GetTickCount();
            strncpy(g_portName, commsGetRxPort(), sizeof(g_portName) - 1);
            if (!initPortQuiet(&pc.h, g_portName, commsGetBaudRate(), 8, READ_WAIT_MS)) continue;
            pc.failed = false;
            // Settings can only change while paused, so read them each time the port opens
            frameReaderInit(&reader, commsGetStationId(), commsGetHeadersOn(), STALL_READS, commsGetErrorCorrection());
            InterlockedExchange(&g_portOpen, 1);
            announceIfChanged(&pc);
            continue;
        }

        // 3. Read: one byte at a time while hunting, a whole frame once a magic word is seen
        ReaderResult r;
        int event = frameReaderStep(&reader, portRead, &pc, &r);
        if (pc.failed) {                        // adapter unplugged or port broke
            closePort(&pc.h);
            InterlockedExchange(&g_portOpen, 0);
            printf("\n  !! Lost %s - will reconnect when it is back.\n", g_portName);
            continue;
        }
        if (event != READER_NOTHING) handle(event, &r, &pc);
    }

    if (pc.h != INVALID_HANDLE_VALUE) closePort(&pc.h);
    InterlockedExchange(&g_portOpen, 0);
    inboxSync();                                // last changes before the program closes
    return 0;
}

// ---------------------------------------------------------------------------------------
// Control from the menu (main thread)
// ---------------------------------------------------------------------------------------
void receiverStart(void)
{
    if (!g_statsReady) {
        InitializeCriticalSection(&g_statsLock);
        memset(&g_stats, 0, sizeof(g_stats));
        g_statsReady = true;
    }
    if (g_thread) return;
    InterlockedExchange(&g_running, 1);
    InterlockedExchange(&g_wantPause, 0);
    InterlockedExchange(&g_paused, 0);
    g_pauseDepth = 0;
    g_thread = (HANDLE)_beginthreadex(NULL, 0, receiverThread, NULL, 0, NULL);
    if (!g_thread) printf("  [Receiver] Could not start the background receiver.\n");
}

void receiverStop(void)
{
    if (!g_thread) return;
    InterlockedExchange(&g_running, 0);
    WaitForSingleObject(g_thread, 3000);     // a read returns within 200 ms
    CloseHandle(g_thread);
    g_thread = NULL;
    InterlockedExchange(&g_portOpen, 0);
}

bool receiverIsRunning(void) { return g_thread != NULL; }

bool receiverPause(void)
{
    if (!g_thread) return true;                // not running: the port is free anyway
    if (g_pauseDepth++ > 0) return true;       // already paused by an outer caller
    InterlockedExchange(&g_wantPause, 1);
    DWORD start = GetTickCount();
    while (!g_paused) {
        if (g_busy && GetTickCount() - start > 300) {
            printf("  The receiver is busy receiving a recording or file. Try again when it finishes.\n");
            break;
        }
        if (GetTickCount() - start > 3000) {
            printf("  The receiver did not let go of the port in time. Try again.\n");
            break;
        }
        Sleep(10);
    }
    if (g_paused) return true;
    g_pauseDepth--;
    InterlockedExchange(&g_wantPause, 0);
    return false;
}

void receiverResume(void)
{
    if (!g_thread || g_pauseDepth == 0) return;
    if (--g_pauseDepth == 0) InterlockedExchange(&g_wantPause, 0);
}

void receiverStatusText(char* buf, int bufSize)
{
    if (!g_thread)                 snprintf(buf, (size_t)bufSize, "OFF (turn it on in Settings)");
    else if (g_busy)               snprintf(buf, (size_t)bufSize, "ON - receiving a recording or file on %s", g_portName);
    else if (g_portOpen)           snprintf(buf, (size_t)bufSize, "ON - listening on %s", g_portName);
    else                           snprintf(buf, (size_t)bufSize, "ON - waiting for %s (not found or in use)", commsGetRxPort());
}

void receiverGetStats(ReceiverStats* out)
{
    if (!g_statsReady) { memset(out, 0, sizeof(*out)); return; }
    EnterCriticalSection(&g_statsLock);
    *out = g_stats;
    LeaveCriticalSection(&g_statsLock);
}

void receiverResetStats(void)
{
    if (!g_statsReady) return;
    EnterCriticalSection(&g_statsLock);
    memset(&g_stats, 0, sizeof(g_stats));
    LeaveCriticalSection(&g_statsLock);
}

void receiverPrintStats(void)
{
    ReceiverStats s;
    receiverGetStats(&s);
    char status[96];
    receiverStatusText(status, sizeof(status));
    printf("  Receiver             : %s\n", status);
    printf("  This station ID      : %d (keeps frames for %d and for 255 = everyone)\n", commsGetStationId(), commsGetStationId());
    printf("  Messages kept        : %lu (of which broadcast: %lu)\n", s.messages, s.broadcasts);
    printf("  Plain texts (hdr off): %lu\n", s.plainTexts);
    printf("  For another station  : %lu (ignored)\n", s.notForMe);
    printf("  Corrected receiver ID: %lu (error correction)\n", s.corrected);
    printf("  Damaged header       : %lu\n", s.badHeader);
    printf("  Damaged text (CRC)   : %lu\n", s.badPayload);
    printf("  Cut off half way     : %lu\n", s.cutOff);
    printf("  Recordings/files OK  : %lu, failed: %lu\n", s.transfersOk, s.transfersBad);
    printf("  Played with errors   : %lu (recordings that failed the CRC or were cut off)\n", s.transfersDamaged);
    printf("  Relayed onward       : %lu (relay mode)\n", s.relayed);
    printf("  Messages in queue    : %d\n", queue_count());
}

bool receiverGetAutoPlay(void)     { return g_autoPlay != 0; }
void receiverSetAutoPlay(bool on)  { InterlockedExchange(&g_autoPlay, on ? 1 : 0); }

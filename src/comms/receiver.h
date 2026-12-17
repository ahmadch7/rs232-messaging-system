/*  receiver.h - Background receiver: always listening, no "start the receiver first"
 *  Owner: Ahmad
 *
 *  A second thread opens the Rx port when the program starts and reads it the whole time,
 *  whatever menu the user is in. It:
 *    - finds each frame, checks both CRCs, and keeps only messages for this station's ID or
 *      for everyone (255). Kept messages go into the message queue (data/queue.h).
 *    - prints a one-line notice for every message, ignored frame and damaged frame.
 *    - receives audio recordings and files ("G6TX" transfers) on its own; a recording is
 *      played straight away if auto-play is on, files are saved in C:\myfiles\received.
 *    - retries every second if the port is missing (adapter unplugged) and recovers by itself.
 *
 *  A COM port can only be open in one place at a time, so anything in the menu that opens a
 *  port (sending, the old diagnostics) first calls receiverPause() and afterwards
 *  receiverResume(). While paused, the port is closed: bytes sent to us in that moment are lost.
 *
 *  Limit: RS-232 has no memory. The receiving PROGRAM must be running (any menu is fine);
 *  if it is closed, nothing can catch the bytes.
 */
#pragma once

struct ReceiverStats {
    unsigned long messages;      // kept: for this station or broadcast
    unsigned long broadcasts;    // of those, sent to everyone
    unsigned long notForMe;      // good frames for another station, ignored
    unsigned long corrected;     // receiver ID damaged and repaired by error correction (also counted in messages)
    unsigned long badHeader;     // header CRC / version / length failed
    unsigned long badPayload;    // text CRC failed
    unsigned long cutOff;        // frame started but the rest never came
    unsigned long plainTexts;    // headers OFF: plain texts received
    unsigned long transfersOk;   // recordings / files received with CRC PASS
    unsigned long transfersBad;  // recordings / files that failed
    unsigned long transfersDamaged; // recordings that failed the CRC or were cut off but were still played
    unsigned long relayed;       // frames and transfers passed on to the next station (relay mode)
};

// Relay mode: transfer.cpp calls this when it passes a recording or file on (statistics)
void receiverCountRelay(void);

void receiverStart(void);        // starts the thread (call once at program start)
void receiverStop(void);         // stops it and closes the port (call before quitting)
bool receiverIsRunning(void);

// Makes the thread close the port so the menu can use it. Returns false (and does nothing) if
// the thread is in the middle of receiving a recording or file; try again when it finishes.
// Every successful receiverPause() needs one receiverResume(). Safe to nest.
bool receiverPause(void);
void receiverResume(void);

// One line for the main menu, e.g. "ON - listening on COM9" or "ON - waiting for COM6 (not found or in use)"
void receiverStatusText(char* buf, int bufSize);

void receiverGetStats(ReceiverStats* out);
void receiverResetStats(void);
void receiverPrintStats(void);

// Stations this receiver has heard from (any message, or an answer to "who is online?").
// Fills ids[] and lastHeard[] (newest first) and returns how many. Survives until the program closes.
int  receiverGetStations(int* ids, long long* lastHeard, int max);

// The name a station announced in "who is online?" ("" if it uses a number only), and a label for
// screens: "Devin (80)" if the station gave a name (or it is in names.txt), else "Station 80".
void receiverStationName(int id, char* out, int cap);
void stationLabel(int id, char* out, int cap);

// How many times another station answered with this station's own ID (two PCs on one ID).
unsigned long receiverIdClashes(void);

bool receiverGetAutoPlay(void);   // play received recordings straight away (default on)
void receiverSetAutoPlay(bool on);

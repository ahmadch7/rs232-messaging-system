/*  inbox_store.h - The message queue kept on disk (spec COULD: "Every text message will be
 *  stored on disk on the receiving intercom system and can pre-load the message queue when the
 *  program is restarted", and "The system can be stopped and restarted without loss of any
 *  information").
 *  Owner: Ahmad (Aaron's queue in queue.cpp is unchanged, apart from keeping a loaded message's
 *  original arrival time)
 *
 *  - inboxLoad() at start: every message that was waiting when the program stopped goes back into
 *    the queue, in the same order, with its original arrival time.
 *  - inboxSync() is called about twice a second by the background receiver: when the queue has
 *    changed (queue_version()), the whole queue is written to inboxFile() again. So a message that
 *    is dismissed or removed is gone from the file too.
 *  - File: "G6IB", a count, then one record per message: message ID, sender, receiver (2 bytes
 *    each), priority, type, arrival time (8 bytes), text length (1 byte) and only that many
 *    characters of text - not the full 141-byte buffer - so the file stays small.
 */
#pragma once

// One file per station ID (C:\\myfiles\\inbox_station2.dat), so two stations on one PC (com0com
// test) never share an inbox, and a station gets its own messages back after a restart.
const char* inboxFile(void);

int  inboxLoad(void);    // returns how many messages were put back in the queue (0 if no file)
void inboxSync(void);    // saves the queue if it changed since the last save

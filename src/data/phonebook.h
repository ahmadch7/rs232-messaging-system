/*  phonebook.h - Phonebook of senders (binary search tree)
 *  Owner: Aaron (BST in phonebook.cpp, Dec 5)
 *
 *  Spec: "A binary search tree will be used to create a database of senders, to count the
 *  number of text messages coming from each sender and record the date and time of the most
 *  recently received message. The complete phonebook should survive restarts of the software."
 *
 *  Already wired in (Ahmad): the background receiver calls phonebook_record() for every message
 *  it keeps, and both menus call phonebook_print(). The program calls phonebook_load() at start
 *  and phonebook_save() when a message arrives.
 */
#pragma once

#include <stdint.h>
#include <time.h>

#define PHONEBOOK_FILE "C:\\myfiles\\phonebook.dat"

typedef struct {
    uint16_t id;          // sender's station ID (the tree is sorted by this)
    char     name[32];    // optional name, "" if none (SHOULD: names instead of numbers)
    uint32_t count;       // messages received from this sender
    time_t   last;        // time of the most recent one
} PhonebookEntry;

// A message from sender id arrived at time `when`: add the sender if new, count it, update the time.
// Called from the background receiver thread, so protect the tree with a lock (see queue.cpp Guard).
void phonebook_record(uint16_t id, time_t when);

// Prints every sender in order of ID: id, name, count, date and time of the last message.
void phonebook_print(void);

// How many senders are in the tree
int  phonebook_count(void);

// Copies up to max entries, in order of ID, for the window version to show. Returns how many.
int  phonebook_snapshot(PhonebookEntry* out, int max);

// Save to / load from PHONEBOOK_FILE so the phonebook survives a restart. Return false on error.
bool phonebook_save(void);
bool phonebook_load(void);

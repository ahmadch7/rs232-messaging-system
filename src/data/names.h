/*  names.h - Names instead of station numbers (spec SHOULD S1)
 *  Owner: Ahmad
 *
 *  Spec: "The home station user may enter the name of the receiver (and/or herself) rather
 *  than a number, and a hash function is used to convert this to a numerical ID (collisions are
 *  dis-allowed). The list of names is loaded from a text file and should be checked for
 *  collisions."
 *
 *  - The names live in NAMES_FILE, one per line ('#' starts a comment). The program writes a
 *    starter file the first time if there is none.
 *  - The hash is djb2 (h = h * 33 + c, start 5381) over the name in lower case, so "Devin" and
 *    "devin" are the same station. ID = h % 254 + 1, which is always 1-254: never 0 and never
 *    255 (everyone).
 *  - Collisions are refused: if two names in the file give the same ID, the second one is not
 *    loaded and is reported (change it, for example add a surname, and restart). A typed name
 *    that is not in the file is also refused if its ID belongs to a different name in the file.
 *  - Each station still has one number on the wire: a name only chooses that number.
 */
#pragma once

#define NAMES_FILE   "C:\\myfiles\\names.txt"
#define NAMES_MAX    64
#define NAMES_LEN    32

int  namesHash(const char* name);            // 1-254 (or -1 for an empty name)
int  namesLoad(void);                        // (re)reads NAMES_FILE; returns how many names are usable
int  namesCount(void);                       // usable names (collisions not counted)
const char* namesGet(int i, int* id);        // i-th usable name and its ID, in file order
const char* namesFor(int id);                // the name that hashes to id, or NULL

// Turns what the user typed into an ID: a name in the file (any case) -> its ID; any other name
// -> its hash, unless that ID already belongs to a different listed name (collision: -1).
// Text that is not a name (empty, or starts with a digit) gives -1. why (may be NULL) gets a
// short reason on failure.
int  namesLookup(const char* text, char* why = 0, int whyCap = 0);

// How many names were refused because of a collision, and a printable list of them
int  namesCollisions(char* report, int cap);

void namesPrint(void);                       // console: every name, its ID, and any collisions

/*  menu.h - Console menus for the home / receive station
 *  Owner: Aaron (starter version written by Ahmad so the program runs from day one)
 */
#pragma once

// Shows the main menu and loops until the user picks Quit.
void runMainMenu(void);

// Small input helpers - use these instead of scanf so a bad keypress never breaks the menu.
// readLine: reads one line, removes the '\n'. Returns false at end of input.
bool readLine(char* buf, int bufSize);
// readInt: keeps asking until the user types a whole number.
int readInt(const char* prompt);

/*  config.h - Settings file cms.cfg, so each PC remembers its station ID and COM port
 *  Owner: Aaron (file format, from his home station). Loader for the main program: Ahmad.
 *
 *  cms.cfg sits next to cms.exe. One key=value per line, # starts a comment:
 *
 *      station_id=2            this PC's station ID (1-254)
 *      com_port=COM9           sets both Tx and Rx (one USB adapter + null-modem cable)
 *      tx_port=COM5            or set them separately (com0com pair on one PC)
 *      rx_port=COM6
 *      baud=9600
 *      headers=on              off = plain text, diagnostics only
 *      auto_play=on            play received recordings straight away
 *      compression=RLE         none or RLE (recordings and files you send)
 *      error_correction=on     receiver ID sent 3 times and repaired if damaged
 *      encryption=off          off, xor or vigenere: text, recordings and files
 *      key=90                  XOR key 1-255, the same on both stations
 *      password=cms-demo        Vigenere password, 1-32 characters, the same on both stations
 *      fortune_file=fortunes.txt
 *
 *  Same keys as the home_station.exe prototype (prototypes/home_station), so one file works for both programs.
 *  Settings menu option "Save settings" writes this file.
 */
#pragma once

// Loads cms.cfg from the folder cms.exe is in (or the current folder) and applies it.
// Prints one line saying what was loaded. Returns false if there is no file (defaults stay).
bool configLoad(void);

// Writes the current settings to cms.cfg next to cms.exe. Returns false on error.
bool configSave(void);

const char* configPath(void);         // full path of cms.cfg
const char* configFortuneFile(void);  // full path of the fortune file
void        configPrint(void);        // shows the file path and its current contents

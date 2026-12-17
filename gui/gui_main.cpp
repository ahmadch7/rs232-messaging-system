/*  gui_main.cpp - Window version of the Coded Messaging System (V2)
 *  Author: Ahmad Chahoud
 *
 *  Same program as cms.exe, with a window instead of the console menu. It uses the very same
 *  modules: comms/ (frames, background receiver, transfers), audio/ (record / play) and
 *  data/ (queue, cms.cfg). Nothing in those folders knows whether it runs in a console or a
 *  window, which is the point of keeping the menus separate from the work.
 *
 *  Plain Win32 API (comes with Windows and Visual Studio), so cms_gui.exe runs on any Windows PC
 *  with nothing to install. Qt would need a 40 GB install.
 *
 *  Layout: a dark sidebar with four pages (Messages, Audio & files, Settings, Diagnostics) and
 *  the connection status; each page is made of white cards on a light grey background.
 *
 *  How it fits together:
 *    - Everything the modules print (printf) is caught through a pipe and shown in the
 *      Diagnostics log, so every existing message (Sent..., CRC PASS...) is still visible.
 *    - Slow jobs (a recording takes 167 s to send at 9600 baud) run on a worker thread, so the
 *      window never freezes. One job at a time; their buttons are greyed out meanwhile.
 *    - A timer redraws the status and, when the queue changed, the message list (4 times a second).
 */
#include "comms/comms.h"
#include "comms/frame.h"
#include "comms/receiver.h"
#include "comms/transfer.h"
#include "audio/audio.h"
#include "data/queue.h"
#include "data/config.h"
#include "data/phonebook.h"
#include "data/names.h"
#include "data/inbox_store.h"
#include "comms/codec.h"
#include "comms/portlist.h"
#include "audio/recordings.h"
#include "comms/crypt.h"

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>       // ShellExecute: open the recordings folder
#include <dbt.h>          // WM_DEVICECHANGE: USB adapter plugged in / unplugged
#include <io.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _MSC_VER
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif

// ---------------------------------------------------------------------------------------
// Design tokens: one place for every colour and size, so the look stays consistent
// ---------------------------------------------------------------------------------------
static const COLORREF C_PAGE      = RGB(244, 246, 250);   // page background
static const COLORREF C_CARD      = RGB(255, 255, 255);   // cards
static const COLORREF C_BORDER    = RGB(226, 232, 240);
static const COLORREF C_TEXT      = RGB(15, 23, 42);      // slate-900, 16:1 on white
static const COLORREF C_MUTED     = RGB(71, 85, 105);     // slate-600, 7:1 on white (helper text)
static const COLORREF C_SIDEBAR   = RGB(15, 23, 42);
static const COLORREF C_SIDE_HOT  = RGB(30, 41, 59);
static const COLORREF C_SIDE_TEXT = RGB(203, 213, 225);
static const COLORREF C_SIDE_DIM  = RGB(148, 163, 184);
static const COLORREF C_PRIMARY   = RGB(37, 99, 235);     // blue-600, white text 5.2:1
static const COLORREF C_PRIMARY_H = RGB(29, 78, 216);
static const COLORREF C_DANGER    = RGB(220, 38, 38);
static const COLORREF C_OK        = RGB(22, 163, 74);
static const COLORREF C_WARN      = RGB(217, 119, 6);
static const COLORREF C_URGENT_BG = RGB(254, 242, 242);
static const COLORREF C_UNREAD_BG = RGB(239, 246, 255);

static const int SIDEBAR_W = 210;
static const int WIN_W = 1120, WIN_H = 700;
static const int MIN_DPI = 64;                  // smallest scale when resized: text still readable

// ---------------------------------------------------------------------------------------
// Control IDs, pages and private window messages
// ---------------------------------------------------------------------------------------
enum {
    ID_NAV_MESSAGES = 100, ID_NAV_AUDIO, ID_NAV_SETTINGS, ID_NAV_DIAG,
    // messages page
    ID_SORT_ARRIVAL, ID_SORT_PRIORITY, ID_LIST, ID_EMPTY, ID_DETAIL_META, ID_DETAIL_TEXT,
    ID_DISMISS, ID_CLEAR, ID_TO, ID_PRIORITY, ID_TEXT, ID_COUNT, ID_SEND, ID_SEND_HINT, ID_REPLY, ID_WHO,
    // audio page
    ID_SECONDS, ID_RATE, ID_RECORD, ID_PLAY, ID_AUDIO_INFO, ID_SEND_AUDIO, ID_SEND_AUDIO_INFO,
    ID_PICK_FILE, ID_FILE_NAME, ID_SEND_FILE, ID_PROGRESS, ID_PROGRESS_TEXT,
    ID_REC_LIST, ID_REC_INFO, ID_REC_PLAY, ID_REC_DELETE, ID_REC_FOLDER, ID_AUDIO_TO, ID_FILE_TO,
    // settings page
    ID_WELCOME, ID_STATION, ID_PORT, ID_PORT_REFRESH, ID_PORT_STATUS, ID_BAUD, ID_HEADERS, ID_AUTOPLAY, ID_SAVE, ID_SAVE_RESULT,
    ID_COMPRESSION, ID_CORRECTION, ID_ENCRYPT, ID_KEY, ID_KEY_HINT, ID_RELAY, ID_STATION_NAME,
    // diagnostics page
    ID_FORTUNES, ID_TEST_FILE, ID_RESET_STATS, ID_STATS, ID_LOG, ID_DAMAGE_ID, ID_DAMAGE_TEXT, ID_PHONEBOOK, ID_CRYPT_VIEW, ID_NOISY_REC, ID_CUT_REC,
    // always visible
    ID_TOAST, ID_TOAST_BAND,
    ID_TIMER = 1, ID_PORT_TIMER = 2   // ID_PORT_TIMER: re-read the port list shortly after a device change
};
#define WM_APP_LOG      (WM_APP + 1)   // lParam = malloc'd text from the printf pipe
#define WM_APP_JOB_DONE (WM_APP + 2)   // worker thread finished; lParam = malloc'd result text

enum Page { PAGE_MESSAGES, PAGE_AUDIO, PAGE_SETTINGS, PAGE_DIAG, PAGE_COUNT };
static const char* PAGE_TITLE[PAGE_COUNT] = { "Messages", "Audio & files", "Settings", "Diagnostics" };
static const char* PAGE_SUB[PAGE_COUNT] = {
    "Messages for this station and for everyone arrive here by themselves.",
    "Record a voice message and send it to one station or everyone, or send any file.",
    "Each PC needs its own station ID. Both stations must use the same baud rate.",
    "Test tools, link statistics and everything the program has done.",
};

// Button looks (stored in the button's user data)
enum { BTN_PRIMARY = 1, BTN_SECONDARY, BTN_DANGER, BTN_NAV, BTN_TOGGLE };

static HWND  g_wnd, g_log, g_list, g_stats;
static HFONT g_font, g_semi, g_small, g_title, g_brand, g_bigNum, g_mono;
static HBRUSH g_brPage, g_brCard;
static int   g_dpi = 96;                     // current scale: changes when the window is resized
static int   S(int v) { return MulDiv(v, g_dpi, 96); }
// Resizing (see layoutWindow): positions are written in design units for a 1120 x 700 window.
//   wide   : the design as drawn, centred in any extra width
//   narrow : (half the screen, or smaller) the sidebar gets thinner and the cards of each page
//            are stacked in one column, so the text stays almost full size; the page scrolls.
static const int SIDEBAR_NARROW = 150, NARROW_MAIN = 608;   // 608 = 24 + 560-wide card + 24
static int   g_baseDpi = 96;                  // normal size on this screen (set at start)
static bool  g_narrow = false;
static int   g_sideW = SIDEBAR_W;             // sidebar width now (design units)
static int   g_offX = 0, g_scrollY = 0;       // pixels: centring and vertical scroll
static bool  g_ready = false;                 // controls exist (WM_SIZE also comes before that)
static void layoutWindow(void);
static void placeControls(void);
static void setScroll(int y);
static void focusText(void);
static int   g_cardDx[4][6], g_cardDy[4][6];  // where each card moves in the narrow layout
static int   g_pageBottom[4];                 // design y where each page's last card ends (narrow)
// x of a design point right of the sidebar, in window pixels
static int   MX(int v) { return S(v - SIDEBAR_W + g_sideW) + g_offX; }
static HWND  item(int id) { return GetDlgItem(g_wnd, id); }
static Page  g_page = PAGE_MESSAGES;
static HWND  g_pageCtl[PAGE_COUNT][40];
static int   g_pageCtlCount[PAGE_COUNT];
static RECT  g_cards[PAGE_COUNT][6];          // design units (scaled when painted)
static int   g_cardCount[PAGE_COUNT];
static HWND  g_hot = NULL;                    // button under the mouse
static bool  g_sortPriority = false;
static bool  g_firstRun = false;

// ---------------------------------------------------------------------------------------
// printf -> log. stdout is pointed at a pipe; a thread reads it and posts the text here.
// ---------------------------------------------------------------------------------------
static HANDLE g_pipeRead;

static DWORD WINAPI pipeReader(LPVOID)
{
    char buf[1024];
    DWORD n;
    while (ReadFile(g_pipeRead, buf, sizeof(buf) - 1, &n, NULL) && n > 0) {
        buf[n] = '\0';
        char* copy = _strdup(buf);
        if (!PostMessageA(g_wnd, WM_APP_LOG, 0, (LPARAM)copy)) free(copy);
    }
    return 0;
}

static void redirectStdout(void)
{
    HANDLE w;
    if (!CreatePipe(&g_pipeRead, &w, NULL, 0)) return;
    freopen("NUL", "w", stdout);              // a window program starts with no stdout at all
    int fd = _open_osfhandle((intptr_t)w, _O_TEXT);
    if (fd < 0) return;
    _dup2(fd, _fileno(stdout));
    setvbuf(stdout, NULL, _IONBF, 0);
    CreateThread(NULL, 0, pipeReader, NULL, 0, NULL);
}

static void appendLog(const char* text)
{
    static char out[4096];
    static bool lastNewline = true;
    int o = 0;
    for (const char* p = text; *p && o < (int)sizeof(out) - 3; p++) {
        if (*p == '\r') continue;               // console progress lines use \r: skip them
        if (*p == '\n') {
            if (lastNewline) continue;
            out[o++] = '\r'; out[o++] = '\n';
            lastNewline = true;
        } else {
            out[o++] = *p;
            lastNewline = false;
        }
    }
    out[o] = '\0';
    if (o == 0) return;
    int len = GetWindowTextLengthA(g_log);
    if (len > 60000) {
        SendMessageA(g_log, EM_SETSEL, 0, len / 2);
        SendMessageA(g_log, EM_REPLACESEL, FALSE, (LPARAM)"");
        len = GetWindowTextLengthA(g_log);
    }
    SendMessageA(g_log, EM_SETSEL, len, len);
    SendMessageA(g_log, EM_REPLACESEL, FALSE, (LPARAM)out);
}

// ---------------------------------------------------------------------------------------
// Toast line at the bottom: one sentence after every action (green ok, red problem)
// ---------------------------------------------------------------------------------------
static char     g_toast[200] = "Ready.";
static COLORREF g_toastColor = C_MUTED;
static DWORD    g_toastTime = 0;

static void toast(COLORREF color, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_toast, sizeof(g_toast), fmt, ap);
    va_end(ap);
    g_toastColor = color;
    g_toastTime = GetTickCount();
    SetWindowTextA(item(ID_TOAST), g_toast);
    InvalidateRect(item(ID_TOAST), NULL, TRUE);
}

// ---------------------------------------------------------------------------------------
// Transfer progress (callback from comms/transfer.cpp, any thread) and the worker thread
// ---------------------------------------------------------------------------------------
static volatile LONG g_rxDone = 0, g_rxTotal = 0, g_rxActive = 0;
static void onTransferProgress(unsigned long done, unsigned long total, bool sending)
{
    if (sending) return;                        // sends are timed instead (see below)
    InterlockedExchange(&g_rxDone, (LONG)done);
    InterlockedExchange(&g_rxTotal, (LONG)total);
    InterlockedExchange(&g_rxActive, done < total ? 1 : 0);
}

static int g_online[32], g_onlineCount = 0;    // stations that answered the last "Who's online?"
enum Job { JOB_NONE, JOB_SEND_TEXT, JOB_FORTUNES, JOB_RECORD, JOB_PLAY, JOB_SEND_AUDIO, JOB_SEND_FILE, JOB_PING, JOB_PLAY_REC, JOB_SEND_DAMAGED };
static int g_jobDamage = 0;                     // JOB_SEND_DAMAGED: TRANSFER_TEST_FLIP or TRANSFER_TEST_CUT
static char g_recPath[260];                     // received recording being played (JOB_PLAY_REC)
static volatile LONG g_busy = 0;
static Job   g_job;
static int   g_jobTo, g_jobPriority;
static char  g_jobText[COMMS_MAX_TEXT + 1];
static char  g_jobPath[MAX_PATH];
static char  g_pickedFile[MAX_PATH] = "";
static DWORD g_jobStart;
static double g_jobSeconds;                     // expected length, for the progress bar

static int sendFortunes(int to)
{
    const char* path = configFortuneFile();
    FILE* f = fopen(path, "r");
    if (!f) { printf("  Cannot open the fortune file %s\n", path); return -1; }
    static char lines[64][COMMS_MAX_TEXT + 1];
    int count = 0;
    char line[512];
    while (count < 64 && fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0]) snprintf(lines[count++], COMMS_MAX_TEXT + 1, "%s", line);
    }
    fclose(f);
    if (count == 0) return -1;
    if (!receiverPause()) return -1;
    int sent = 0;
    for (int i = 0; i < 5; i++) {
        if (commsSendMessage(to, rand() % 8, lines[rand() % count]) >= 0) sent++;
        Sleep(100);
    }
    receiverResume();
    return sent;
}

static const char* who(int to) { static char b[32]; if (to == 255) return "everyone"; snprintf(b, sizeof b, "station %d", to); return b; }

static DWORD WINAPI worker(LPVOID)
{
    char result[200] = "";
    bool ok = false;
    switch (g_job) {
    case JOB_SEND_TEXT:
        if (receiverPause()) {
            int id = commsSendMessage(g_jobTo, g_jobPriority, g_jobText);
            receiverResume();
            ok = id >= 0;
            if (ok) snprintf(result, sizeof result, "Sent to %s (message %d).", who(g_jobTo), id);
            else snprintf(result, sizeof result, "Not sent: could not use %s. Check the COM port in Settings.", commsGetTxPort());
        } else snprintf(result, sizeof result, "Not sent: the receiver is busy with a recording. Try again when it finishes.");
        break;
    case JOB_FORTUNES: {
        int n = sendFortunes(g_jobTo);
        ok = n == 5;
        if (n >= 0) snprintf(result, sizeof result, "Fortune test: %d of 5 messages sent to %s.", n, who(g_jobTo));
        else snprintf(result, sizeof result, "Fortune test failed: no fortunes.txt next to the program, or the port is busy.");
        break;
    }
    case JOB_RECORD:
        ok = audioRecord();
        snprintf(result, sizeof result, ok ? "Recorded %d s. Press Play to listen, then Send recording." : "Recording failed: is a microphone connected?",
                 audioGetRecordSeconds());
        break;
    case JOB_PLAY:
        ok = audioPlay();
        snprintf(result, sizeof result, ok ? "Finished playing." : "Nothing to play yet: record first.");
        break;
    case JOB_PLAY_REC:
        ok = recordingsPlay(g_recPath);
        snprintf(result, sizeof result, ok ? "Finished playing the received recording." : "Could not play that recording (file missing or damaged).");
        break;
    case JOB_SEND_AUDIO:
        if (receiverPause()) { ok = transferSendAudio(g_jobTo); receiverResume(); }
        if (!ok) snprintf(result, sizeof result, "Recording not sent: record first, and check the COM port in Settings.");
        else if (g_jobTo == FRAME_BROADCAST) snprintf(result, sizeof result, "Recording sent to everyone. The other stations play it when it arrives.");
        else snprintf(result, sizeof result, "Recording sent to %s only. That station plays it and keeps it.", who(g_jobTo));
        break;
    case JOB_SEND_DAMAGED:
        if (receiverPause()) { transferDamageNext(g_jobDamage, 24); ok = transferSendAudio(g_jobTo); receiverResume(); }
        if (ok) snprintf(result, sizeof result, g_jobDamage == TRANSFER_TEST_FLIP
                 ? "Recording sent to %s with 24 bits flipped: it should fail the CRC there and still play (clicks)."
                 : "Recording sent to %s, cut off at 70%%: after 5 s it should play there with a silent end.", who(g_jobTo));
        else snprintf(result, sizeof result, "Test recording not sent: record one first, and check the COM port.");
        break;
    case JOB_SEND_FILE:
        if (receiverPause()) { ok = transferSendFile(g_jobPath, g_jobTo); receiverResume(); }
        if (ok) snprintf(result, sizeof result, "File sent to %s. It is saved in C:\\myfiles\\received there.", who(g_jobTo));
        else snprintf(result, sizeof result, "File not sent: check the file and the COM port.");
        break;
    case JOB_PING: {
        if (receiverPause()) { ok = commsSendPing(); receiverResume(); }
        if (!ok) { snprintf(result, sizeof result, "Could not ask: check the COM port and that headers are on."); break; }
        Sleep(4000);                               // the background receiver collects the answers
        int ids[32]; long long when[32];
        int n = receiverGetStations(ids, when, 32);
        time_t now = time(NULL);
        char list[200] = "";
        int found = 0;
        g_onlineCount = 0;
        for (int i = 0; i < n; i++) {
            if (now - (time_t)when[i] > 6) continue;   // only the ones that just answered
            char b[48], who[40];
            stationLabel(ids[i], who, sizeof who);       // "Devin (80)" or "Station 80"
            snprintf(b, sizeof b, "%s%s", found ? ", " : "", who);
            strncat(list, b, sizeof(list) - strlen(list) - 1);
            if (found < 32) g_online[found] = ids[i];
            found++;
        }
        g_onlineCount = found < 32 ? found : 32;   // read by the window after WM_APP_JOB_DONE
        if (found) snprintf(result, sizeof result, "Online now: %s.", list);
        else { ok = false; snprintf(result, sizeof result, "Nobody answered. Is the other program open, same baud rate, cable connected?"); }
        break;
    }
    default: break;
    }
    char* copy = _strdup(result);
    if (!PostMessageA(g_wnd, WM_APP_JOB_DONE, ok ? 1 : 0, (LPARAM)copy)) free(copy);
    return 0;
}

static const int JOB_BUTTONS[] = { ID_SEND, ID_FORTUNES, ID_TEST_FILE, ID_NOISY_REC, ID_CUT_REC, ID_RECORD, ID_PLAY, ID_SEND_AUDIO, ID_SEND_FILE, ID_SAVE, ID_WHO, ID_REC_PLAY, ID_REC_DELETE };

static void setBusy(bool busy)
{
    InterlockedExchange(&g_busy, busy ? 1 : 0);
    for (int id : JOB_BUTTONS) EnableWindow(item(id), !busy);
    if (!busy) {
        SendMessageA(item(ID_PROGRESS), PBM_SETPOS, 0, 0);
        SetWindowTextA(item(ID_PROGRESS_TEXT), "");
    }
}

static void startJob(Job job, double expectedSeconds, const char* working)
{
    if (g_busy) { toast(C_WARN, "Still busy with the last job. Wait for it to finish."); return; }
    g_job = job;
    g_jobStart = GetTickCount();
    g_jobSeconds = expectedSeconds;
    setBusy(true);
    toast(C_MUTED, "%s", working);
    HANDLE t = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    if (t) CloseHandle(t); else setBusy(false);
}

// ---------------------------------------------------------------------------------------
// Small helpers for reading and writing controls
// ---------------------------------------------------------------------------------------
static int getInt(int id, int def)
{
    char buf[64];
    GetWindowTextA(item(id), buf, sizeof(buf));
    char* p = buf;
    while (*p && (*p < '0' || *p > '9')) p++;  // "Station 2" -> 2
    if (!*p) return def;
    return atoi(p);
}
static void setInt(int id, int v) { char b[32]; snprintf(b, sizeof b, "%d", v); SetWindowTextA(item(id), b); }
static bool checked(int id) { return SendMessageA(item(id), BM_GETCHECK, 0, 0) == BST_CHECKED; }
static void setChecked(int id, bool on) { SendMessageA(item(id), BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0); }
static void comboText(int id, char* buf, int size)
{
    HWND c = item(id);
    int sel = (int)SendMessageA(c, CB_GETCURSEL, 0, 0);
    if (sel >= 0 && (int)SendMessageA(c, CB_GETLBTEXTLEN, sel, 0) < size) SendMessageA(c, CB_GETLBTEXT, sel, (LPARAM)buf);
    else GetWindowTextA(c, buf, size);
}
static void selectComboText(int id, const char* text)
{
    int idx = (int)SendMessageA(item(id), CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)text);
    if (idx >= 0) SendMessageA(item(id), CB_SETCURSEL, idx, 0);
}
static const char* priorityName(int p)
{
    static const char* names[8] = { "0  Low", "1  Low", "2  Normal", "3  Normal", "4  Normal", "5  High", "6  High", "7  Urgent" };
    return names[p & 7];
}

// ---------------------------------------------------------------------------------------
// Building controls. Every control belongs to one page (or -1 = always visible).
// ---------------------------------------------------------------------------------------
static int g_building = -1;                     // page the next controls belong to

// Every control remembers where it sits in design units (1120 x 700 at 96 dpi) and which font it
// uses, so a resize can move and re-font everything (layoutWindow, further down).
enum { F_NORMAL, F_SEMI, F_SMALL, F_TITLE, F_BRAND, F_BIGNUM, F_MONO };
struct Placed { HWND h; short x, y, w, h_; char font, page, card; };
static Placed g_placed[256];
static int    g_placedCount = 0;

static HFONT fontByIndex(int i)
{
    switch (i) { case F_SEMI: return g_semi; case F_SMALL: return g_small; case F_TITLE: return g_title;
                 case F_BRAND: return g_brand; case F_BIGNUM: return g_bigNum; case F_MONO: return g_mono; default: return g_font; }
}

static HWND add(const char* cls, const char* text, DWORD style, int x, int y, int w, int h, int id, DWORD ex = 0, HFONT f = NULL)
{
    HWND c = CreateWindowExA(ex, cls, text, WS_CHILD | WS_CLIPSIBLINGS | style, S(x), S(y), S(w), S(h),
                             g_wnd, (HMENU)(INT_PTR)id, GetModuleHandleA(NULL), NULL);
    SendMessageA(c, WM_SETFONT, (WPARAM)(f ? f : g_font), TRUE);
    if (g_placedCount < 256) {
        Placed* pl = &g_placed[g_placedCount++];
        pl->h = c; pl->x = (short)x; pl->y = (short)y; pl->w = (short)w; pl->h_ = (short)h;
        pl->font = (char)(f == g_semi ? F_SEMI : f == g_small ? F_SMALL : f == g_title ? F_TITLE :
                          f == g_brand ? F_BRAND : f == g_bigNum ? F_BIGNUM : f == g_mono ? F_MONO : F_NORMAL);
        pl->page = (char)g_building;
        pl->card = -1;                           // the card it sits on moves it in the narrow layout
        for (int i = 0; g_building >= 0 && i < g_cardCount[g_building]; i++) {
            const RECT& r = g_cards[g_building][i];
            if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) pl->card = (char)i;
        }
    }
    if (g_building >= 0) g_pageCtl[g_building][g_pageCtlCount[g_building]++] = c;
    else ShowWindow(c, SW_SHOW);
    return c;
}

// Static text. muted = grey helper text. Text on cards gets a white background (see WM_CTLCOLORSTATIC).
static HWND text(const char* t, int x, int y, int w, int h = 20, HFONT f = NULL, bool muted = false, int id = -1)
{
    HWND c = add("STATIC", t, SS_LEFT | SS_NOPREFIX, x, y, w, h, id, 0, f);
    if (muted) SetPropA(c, "muted", (HANDLE)1);
    return c;
}

static LRESULT CALLBACK buttonProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);

static HWND button(const char* t, int x, int y, int w, int h, int id, int look)
{
    HWND b = add("BUTTON", t, WS_TABSTOP | BS_OWNERDRAW, x, y, w, h, id);
    SetWindowLongPtrA(b, GWLP_USERDATA, look);
    SetWindowSubclass(b, buttonProc, 1, 0);
    return b;
}
static HWND edit(int x, int y, int w, int id, DWORD style = 0)
{
    return add("EDIT", "", WS_TABSTOP | ES_AUTOHSCROLL | style, x, y, w, 28, id, WS_EX_CLIENTEDGE);
}
// Mouse wheel: a list or text box that has nothing (left) to scroll passes the wheel on to the
// page, and a closed drop-down never changes its value by scrolling (no baud rate changed by
// accident while scrolling the Settings page). Open drop-downs and real scrolling work as usual.
static LRESULT CALLBACK wheelProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
{
    if (m != WM_MOUSEWHEEL) return DefSubclassProc(h, m, wp, lp);
    char cls[32];
    GetClassNameA(h, cls, sizeof cls);
    if (_stricmp(cls, "ComboBox") == 0) {
        if (SendMessageA(h, CB_GETDROPPEDSTATE, 0, 0)) return DefSubclassProc(h, m, wp, lp);
        return SendMessageA(g_wnd, WM_MOUSEWHEEL, wp, lp);
    }
    SCROLLINFO si = { sizeof(si), SIF_ALL };
    if ((GetWindowLongPtrA(h, GWL_STYLE) & WS_VSCROLL) && GetScrollInfo(h, SB_VERT, &si) &&
        si.nMax - si.nMin + 1 > (int)si.nPage) {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        bool atTop = si.nPos <= si.nMin, atBottom = si.nPos + (int)si.nPage > si.nMax;
        if ((delta > 0 && !atTop) || (delta < 0 && !atBottom)) return DefSubclassProc(h, m, wp, lp);
    }
    return SendMessageA(g_wnd, WM_MOUSEWHEEL, wp, lp);
}

static HWND combo(int x, int y, int w, int id, const char* const* items, int n, bool editable = false)
{
    HWND c = add("COMBOBOX", "", WS_TABSTOP | WS_VSCROLL | (editable ? CBS_DROPDOWN : CBS_DROPDOWNLIST), x, y, w, 260, id);
    SetWindowSubclass(c, wheelProc, 2, 0);
    for (int i = 0; i < n; i++) SendMessageA(c, CB_ADDSTRING, 0, (LPARAM)items[i]);
    return c;
}
static HWND check(const char* t, int x, int y, int w, int id) { return add("BUTTON", t, WS_TABSTOP | BS_AUTOCHECKBOX, x, y, w, 24, id); }
static void card(int page, int x, int y, int w, int h) { RECT r = { x, y, x + w, y + h }; g_cards[page][g_cardCount[page]++] = r; }
static HWND cardTitle(const char* t, int x, int y, int w) { return text(t, x, y, w, 24, g_semi); }

// ---------------------------------------------------------------------------------------
// COM ports: a live table of every serial port Windows knows (comms/portlist.cpp)
//   - one row per port: plugged-in ones first, then USB adapters Windows has seen before but
//     that are unplugged now. Columns: port, Device Manager name (with the chip), status.
//   - it follows the hardware by itself, two ways: Windows' plug/unplug message
//     (WM_DEVICECHANGE), and a check every second of Windows' list of present ports, for
//     drivers that never send the message. A port that just came or went is marked for 15 s.
//   - click a row to pick that port; the coloured line under the table says whether it can be
//     used. Save settings makes this station use it.
// ---------------------------------------------------------------------------------------
static PortInfo g_ports[PORTLIST_MAX];
static int      g_portCount = 0;
static COLORREF g_portStatusColor = C_MUTED;
static char     g_pickedPort[16] = "";            // port picked in the table (used after Save)
static bool     g_presentNow[256];                // by COM number: plugged in at the last scan
static bool     g_serialSig[256];                 // by COM number: in Windows' list at the last check
static DWORD    g_changedAt[256];                 // GetTickCount() of the last plug / unplug
static bool     g_portsScanned = false, g_fillingPorts = false;
static COLORREF g_rowColor[PORTLIST_MAX + 1];      // status colour of each table row
static const DWORD JUST_CHANGED_MS = 15000;
static const int PORT_COLS[3] = { 64, 226, 212 };

static int comNum(const char* name)
{
    int n = (name[0] == 'C' && name[1] == 'O' && name[2] == 'M') ? atoi(name + 3) : 0;
    return n > 0 && n < 256 ? n : 0;
}

// Text colours one shade darker than the dots/toasts, so text stays readable (4.5:1 on white)
static COLORREF textShade(COLORREF c)
{
    if (c == C_OK) return RGB(21, 128, 61);
    if (c == C_WARN) return RGB(180, 83, 9);
    if (c == C_DANGER) return RGB(185, 28, 28);
    return c;
}

static void setPortStatus(COLORREF color, const char* fmt, ...)
{
    color = textShade(color);
    char b[300], old[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    GetWindowTextA(item(ID_PORT_STATUS), old, sizeof old);
    if (strcmp(old, b) == 0 && color == g_portStatusColor) return;
    g_portStatusColor = color;
    SetWindowTextA(item(ID_PORT_STATUS), b);
    InvalidateRect(item(ID_PORT_STATUS), NULL, TRUE);
}

static bool pickedPort(char* name, int cap, bool = false)
{
    return portNameFromText(g_pickedPort, name, cap);
}

static bool receiverHasPort(void)
{
    char st[128];
    receiverStatusText(st, sizeof st);
    return strstr(st, "listening") || strstr(st, "receiving");
}

static int onlyUsbAdapter(void)   // index of the one plugged-in USB adapter, -1 if none or several
{
    int found = -1;
    for (int i = 0; i < g_portCount; i++)
        if (g_ports[i].present && g_ports[i].kind == PORT_KIND_USB) { if (found >= 0) return -1; found = i; }
    return found;
}

static bool justChanged(const char* name)
{
    int n = comNum(name);
    return n && g_changedAt[n] && GetTickCount() - g_changedAt[n] < JUST_CHANGED_MS;
}

// Status column text and colour for one port
static COLORREF portRowStatus(const PortInfo* p, char* out, int cap)
{
    bool ours = strcmp(p->name, commsGetRxPort()) == 0;
    bool just = justChanged(p->name);
    const char* virt = p->kind == PORT_KIND_VIRTUAL ? " (virtual)" : "";
    if (!p->present) {
        snprintf(out, (size_t)cap, just ? "Unplugged just now" : "Not plugged in");
        return just ? C_DANGER : C_MUTED;
    }
    if (ours && receiverHasPort()) { snprintf(out, (size_t)cap, "This station - listening"); return C_PRIMARY; }
    if (ours)                      { snprintf(out, (size_t)cap, "This station - opening..."); return C_WARN; }
    if (p->busy == PORT_IN_USE)    { snprintf(out, (size_t)cap, "In use by another program"); return C_WARN; }
    if (p->kind == PORT_KIND_BLUETOOTH) { snprintf(out, (size_t)cap, "Bluetooth, not a cable"); return C_MUTED; }
    if (strstr(p->description, "Active Management")) {   // Intel AMT remote console: always there, never a cable
        snprintf(out, (size_t)cap, "Not a cable (Intel AMT)"); return C_MUTED;
    }
    snprintf(out, (size_t)cap, just ? "Plugged in just now%s" : "Plugged in%s", virt);
    return C_OK;
}

static void updatePortStatus(bool = false)
{
    char name[16];
    if (!pickedPort(name, sizeof name)) {
        setPortStatus(C_DANGER, "Click a port in the table above.");
        return;
    }
    int i = portFind(g_ports, g_portCount, name);
    bool inUseHere = receiverHasPort() && strcmp(name, commsGetRxPort()) == 0;
    int usb = onlyUsbAdapter();
    char hint[120] = "";
    if (usb >= 0 && strcmp(g_ports[usb].name, name) != 0)
        snprintf(hint, sizeof hint, " The USB adapter is on %s right now: click it and press Save settings.", g_ports[usb].name);

    if (i < 0) {
        setPortStatus(C_DANGER, "%s is not on this PC. Plug in the USB-to-RS232 adapter; the table updates by itself.%s", name, hint);
        return;
    }
    const PortInfo* p = &g_ports[i];
    char what[80];
    snprintf(what, sizeof what, "%s%s%s", portKindText(p->kind), p->chip[0] ? ", " : "", p->chip);
    if (!p->present)
        setPortStatus(C_DANGER, "%s is not plugged in (%s, %s). Plug it in; the table updates by itself.%s", name, p->description, what, hint);
    else if (inUseHere)
        setPortStatus(C_OK, "%s is plugged in and this station is listening on it. To check the cable to the other PC, use Who's online? on the Messages page.", name);
    else if (p->busy == PORT_IN_USE)
        setPortStatus(C_WARN, "%s is plugged in, but another program has it open (a second CMS window, PuTTY, Arduino IDE?). Close it, then press Refresh.", name);
    else if (p->kind == PORT_KIND_BLUETOOTH)
        setPortStatus(C_WARN, "%s is a Bluetooth link, not the RS-232 cable. Pick the USB adapter instead.%s", name, hint);
    else if (p->kind == PORT_KIND_VIRTUAL && strcmp(name, commsGetRxPort()) != 0)
        setPortStatus(C_PRIMARY, "%s is a com0com virtual port: for testing two copies on this PC, not for the cable. Press Save settings to use it.", name);
    else if (strcmp(name, commsGetRxPort()) == 0)
        setPortStatus(C_WARN, "%s is plugged in. Opening it... if this stays, press Refresh.", name);
    else
        setPortStatus(C_OK, "%s is plugged in and free. Press Save settings to use it.", name);
}

// Open the picked port for a moment to see whether another program holds it. Only the picked
// port: opening ports resets boards like an Arduino, and Bluetooth ports can hang.
static void checkPickedPortBusy(bool = false)
{
    char name[16];
    if (!pickedPort(name, sizeof name)) return;
    int i = portFind(g_ports, g_portCount, name);
    if (i < 0 || !g_ports[i].present || g_ports[i].kind == PORT_KIND_BLUETOOTH) return;
    if (receiverHasPort() && strcmp(name, commsGetRxPort()) == 0) { g_ports[i].busy = PORT_BUSY_UNKNOWN; return; }
    g_ports[i].busy = portCheckBusy(name);
}

static void setPortRowHeight(void)
{
    HIMAGELIST rows = ImageList_Create(1, S(26), ILC_COLOR, 1, 1);
    HIMAGELIST old = ListView_SetImageList(item(ID_PORT), rows, LVSIL_SMALL);
    if (old) ImageList_Destroy(old);
}

// Refresh only the Status column (once a second, and when the receiver opens or loses its port)
static void updatePortRowTexts(void)
{
    HWND lv = item(ID_PORT);
    bool changed = false;
    for (int i = 0; i < g_portCount; i++) {
        char want[64], have[64] = "";
        COLORREF c = portRowStatus(&g_ports[i], want, sizeof want);
        ListView_GetItemText(lv, i, 2, have, sizeof have);
        if (strcmp(want, have) != 0 || c != g_rowColor[i]) {
            g_rowColor[i] = c;
            ListView_SetItemText(lv, i, 2, want);
            changed = true;
        }
    }
    if (changed) InvalidateRect(lv, NULL, FALSE);
}

static void rebuildPortRows(void)
{
    HWND lv = item(ID_PORT);
    g_fillingPorts = true;
    SendMessageA(lv, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(lv);
    int sel = -1;
    for (int i = 0; i <= g_portCount; i++) {
        char port[16], device[140], status[64];
        if (i < g_portCount) {
            const PortInfo* p = &g_ports[i];
            snprintf(port, sizeof port, "%s", p->name);
            if (p->chip[0]) snprintf(device, sizeof device, "%s (%s)", p->description, p->chip);
            else snprintf(device, sizeof device, "%s", p->description);
            g_rowColor[i] = portRowStatus(p, status, sizeof status);
            if (strcmp(p->name, g_pickedPort) == 0) sel = i;
        } else {                                       // picked/saved port Windows has never seen
            if (sel >= 0 || !g_pickedPort[0]) break;
            snprintf(port, sizeof port, "%s", g_pickedPort);
            snprintf(device, sizeof device, "Not found on this PC");
            snprintf(status, sizeof status, "Missing");
            g_rowColor[i] = C_DANGER;
            sel = i;
        }
        LVITEMA it;
        memset(&it, 0, sizeof it);
        it.mask = LVIF_TEXT;
        it.iItem = i;
        it.pszText = port;
        SendMessageA(lv, LVM_INSERTITEMA, 0, (LPARAM)&it);
        ListView_SetItemText(lv, i, 1, device);
        ListView_SetItemText(lv, i, 2, status);
    }
    if (sel >= 0) {
        ListView_SetItemState(lv, sel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(lv, sel, FALSE);
    }
    SendMessageA(lv, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(lv, NULL, TRUE);
    g_fillingPorts = false;
}

// Re-read every port from Windows, mark what came or went since last time, redraw the table.
static void fillPorts(bool announce)
{
    g_portCount = portListScan(g_ports, PORTLIST_MAX);
    bool now[256] = { false };
    for (int i = 0; i < g_portCount; i++)
        if (g_ports[i].present) now[comNum(g_ports[i].name)] = true;
    char came[16] = "", went[16] = "";
    int cameCount = 0, wentCount = 0;
    if (g_portsScanned) {
        for (int n = 1; n < 256; n++) {
            if (now[n] == g_presentNow[n]) continue;
            g_changedAt[n] = GetTickCount();
            if (now[n]) { cameCount++; snprintf(came, sizeof came, "COM%d", n); }
            else        { wentCount++; snprintf(went, sizeof went, "COM%d", n); }
        }
    }
    memcpy(g_presentNow, now, sizeof now);
    g_portsScanned = true;

    if (!g_pickedPort[0]) snprintf(g_pickedPort, sizeof g_pickedPort, "%s", commsGetRxPort());
    int usb = onlyUsbAdapter();                    // first start: suggest the only USB adapter
    if (g_firstRun && usb >= 0 && strcmp(g_pickedPort, commsGetRxPort()) == 0)
        snprintf(g_pickedPort, sizeof g_pickedPort, "%s", g_ports[usb].name);

    checkPickedPortBusy();
    rebuildPortRows();
    updatePortStatus();

    if (cameCount) {
        int i = portFind(g_ports, g_portCount, came);
        bool ours = strcmp(came, commsGetRxPort()) == 0;
        toast(C_OK, ours ? "%s is plugged in again (%s). The receiver picks it up by itself."
                         : "%s plugged in: %s. Click it in Settings to use it.",
              came, i >= 0 ? g_ports[i].description : "serial port");
    } else if (wentCount) {
        bool ours = strcmp(went, commsGetRxPort()) == 0;
        toast(ours ? C_DANGER : C_WARN, ours ? "%s was unplugged. This station cannot send or receive until it is back."
                                             : "%s was unplugged.", went);
    } else if (announce) {
        int present = 0;
        for (int i = 0; i < g_portCount; i++) present += g_ports[i].present;
        toast(C_MUTED, "%d port(s) plugged in, %d known but unplugged.", present, g_portCount - present);
    }
}

// Once a second: has Windows' list of present ports changed? (cheap registry read)
static void pollPorts(void)
{
    bool sig[256] = { false };
    HKEY key;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &key) == ERROR_SUCCESS) {
        for (DWORD i = 0; i < 256; i++) {
            char name[256], data[32];
            DWORD nameLen = sizeof name, dataLen = sizeof(data) - 1, type;
            if (RegEnumValueA(key, i, name, &nameLen, NULL, &type, (BYTE*)data, &dataLen) != ERROR_SUCCESS) break;
            data[dataLen] = 0;
            char pn[16];
            if (type == REG_SZ && portNameFromText(data, pn, sizeof pn)) sig[comNum(pn)] = true;
        }
        RegCloseKey(key);
    }
    if (memcmp(sig, g_serialSig, sizeof sig) != 0) {
        memcpy(g_serialSig, sig, sizeof sig);
        fillPorts(false);
    } else {
        updatePortRowTexts();                     // "just now" marks fade, receiver state changes
    }
}

// ---------------------------------------------------------------------------------------
// Pages
// ---------------------------------------------------------------------------------------
// Inbox column widths in design units, and the taller-rows trick (a 1-pixel-wide image list
// whose height sets the row height). Both are re-applied when the window is resized.
static const int INBOX_COLS[4] = { 92, 92, 70, 266 };
static const int STATS_COLS[2] = { 196, 44 };
static void setInboxRowHeight(void)
{
    HIMAGELIST rows = ImageList_Create(1, S(30), ILC_COLOR, 1, 1);
    HIMAGELIST old = ListView_SetImageList(g_list, rows, LVSIL_SMALL);
    if (old) ImageList_Destroy(old);
}

static void buildMessagesPage(void)
{
    g_building = PAGE_MESSAGES;
    const int X = SIDEBAR_W + 24;
    // Inbox card
    card(PAGE_MESSAGES, X, 96, 560, 556);
    cardTitle("Inbox", X + 18, 110, 200);
    button("Newest first", X + 330, 106, 104, 30, ID_SORT_ARRIVAL, BTN_TOGGLE);
    button("By priority", X + 438, 106, 104, 30, ID_SORT_PRIORITY, BTN_TOGGLE);
    g_list = add(WC_LISTVIEWA, "", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
                 X + 18, 146, 524, 270, ID_LIST);
    ListView_SetExtendedListViewStyle(g_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    const char* heads[] = { "From", "Priority", "Time", "Message" };
    for (int i = 0; i < 4; i++) {
        LVCOLUMNA col;
        memset(&col, 0, sizeof(col));
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = (char*)heads[i];
        col.cx = S(INBOX_COLS[i]);
        SendMessageA(g_list, LVM_INSERTCOLUMNA, i, (LPARAM)&col);
    }
    setInboxRowHeight();
    text("No messages yet\r\n\r\nMessages for this station and for everyone show up here as soon as they arrive. "
         "Nobody has to press \"listen\".", X + 70, 230, 420, 100, NULL, true, ID_EMPTY);
    SetWindowLongPtrA(item(ID_EMPTY), GWL_STYLE, GetWindowLongPtrA(item(ID_EMPTY), GWL_STYLE) | SS_CENTER);

    // reading pane
    text("Select a message to read it.", X + 18, 430, 524, 20, g_semi, false, ID_DETAIL_META);
    add("EDIT", "", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL, X + 18, 456, 524, 140, ID_DETAIL_TEXT, WS_EX_CLIENTEDGE);
    button("Reply", X + 18, 606, 110, 34, ID_REPLY, BTN_PRIMARY);
    button("Dismiss", X + 136, 606, 110, 34, ID_DISMISS, BTN_SECONDARY);
    text("Del also dismisses", X + 256, 614, 150, 20, g_small, true);
    button("Clear all", X + 422, 606, 120, 34, ID_CLEAR, BTN_DANGER);

    // Compose card
    const int CX = X + 580;
    card(PAGE_MESSAGES, CX, 96, 290, 556);
    cardTitle("New message", CX + 18, 110, 200);
    text("To", CX + 18, 146, 100, 20, NULL, true);
    button("Who's online?", CX + 152, 138, 120, 26, ID_WHO, BTN_SECONDARY);
    static const char* const TO[] = { "Everyone (255)", "Station 1", "Station 2", "Station 3", "Station 4", "Station 5" };
    combo(CX + 18, 168, 254, ID_TO, TO, 6, true);
    text("Priority", CX + 18, 208, 100, 20, NULL, true);
    static const char* const PR[] = { "0  Low", "1  Low", "2  Normal", "3  Normal", "4  Normal", "5  High", "6  High", "7  Urgent" };
    combo(CX + 18, 230, 254, ID_PRIORITY, PR, 8);
    text("Message", CX + 18, 270, 100, 20, NULL, true);
    add("EDIT", "", WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL, CX + 18, 292, 254, 210, ID_TEXT, WS_EX_CLIENTEDGE);
    SendMessageA(item(ID_TEXT), EM_LIMITTEXT, COMMS_MAX_TEXT, 0);
    text("0 / 140", CX + 192, 508, 80, 20, g_small, true, ID_COUNT);
    SetWindowLongPtrA(item(ID_COUNT), GWL_STYLE, GetWindowLongPtrA(item(ID_COUNT), GWL_STYLE) | SS_RIGHT);
    button("Send", CX + 18, 560, 254, 40, ID_SEND, BTN_PRIMARY);
    text("Ctrl+Enter sends", CX + 18, 610, 254, 20, g_small, true, ID_SEND_HINT);
    SetWindowLongPtrA(item(ID_SEND_HINT), GWL_STYLE, GetWindowLongPtrA(item(ID_SEND_HINT), GWL_STYLE) | SS_CENTER);

    SendMessageA(item(ID_PRIORITY), CB_SETCURSEL, 3, 0);
    SendMessageA(item(ID_TO), CB_SETCURSEL, 2, 0);
}

// ---------------------------------------------------------------------------------------
// Received recordings (Audio & files page)
// ---------------------------------------------------------------------------------------
static const int REC_COLS[3] = { 178, 80, 110 };
static RecordingInfo g_recs[RECORDINGS_MAX];
static int g_recCount = 0;

static void setListRowHeight(HWND lv, int px)    // taller rows: a 1-pixel-wide image list sets the height
{
    HIMAGELIST rows = ImageList_Create(1, S(px), ILC_COLOR, 1, 1);
    HIMAGELIST old = ListView_SetImageList(lv, rows, LVSIL_SMALL);
    if (old) ImageList_Destroy(old);
}

static void fillRecordings(void)
{
    HWND lv = item(ID_REC_LIST);
    char keep[260] = "";
    int sel = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
    if (sel >= 0 && sel < g_recCount) snprintf(keep, sizeof keep, "%s", g_recs[sel].path);
    g_recCount = recordingsList(g_recs, RECORDINGS_MAX);
    SendMessageA(lv, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(lv);
    int newSel = g_recCount > 0 ? 0 : -1;
    for (int i = 0; i < g_recCount; i++) {
        char len[24], q[24];
        snprintf(len, sizeof len, "%.1f s", g_recs[i].seconds);
        snprintf(q, sizeof q, "%d Hz", g_recs[i].rate);
        LVITEMA it;
        memset(&it, 0, sizeof it);
        it.mask = LVIF_TEXT;
        it.iItem = i;
        it.pszText = g_recs[i].when;
        SendMessageA(lv, LVM_INSERTITEMA, 0, (LPARAM)&it);
        ListView_SetItemText(lv, i, 1, len);
        ListView_SetItemText(lv, i, 2, q);
        if (keep[0] && strcmp(keep, g_recs[i].path) == 0) newSel = i;
    }
    if (newSel >= 0) ListView_SetItemState(lv, newSel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    SendMessageA(lv, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(lv, NULL, TRUE);
    char info[120];
    if (g_recCount == 0) snprintf(info, sizeof info, "None yet. Every recording that arrives is kept here.");
    else snprintf(info, sizeof info, "%d kept. Double-click one to play it again.", g_recCount);
    SetWindowTextA(item(ID_REC_INFO), info);
}

static int pickedRecording(void)
{
    int sel = ListView_GetNextItem(item(ID_REC_LIST), -1, LVNI_SELECTED);
    return sel >= 0 && sel < g_recCount ? sel : -1;
}

static void startJob(Job job, double expectedSeconds, const char* working);

static void playPickedRecording(void)
{
    int i = pickedRecording();
    if (i < 0) { toast(C_DANGER, g_recCount ? "Click a recording in the list first." : "No recordings received yet."); return; }
    if (g_busy) return;
    snprintf(g_recPath, sizeof g_recPath, "%s", g_recs[i].path);
    char msg[80];
    snprintf(msg, sizeof msg, "Playing the recording from %s...", g_recs[i].when);
    startJob(JOB_PLAY_REC, g_recs[i].seconds, msg);
}

static void buildAudioPage(void)
{
    g_building = PAGE_AUDIO;
    const int X = SIDEBAR_W + 24;
    static const char* const SECS[]  = { "5 seconds", "8 seconds", "10 seconds", "15 seconds" };
    static const char* const RATES[] = { "8000 Hz (smaller)", "16000 Hz (clearer)" };

    card(PAGE_AUDIO, X, 96, 420, 260);
    cardTitle("1. Record a voice message", X + 18, 110, 380);
    text("Length", X + 18, 148, 120, 20, NULL, true);
    combo(X + 18, 170, 180, ID_SECONDS, SECS, 4);
    text("Quality", X + 216, 148, 120, 20, NULL, true);
    combo(X + 216, 170, 186, ID_RATE, RATES, 2);
    button("Record", X + 18, 220, 180, 40, ID_RECORD, BTN_PRIMARY);
    button("Play", X + 216, 220, 186, 40, ID_PLAY, BTN_SECONDARY);
    text("Nothing recorded yet.", X + 18, 278, 384, 60, NULL, true, ID_AUDIO_INFO);

    card(PAGE_AUDIO, X + 440, 96, 430, 260);
    cardTitle("2. Send the recording", X + 458, 110, 380);
    text("To", X + 458, 148, 40, 20, NULL, true);
    combo(X + 500, 142, 352, ID_AUDIO_TO, NULL, 0, true);   // Everyone, or one station: only it plays and keeps it
    button("Send recording", X + 458, 184, 394, 40, ID_SEND_AUDIO, BTN_PRIMARY);
    text("", X + 458, 232, 394, 34, NULL, true, ID_SEND_AUDIO_INFO);
    add(PROGRESS_CLASSA, "", PBS_SMOOTH, X + 458, 270, 394, 14, ID_PROGRESS);   // sending, receiving, playing
    SendMessageA(item(ID_PROGRESS), PBM_SETRANGE32, 0, 1000);
    text("", X + 458, 292, 394, 40, NULL, true, ID_PROGRESS_TEXT);

    // Two columns of cards (no full-width ones), so a narrow window can stack them
    card(PAGE_AUDIO, X, 376, 420, 276);
    cardTitle("Send a file", X + 18, 390, 380);
    text("Any file up to 1 MB, saved in C:\\myfiles\\received. A BMP picture opens on the "
         "receiving station by itself.", X + 18, 418, 384, 40, NULL, true);
    text("To", X + 18, 470, 40, 20, NULL, true);
    combo(X + 60, 464, 342, ID_FILE_TO, NULL, 0, true);
    button("Choose file...", X + 18, 504, 160, 34, ID_PICK_FILE, BTN_SECONDARY);
    text("No file chosen", X + 18, 546, 384, 40, NULL, false, ID_FILE_NAME);
    button("Send file", X + 18, 594, 384, 40, ID_SEND_FILE, BTN_PRIMARY);

    // Every recording that arrives is saved as a .wav (audio/recordings.cpp), so it can be played
    // again any time instead of only once. Newest first; double-click a row to play it.
    card(PAGE_AUDIO, X + 440, 376, 430, 276);
    cardTitle("Received recordings", X + 458, 390, 380);
    text("", X + 458, 418, 394, 20, NULL, true, ID_REC_INFO);
    HWND rl = add(WC_LISTVIEWA, "", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
                  X + 458, 444, 394, 136, ID_REC_LIST);
    ListView_SetExtendedListViewStyle(rl, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    const char* recHeads[] = { "Received", "Length", "Quality" };
    for (int i = 0; i < 3; i++) {
        LVCOLUMNA col;
        memset(&col, 0, sizeof(col));
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = (char*)recHeads[i];
        col.cx = S(REC_COLS[i]);
        SendMessageA(rl, LVM_INSERTCOLUMNA, i, (LPARAM)&col);
    }
    setListRowHeight(rl, 26);
    button("Play", X + 458, 594, 130, 40, ID_REC_PLAY, BTN_PRIMARY);
    button("Delete", X + 598, 594, 110, 40, ID_REC_DELETE, BTN_SECONDARY);
    button("Open folder", X + 718, 594, 134, 40, ID_REC_FOLDER, BTN_SECONDARY);

    SendMessageA(item(ID_SECONDS), CB_SETCURSEL, 2, 0);   // 10 seconds
    SendMessageA(item(ID_RATE), CB_SETCURSEL, 0, 0);
}

static void buildSettingsPage(void)
{
    g_building = PAGE_SETTINGS;
    const int X = SIDEBAR_W + 24;
    static const char* const BAUDS[] = { "1200", "2400", "4800", "9600", "14400", "19200", "38400", "57600", "115200",
                                         "230400", "460800", "921600" };   // last three: USB (FTDI) adapters only
    static const char* const CODECS[] = { "Off", "RLE", "PCM8" };   // index 2 = CODEC_PCM8 (method 3)

    card(PAGE_SETTINGS, X, 96, 560, 556);
    text("", X + 18, 108, 524, 40, g_semi, false, ID_WELCOME);
    text("Station ID or name", X + 18, 150, 200, 20, g_semi);
    edit(X + 18, 174, 120, ID_STATION);
    text("", X + 152, 180, 390, 20, NULL, true, ID_STATION_NAME);
    text("A name is shown to others; a number keeps you private.", X + 18, 206, 524, 20, NULL, true);

    text("COM port", X + 18, 242, 200, 20, g_semi);
    button("Refresh", X + 430, 236, 112, 30, ID_PORT_REFRESH, BTN_SECONDARY);
    // Live table of every port (see fillPorts / pollPorts): click a row to pick it
    HWND pl = add(WC_LISTVIEWA, "", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
                  X + 18, 272, 524, 170, ID_PORT);
    ListView_SetExtendedListViewStyle(pl, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    const char* portHeads[] = { "Port", "Device", "Status" };
    for (int i = 0; i < 3; i++) {
        LVCOLUMNA col;
        memset(&col, 0, sizeof(col));
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = (char*)portHeads[i];
        col.cx = S(PORT_COLS[i]);
        SendMessageA(pl, LVM_INSERTCOLUMNA, i, (LPARAM)&col);
    }
    setPortRowHeight();
    text("", X + 18, 448, 524, 40, NULL, false, ID_PORT_STATUS);   // coloured: see updatePortStatus()

    text("Baud rate", X + 18, 500, 200, 20, g_semi);
    combo(X + 18, 524, 120, ID_BAUD, BAUDS, 12);
    text("Same on both stations. 9600 is safest; 115200 is 12x faster; 230400+ needs USB adapters.", X + 152, 520, 390, 40, NULL, true);

    button("Save settings", X + 18, 590, 180, 40, ID_SAVE, BTN_PRIMARY);
    text("", X + 214, 600, 330, 20, NULL, true, ID_SAVE_RESULT);

    card(PAGE_SETTINGS, X + 580, 96, 290, 556);
    cardTitle("Link options", X + 598, 110, 250);
    check("Error correction", X + 598, 146, 250, ID_CORRECTION);
    text("Sends the receiver ID three times and repairs it if noise damages it.", X + 620, 170, 232, 40, NULL, true);
    // Encryption: text, recordings and files (comms/crypt.h). One key box: a number for XOR,
    // a password for Vigenere (the box remembers both while you switch).
    static const char* const CRYPTS[] = { "Off", "XOR", "Vigenere" };
    text("Encryption", X + 598, 220, 120, 20, g_semi);
    combo(X + 720, 214, 132, ID_ENCRYPT, CRYPTS, 3);
    text("Key", X + 598, 256, 40, 20, NULL, true);
    edit(X + 640, 250, 212, ID_KEY);
    text("", X + 598, 284, 254, 40, NULL, true, ID_KEY_HINT);
    check("Frame headers on", X + 598, 340, 250, ID_HEADERS);
    text("Leave on. Off sends plain text without IDs, for testing only.", X + 620, 364, 232, 40, NULL, true);
    check("Play recordings on arrival", X + 598, 420, 250, ID_AUTOPLAY);
    text("Off: they wait in Audio & files until you press Play.", X + 620, 444, 232, 40, NULL, true);
    text("Compression", X + 598, 496, 200, 20, g_semi);
    combo(X + 598, 520, 130, ID_COMPRESSION, CODECS, 3);
    text("RLE: lossless. PCM8: recordings at half size (lossy), files still use RLE.", X + 598, 554, 254, 40, NULL, true);
    check("Relay to the next station (ring)", X + 598, 604, 254, ID_RELAY);
    text("Only for 3 or more stations wired in a ring.", X + 598, 626, 254, 20, g_small, true);
}

static void buildDiagPage(void)
{
    g_building = PAGE_DIAG;
    const int X = SIDEBAR_W + 24;
    card(PAGE_DIAG, X, 96, 300, 556);
    cardTitle("Tests", X + 18, 110, 260);
    button("Send 5 fortune messages", X + 18, 146, 264, 38, ID_FORTUNES, BTN_SECONDARY);
    button("Send test file", X + 18, 192, 264, 38, ID_TEST_FILE, BTN_SECONDARY);
    button("Bad address", X + 18, 238, 130, 34, ID_DAMAGE_ID, BTN_SECONDARY);      // one bit flipped on purpose
    button("Bad text", X + 152, 238, 130, 34, ID_DAMAGE_TEXT, BTN_SECONDARY);
    button("Noisy recording", X + 18, 278, 130, 34, ID_NOISY_REC, BTN_SECONDARY);  // 24 bits flipped
    button("Cut-off recording", X + 152, 278, 130, 34, ID_CUT_REC, BTN_SECONDARY);  // stops at 70%
    button("Show phonebook", X + 18, 318, 264, 34, ID_PHONEBOOK, BTN_SECONDARY);
    cardTitle("Link statistics", X + 18, 360, 260);
    g_stats = add(WC_LISTVIEWA, "", LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_NOSORTHEADER, X + 18, 386, 264, 220, ID_STATS);
    ListView_SetExtendedListViewStyle(g_stats, LVS_EX_DOUBLEBUFFER);
    LVCOLUMNA col;
    memset(&col, 0, sizeof(col));
    col.mask = LVCF_WIDTH;
    col.cx = S(STATS_COLS[0]); SendMessageA(g_stats, LVM_INSERTCOLUMNA, 0, (LPARAM)&col);
    col.cx = S(STATS_COLS[1]); SendMessageA(g_stats, LVM_INSERTCOLUMNA, 1, (LPARAM)&col);
    button("Reset statistics", X + 18, 612, 264, 30, ID_RESET_STATS, BTN_SECONDARY);

    card(PAGE_DIAG, X + 320, 96, 550, 330);
    cardTitle("Activity log", X + 338, 110, 400);
    g_log = add("EDIT", "", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL, X + 338, 146, 514, 266, ID_LOG, WS_EX_CLIENTEDGE);
    SendMessageA(g_log, EM_LIMITTEXT, 0, 0);

    // Proof for the demo: the last thing encrypted or decrypted, as it was on the wire and as plain data
    card(PAGE_DIAG, X + 320, 446, 550, 206);
    cardTitle("Encryption check: raw vs decrypted", X + 338, 460, 500);
    add("EDIT", "Nothing encrypted yet. Choose XOR or Vigenere in Settings on both stations (same key), "
                "then send a message, a recording or a file.",
        ES_MULTILINE | ES_READONLY | WS_VSCROLL, X + 338, 492, 514, 146, ID_CRYPT_VIEW, WS_EX_CLIENTEDGE, g_mono);
}

static void showPage(Page p)
{
    g_page = p;
    for (int pg = 0; pg < PAGE_COUNT; pg++)
        for (int i = 0; i < g_pageCtlCount[pg]; i++) ShowWindow(g_pageCtl[pg][i], pg == p ? SW_SHOW : SW_HIDE);
    for (int id = ID_NAV_MESSAGES; id <= ID_NAV_DIAG; id++) InvalidateRect(item(id), NULL, FALSE);
    if (g_ready) { g_scrollY = 0; layoutWindow(); }   // each page has its own height
    InvalidateRect(g_wnd, NULL, TRUE);
}

// ---------------------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------------------
static const int SECS_VALUE[4] = { 5, 8, 10, 15 };   // Length choices on Audio & files

// The Key box serves two methods: a number (XOR) or a password (Vigenere). Each keeps its own
// text while the user switches the method, so nothing typed is lost.
static char g_keyText[CRYPT_COUNT][CRYPT_MAX_PASSWORD + 8];
static int  g_keyShown = -1;                       // method whose text is in the box now

static bool passwordOk(const char* p)
{
    size_t n = strlen(p);
    if (n < 1 || n > CRYPT_MAX_PASSWORD || p[0] == ' ' || p[n - 1] == ' ') return false;
    for (size_t i = 0; i < n; i++) if ((unsigned char)p[i] < 32 || (unsigned char)p[i] > 126 || p[i] == '#') return false;
    return true;
}

static void showKeyFor(int method)
{
    if (g_keyShown > CRYPT_NONE) GetWindowTextA(item(ID_KEY), g_keyText[g_keyShown], sizeof g_keyText[0]);
    g_keyShown = method;
    SetWindowTextA(item(ID_KEY), method > CRYPT_NONE ? g_keyText[method] : "");
    EnableWindow(item(ID_KEY), method > CRYPT_NONE);
    SendMessageA(item(ID_KEY), EM_LIMITTEXT, method == CRYPT_XOR ? 3 : CRYPT_MAX_PASSWORD, 0);
    SetWindowTextA(item(ID_KEY_HINT),
        method == CRYPT_XOR      ? "1 to 255, same on both. Covers text, recordings, files." :
        method == CRYPT_VIGENERE ? "Password, 1-32 characters, same on both. Covers text, recordings, files." :
                                   "Off: everything is sent as it is.");
}

// Under the Station box: which name this ID belongs to (names.txt), or what a typed name gives
static void fillToList(void);
static void showStationName(void)
{
    char t[40], b[96];
    GetWindowTextA(item(ID_STATION), t, sizeof t);
    if (t[0] >= '0' && t[0] <= '9') {
        snprintf(b, sizeof b, "Number only: others see \"Station %d\"", atoi(t));
    } else if (t[0]) {
        char why[96] = "";
        int id = namesLookup(t, why, sizeof why);
        if (id > 0) snprintf(b, sizeof b, "= station %d. Others see \"%s (%d)\"", id, t, id);
        else snprintf(b, sizeof b, "%s", why);
    } else b[0] = '\0';
    SetWindowTextA(item(ID_STATION_NAME), b);
}

static void loadSettingsIntoForm(void)
{
    if (commsGetStationName()[0]) SetWindowTextA(item(ID_STATION), commsGetStationName());   // shown by name
    else setInt(ID_STATION, commsGetStationId());                                              // number only
    snprintf(g_pickedPort, sizeof g_pickedPort, "%s", commsGetRxPort());
    fillPorts(false);
    char b[32];
    snprintf(b, sizeof b, "%d", commsGetBaudRate());
    selectComboText(ID_BAUD, b);
    setChecked(ID_HEADERS, commsGetHeadersOn());
    setChecked(ID_AUTOPLAY, receiverGetAutoPlay());
    setChecked(ID_CORRECTION, commsGetErrorCorrection());
    setChecked(ID_RELAY, commsGetRelay());
    showStationName();
    snprintf(g_keyText[CRYPT_XOR], sizeof g_keyText[0], "%d", commsGetKey());
    snprintf(g_keyText[CRYPT_VIGENERE], sizeof g_keyText[0], "%s", commsGetPassword());
    SendMessageA(item(ID_ENCRYPT), CB_SETCURSEL, commsGetCryptMethod(), 0);
    g_keyShown = -1;
    showKeyFor(commsGetCryptMethod());
    SendMessageA(item(ID_COMPRESSION), CB_SETCURSEL, commsGetCompression() == CODEC_PCM8 ? 2 : commsGetCompression() == CODEC_RLE ? 1 : 0, 0);
    int secIdx = 2;
    for (int i = 0; i < 4; i++) if (SECS_VALUE[i] == audioGetRecordSeconds()) secIdx = i;
    SendMessageA(item(ID_SECONDS), CB_SETCURSEL, secIdx, 0);
    SendMessageA(item(ID_RATE), CB_SETCURSEL, audioGetSampleRate() == 16000 ? 1 : 0, 0);
    SetWindowTextA(item(ID_WELCOME), g_firstRun ? "Welcome. Set up this PC once, then press Save settings." : "This station");
}

static void saveSettings(void)
{
    char stationText[40], why[96] = "";
    GetWindowTextA(item(ID_STATION), stationText, sizeof stationText);
    bool byName = stationText[0] && !(stationText[0] >= '0' && stationText[0] <= '9');
    int id = byName ? namesLookup(stationText, why, sizeof why) : getInt(ID_STATION, -1);
    if (id < FRAME_MIN_ID || id > FRAME_MAX_ID) {
        SetWindowTextA(item(ID_SAVE_RESULT), byName ? "That name cannot be used." : "Station ID must be 1 to 254.");
        if (byName) toast(C_DANGER, "Not saved: %s.", why);
        else toast(C_DANGER, "Not saved: the station ID must be a number from 1 to 254, or a name.");
        SetFocus(item(ID_STATION));
        return;
    }
    if (byName && (strpbrk(stationText, ";=#") || strlen(stationText) > 20)) {
        toast(C_DANGER, "Not saved: a name is up to 20 characters, without ; = or # (they are used on the wire).");
        SetFocus(item(ID_STATION));
        return;
    }
    int crypt = (int)SendMessageA(item(ID_ENCRYPT), CB_GETCURSEL, 0, 0);
    if (crypt < 0) crypt = CRYPT_NONE;
    showKeyFor(crypt);                             // stores what is typed in the box
    int key = atoi(g_keyText[CRYPT_XOR]);
    if (crypt == CRYPT_XOR && (key < 1 || key > 255)) {
        toast(C_DANGER, "Not saved: the XOR key must be a number from 1 to 255.");
        SetFocus(item(ID_KEY));
        return;
    }
    if (crypt == CRYPT_VIGENERE && !passwordOk(g_keyText[CRYPT_VIGENERE])) {
        toast(C_DANGER, "Not saved: the password must be 1 to 32 characters, no '#', no space at the start or end.");
        SetFocus(item(ID_KEY));
        return;
    }
    char port[16], baud[16];
    if (!pickedPort(port, sizeof port)) {          // the box shows "COM6  -  USB Serial Port (FTDI)"
        toast(C_DANGER, "Not saved: click a COM port in the table first.");
        SetFocus(item(ID_PORT));
        return;
    }
    comboText(ID_BAUD, baud, sizeof(baud));
    if (!receiverPause()) { toast(C_WARN, "The receiver is busy with a recording. Save again when it finishes."); return; }
    commsSetStationId(id);
    commsSetTxPort(port); commsSetRxPort(port);
    commsSetBaudRate(atoi(baud));
    commsSetHeadersOn(checked(ID_HEADERS));
    receiverSetAutoPlay(checked(ID_AUTOPLAY));
    {
        int c = (int)SendMessageA(item(ID_COMPRESSION), CB_GETCURSEL, 0, 0);
        commsSetCompression(c == 2 ? CODEC_PCM8 : c == 1 ? CODEC_RLE : CODEC_NONE);
    }
    commsSetErrorCorrection(checked(ID_CORRECTION));
    commsSetRelay(checked(ID_RELAY));
    commsSetStationName(byName ? stationText : "");   // a name is shown to others; a number keeps it private
    commsSetCryptMethod(crypt);
    if (key >= 1 && key <= 255) commsSetKey(key);
    if (passwordOk(g_keyText[CRYPT_VIGENERE])) commsSetPassword(g_keyText[CRYPT_VIGENERE]);
    bool ok = configSave();
    if (!byName) setInt(ID_STATION, id);
    showStationName();
    fillToList();
    receiverResume();                          // the receiver reopens the port with the new settings
    g_firstRun = false;
    SetWindowTextA(item(ID_WELCOME), "This station");
    SetWindowTextA(item(ID_SAVE_RESULT), ok ? "Saved. Used every time the program starts." : "Could not write cms.cfg.");
    char me[48];
    stationLabel(id, me, sizeof me);
    toast(ok ? C_OK : C_DANGER, ok ? "Settings saved: %s on %s at %s baud." : "Settings applied, but cms.cfg could not be written.",
          me, port, baud);
    char title[80];
    snprintf(title, sizeof title, "Coded Messaging System - %s", me);
    SetWindowTextA(g_wnd, title);
    InvalidateRect(g_wnd, NULL, FALSE);
}

// ---------------------------------------------------------------------------------------
// Inbox
// ---------------------------------------------------------------------------------------
static Message g_rows[512];
static int     g_rowCount = 0;
static unsigned long g_shownVersion = (unsigned long)-1;
static unsigned long g_read[512];              // keys of messages already opened (bold = unread)
static int     g_readCount = 0;
static int     g_lastCount = 0;

static unsigned long keyOf(const Message* m) { return ((unsigned long)m->sender << 16) ^ m->msg_id ^ ((unsigned long)m->received << 3); }
static bool isRead(const Message* m)
{
    unsigned long k = keyOf(m);
    for (int i = 0; i < g_readCount; i++) if (g_read[i] == k) return true;
    return false;
}
static void markRead(const Message* m)
{
    if (isRead(m)) return;
    if (g_readCount == 512) { memmove(g_read, g_read + 256, 256 * sizeof(g_read[0])); g_readCount = 256; }
    g_read[g_readCount++] = keyOf(m);
}
static int unreadCount(void)
{
    int n = 0;
    for (int i = 0; i < g_rowCount; i++) if (!isRead(&g_rows[i])) n++;
    return n;
}

static void showDetail(int row)
{
    if (row < 0 || row >= g_rowCount) {
        SetWindowTextA(item(ID_DETAIL_META), g_rowCount ? "Select a message to read it." : "");
        SetWindowTextA(item(ID_DETAIL_TEXT), "");
        EnableWindow(item(ID_DISMISS), FALSE);
        EnableWindow(item(ID_REPLY), FALSE);
        return;
    }
    const Message* m = &g_rows[row];
    char when[32], meta[220], who[40];
    strftime(when, sizeof when, "%H:%M:%S", localtime(&m->received));
    stationLabel(m->sender, who, sizeof who);
    snprintf(meta, sizeof meta, "From %s to %s   |   %s   |   message %u   |   %s",
             who, m->receiver == 255 ? "everyone" : "this station",
             priorityName(m->priority) + 3, (unsigned)m->msg_id, when);
    SetWindowTextA(item(ID_DETAIL_META), meta);
    SetWindowTextA(item(ID_DETAIL_TEXT), m->text);
    EnableWindow(item(ID_DISMISS), TRUE);
    EnableWindow(item(ID_REPLY), m->sender > 0);
    markRead(m);
    ListView_RedrawItems(g_list, row, row);
    InvalidateRect(item(ID_NAV_MESSAGES), NULL, FALSE);
}

static void fillToList(void);

static void refreshList(bool force)
{
    unsigned long v = queue_version();
    if (!force && v == g_shownVersion) return;
    g_shownVersion = v;

    // keep the selected message selected across a redraw
    int sel = ListView_GetNextItem(g_list, -1, LVNI_SELECTED);
    unsigned long selKey = (sel >= 0 && sel < g_rowCount) ? keyOf(&g_rows[sel]) : 0;

    g_rowCount = queue_snapshot(g_rows, 512, g_sortPriority);
    SendMessageA(g_list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(g_list);
    int newSel = -1;
    for (int i = 0; i < g_rowCount; i++) {
        const Message* m = &g_rows[i];
        char from[40], when[16];
        if (m->sender == 0) snprintf(from, sizeof from, "(no header)");
        else stationLabel(m->sender, from, sizeof from);      // "Devin (80)" if it gave a name
        strftime(when, sizeof when, "%H:%M:%S", localtime(&m->received));
        LVITEMA it;
        memset(&it, 0, sizeof(it));
        it.mask = LVIF_TEXT;
        it.iItem = i;
        it.pszText = from;
        SendMessageA(g_list, LVM_INSERTITEMA, 0, (LPARAM)&it);
        char text[QUEUE_MAX_TEXT + 16];
        snprintf(text, sizeof text, "%s%s", m->receiver == 255 ? "[All]  " : "", m->text);
        const char* cols[] = { priorityName(m->priority), when, text };
        for (int c = 0; c < 3; c++) {
            it.iSubItem = c + 1;
            it.pszText = (char*)cols[c];
            SendMessageA(g_list, LVM_SETITEMTEXTA, i, (LPARAM)&it);
        }
        if (selKey && keyOf(m) == selKey) newSel = i;
    }
    SendMessageA(g_list, WM_SETREDRAW, TRUE, 0);
    bool onPage = g_page == PAGE_MESSAGES;
    ShowWindow(item(ID_EMPTY), (onPage && g_rowCount == 0) ? SW_SHOW : SW_HIDE);   // empty state instead of a blank list
    ShowWindow(g_list, (onPage && g_rowCount > 0) ? SW_SHOW : SW_HIDE);
    if (newSel >= 0) {
        ListView_SetItemState(g_list, newSel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(g_list, newSel, FALSE);
    } else {
        showDetail(-1);
    }
    EnableWindow(item(ID_CLEAR), g_rowCount > 0);

    // a new message arrived: flash the taskbar button if the window is not in front
    if (g_rowCount > g_lastCount && GetForegroundWindow() != g_wnd) {
        FLASHWINFO fw = { sizeof(fw), g_wnd, FLASHW_TRAY | FLASHW_TIMERNOFG, 0, 0 };
        FlashWindowEx(&fw);
    }
    if (g_rowCount > g_lastCount) {               // someone new may have written: offer them in To
        HWND to = item(ID_TO);
        HWND f = GetFocus();
        if (f != to && GetParent(f) != to) fillToList();
    }
    g_lastCount = g_rowCount;
    InvalidateRect(item(ID_NAV_MESSAGES), NULL, FALSE);
}

static void dismissSelected(void)
{
    int sel = ListView_GetNextItem(g_list, -1, LVNI_SELECTED);
    if (sel < 0 || sel >= g_rowCount) return;
    Message m = g_rows[sel];
    if (queue_remove_id(m.sender, m.msg_id) == 0) {
        refreshList(true);
        int next = sel < g_rowCount ? sel : g_rowCount - 1;    // read the next one straight away
        if (next >= 0) ListView_SetItemState(g_list, next, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        toast(C_MUTED, "Dismissed message %u from station %u. %d left.", (unsigned)m.msg_id, (unsigned)m.sender, g_rowCount);
    }
}

// ---------------------------------------------------------------------------------------
// Status: sidebar badge, connection pill, progress, statistics (timer, 4 times a second)
// ---------------------------------------------------------------------------------------
static char g_status[128] = "";
static COLORREF g_statusColor = C_WARN;

static void refreshStats(void)
{
    if (g_page != PAGE_DIAG) return;
    ReceiverStats s;
    receiverGetStats(&s);
    struct { const char* name; unsigned long v; } rows[] = {
        { "Messages kept", s.messages }, { "   of which to everyone", s.broadcasts },
        { "For another station (ignored)", s.notForMe }, { "Receiver ID corrected", s.corrected }, { "Damaged header", s.badHeader },
        { "Damaged text (CRC)", s.badPayload }, { "Cut off half way", s.cutOff },
        { "Recordings / files OK", s.transfersOk }, { "Recordings / files failed", s.transfersBad },
        { "Recordings played with errors", s.transfersDamaged }, { "Relayed to the next station", s.relayed },
    };
    int n = (int)(sizeof(rows) / sizeof(rows[0]));
    if (ListView_GetItemCount(g_stats) != n) {
        ListView_DeleteAllItems(g_stats);
        for (int i = 0; i < n; i++) {
            LVITEMA it;
            memset(&it, 0, sizeof(it));
            it.mask = LVIF_TEXT; it.iItem = i; it.pszText = (char*)rows[i].name;
            SendMessageA(g_stats, LVM_INSERTITEMA, 0, (LPARAM)&it);
        }
    }
    for (int i = 0; i < n; i++) {
        char b[16];
        snprintf(b, sizeof b, "%lu", rows[i].v);
        char old[16] = "";
        ListView_GetItemText(g_stats, i, 1, old, sizeof old);
        if (strcmp(old, b)) ListView_SetItemText(g_stats, i, 1, b);
    }
}

static void refreshProgress(void)
{
    char t[160] = "";
    int pos = 0;
    if (g_busy && (g_job == JOB_SEND_AUDIO || g_job == JOB_SEND_FILE || g_job == JOB_RECORD || g_job == JOB_PLAY || g_job == JOB_PLAY_REC)) {
        double el = (GetTickCount() - g_jobStart) / 1000.0;
        double frac = g_jobSeconds > 0 ? el / g_jobSeconds : 0;
        if (frac > 0.99) frac = 0.99;
        pos = (int)(frac * 1000);
        const char* what = g_job == JOB_RECORD ? "Recording - speak now" : (g_job == JOB_PLAY || g_job == JOB_PLAY_REC) ? "Playing" :
                           g_job == JOB_SEND_AUDIO ? "Sending the recording" : "Sending the file";
        double left = g_jobSeconds - el;
        if (left < 0) left = 0;
        snprintf(t, sizeof t, "%s...  %.0f s of about %.0f s  (%.0f s left)", what, el, g_jobSeconds, left);
    } else if (g_rxActive && g_rxTotal > 0) {
        pos = (int)((double)g_rxDone * 1000 / g_rxTotal);
        snprintf(t, sizeof t, "Receiving a recording or file...  %ld of %ld bytes", (long)g_rxDone, (long)g_rxTotal);
    }
    if ((int)SendMessageA(item(ID_PROGRESS), PBM_GETPOS, 0, 0) != pos) SendMessageA(item(ID_PROGRESS), PBM_SETPOS, pos, 0);
    char old[160];
    GetWindowTextA(item(ID_PROGRESS_TEXT), old, sizeof old);
    if (strcmp(old, t)) SetWindowTextA(item(ID_PROGRESS_TEXT), t);
}

static void refreshAudioInfo(void)
{
    char b[200];
    long n = audioGetRecordedSamples();
    if (n == 0) snprintf(b, sizeof b, "Nothing recorded yet.");
    else snprintf(b, sizeof b, "In memory: %.1f s at %d Hz (%ld bytes).", (double)n / audioGetSampleRate(), audioGetSampleRate(), n * 2);
    char old[200];
    GetWindowTextA(item(ID_AUDIO_INFO), old, sizeof old);
    if (strcmp(old, b)) SetWindowTextA(item(ID_AUDIO_INFO), b);
    long bytes = n * 2;
    bool pcm8 = commsGetCompression() == CODEC_PCM8;
    if (pcm8) bytes = n;                           // PCM8 keeps one byte per sample
    double secs = (bytes + 24) * 10.0 / commsGetBaudRate();
    if (n == 0) snprintf(b, sizeof b, "Record something first.");
    else snprintf(b, sizeof b, "About %.0f s at %d baud, %.0f s at 115200%s.", secs, commsGetBaudRate(),
                  (bytes + 24) * 10.0 / 115200, pcm8 ? " (PCM8)" : "");
    GetWindowTextA(item(ID_SEND_AUDIO_INFO), old, sizeof old);
    if (strcmp(old, b)) SetWindowTextA(item(ID_SEND_AUDIO_INFO), b);
}

// ---------------------------------------------------------------------------------------
// Received pictures: a BMP that arrives opens in its own window, with the size,
// how long it took and the CRC result underneath, so the copy can be checked on the spot.
// ---------------------------------------------------------------------------------------
static void drawText(HDC dc, const char* t, RECT r, HFONT f, COLORREF c, UINT flags);
static HWND    g_picWnd = NULL;
static HBITMAP g_picBmp = NULL;
static int     g_picW = 0, g_picH = 0;
static char    g_picCaption[320];

static LRESULT CALLBACK picProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: InvalidateRect(w, NULL, FALSE); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        RECT c;
        GetClientRect(w, &c);
        FillRect(dc, &c, g_brPage);
        int capH = S(52), pad = S(12);
        RECT area = { pad, pad, c.right - pad, c.bottom - capH - pad / 2 };
        int aw = area.right - area.left, ah = area.bottom - area.top;
        if (g_picBmp && g_picW > 0 && g_picH > 0 && aw > 0 && ah > 0) {
            // as big as fits, same proportions; small pictures are not blown up more than 4x
            double sc = (double)aw / g_picW;
            if ((double)ah / g_picH < sc) sc = (double)ah / g_picH;
            if (sc > 4) sc = 4;
            int dw = (int)(g_picW * sc), dh = (int)(g_picH * sc);
            int dx = area.left + (aw - dw) / 2, dy = area.top + (ah - dh) / 2;
            HDC mem = CreateCompatibleDC(dc);
            HGDIOBJ old = SelectObject(mem, g_picBmp);
            SetStretchBltMode(dc, HALFTONE);
            SetBrushOrgEx(dc, 0, 0, NULL);
            StretchBlt(dc, dx, dy, dw, dh, mem, 0, 0, g_picW, g_picH, SRCCOPY);
            SelectObject(mem, old);
            DeleteDC(mem);
        }
        RECT cap = { pad, c.bottom - capH, c.right - pad, c.bottom - S(4) };
        drawText(dc, g_picCaption, cap, g_font, C_TEXT, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);   // two lines: what, then how
        EndPaint(w, &ps);
        return 0;
    }
    case WM_DESTROY:
        g_picWnd = NULL;
        if (g_picBmp) { DeleteObject(g_picBmp); g_picBmp = NULL; }
        return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

static bool showPicture(const char* path, const char* title, const char* caption)
{
    HBITMAP b = (HBITMAP)LoadImageA(NULL, path, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION);
    if (!b) return false;
    BITMAP bm;
    GetObjectA(b, sizeof bm, &bm);
    if (g_picBmp) DeleteObject(g_picBmp);
    g_picBmp = b;
    g_picW = bm.bmWidth;
    g_picH = bm.bmHeight < 0 ? -bm.bmHeight : bm.bmHeight;
    snprintf(g_picCaption, sizeof g_picCaption, "%s", caption);
    if (!g_picWnd) {
        RECT wa;
        SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0);
        int maxW = (wa.right - wa.left) * 8 / 10, maxH = (wa.bottom - wa.top) * 8 / 10;
        RECT r = { 0, 0, g_picW + S(24), g_picH + S(76) };   // picture at its real size if it fits
        if (r.right < S(560)) r.right = S(560);
        if (r.bottom < S(300)) r.bottom = S(300);
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
        int ww = r.right - r.left, wh = r.bottom - r.top;
        if (ww > maxW) ww = maxW;
        if (wh > maxH) wh = maxH;
        g_picWnd = CreateWindowExA(0, "CmsPicture", title, WS_OVERLAPPEDWINDOW, wa.left + ((wa.right - wa.left) - ww) / 2,
                                   wa.top + ((wa.bottom - wa.top) - wh) / 2, ww, wh, g_wnd, NULL, GetModuleHandleA(NULL), NULL);
    } else {
        SetWindowTextA(g_picWnd, title);
        InvalidateRect(g_picWnd, NULL, FALSE);
    }
    ShowWindow(g_picWnd, SW_SHOWNORMAL);
    SetForegroundWindow(g_picWnd);
    return true;
}

// ---------------------------------------------------------------------------------------
// Phonebook window (the receiver shows the phonebook). Aaron's BST is read with
// phonebook_snapshot(): one row per sender, in order of ID, with the name from names.txt.
// It refreshes itself every second while open, so a new message shows up straight away.
// ---------------------------------------------------------------------------------------
static HWND g_pbWnd = NULL, g_pbList = NULL, g_pbFoot = NULL;
static const int PB_COLS[4] = { 90, 120, 90, 190 };

static void fillPhonebook(void)
{
    if (!g_pbWnd) return;
    static PhonebookEntry e[256];
    int n = phonebook_snapshot(e, 256);
    int sel = ListView_GetNextItem(g_pbList, -1, LVNI_SELECTED);
    SendMessageA(g_pbList, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(g_pbList);
    unsigned long total = 0;
    for (int i = 0; i < n; i++) {
        char id[16], cnt[16], when[40];
        snprintf(id, sizeof id, "%u", (unsigned)e[i].id);
        snprintf(cnt, sizeof cnt, "%lu", (unsigned long)e[i].count);
        total += e[i].count;
        struct tm* t = localtime(&e[i].last);
        if (t) strftime(when, sizeof when, "%Y-%m-%d  %H:%M:%S", t); else snprintf(when, sizeof when, "-");
        char said[24];
        receiverStationName(e[i].id, said, sizeof said);              // the name it announced, if any
        const char* nm = said[0] ? said : e[i].name[0] ? e[i].name : namesFor(e[i].id);
        LVITEMA it;
        memset(&it, 0, sizeof it);
        it.mask = LVIF_TEXT; it.iItem = i; it.pszText = id;
        SendMessageA(g_pbList, LVM_INSERTITEMA, 0, (LPARAM)&it);
        ListView_SetItemText(g_pbList, i, 1, (char*)(nm ? nm : "-"));
        ListView_SetItemText(g_pbList, i, 2, cnt);
        ListView_SetItemText(g_pbList, i, 3, when);
    }
    if (sel >= 0 && sel < n) ListView_SetItemState(g_pbList, sel, LVIS_SELECTED, LVIS_SELECTED);
    SendMessageA(g_pbList, WM_SETREDRAW, TRUE, 0);
    char refused[400], foot[700];
    int bad = namesCollisions(refused, sizeof refused);
    snprintf(foot, sizeof foot, "%d sender(s), %lu message(s) in total. Kept in %s, so it survives a restart.\r\n"
             "Names: %d from %s%s%s", n, total, PHONEBOOK_FILE, namesCount(), NAMES_FILE,
             bad ? ". Refused (collision): " : ", no collisions.", bad ? refused : "");
    SetWindowTextA(g_pbFoot, foot);
}

static void layoutPhonebook(void)
{
    RECT c;
    GetClientRect(g_pbWnd, &c);
    int pad = S(12), foot = S(48);
    MoveWindow(g_pbList, pad, pad, c.right - 2 * pad, c.bottom - foot - 2 * pad, TRUE);
    MoveWindow(g_pbFoot, pad, c.bottom - foot - pad / 2, c.right - 2 * pad, foot, TRUE);
}

static LRESULT CALLBACK pbProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_SIZE:  if (g_pbList) layoutPhonebook(); return 0;
    case WM_TIMER: fillPhonebook(); return 0;
    case WM_CTLCOLORSTATIC: SetBkColor((HDC)wp, C_PAGE); SetTextColor((HDC)wp, C_TEXT); return (LRESULT)g_brPage;
    case WM_ERASEBKGND: { RECT c; GetClientRect(w, &c); FillRect((HDC)wp, &c, g_brPage); return 1; }
    case WM_DESTROY: KillTimer(w, 1); g_pbWnd = g_pbList = g_pbFoot = NULL; return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

static void showPhonebook(void)
{
    if (!g_pbWnd) {
        RECT r = { 0, 0, S(540), S(400) };
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
        RECT wa;
        SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0);
        int ww = r.right - r.left, wh = r.bottom - r.top;
        char title[64];
        snprintf(title, sizeof title, "Phonebook - station %d", commsGetStationId());
        g_pbWnd = CreateWindowExA(0, "CmsPhonebook", title, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                  wa.left + ((wa.right - wa.left) - ww) / 2, wa.top + ((wa.bottom - wa.top) - wh) / 2,
                                  ww, wh, g_wnd, NULL, GetModuleHandleA(NULL), NULL);
        g_pbList = CreateWindowExA(WS_EX_CLIENTEDGE, WC_LISTVIEWA, "", WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL |
                                   LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 0, 0, 10, 10, g_pbWnd, NULL, GetModuleHandleA(NULL), NULL);
        ListView_SetExtendedListViewStyle(g_pbList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);
        SendMessageA(g_pbList, WM_SETFONT, (WPARAM)g_font, TRUE);
        const char* heads[] = { "Sender ID", "Name", "Messages", "Last message" };
        for (int i = 0; i < 4; i++) {
            LVCOLUMNA col;
            memset(&col, 0, sizeof col);
            col.mask = LVCF_TEXT | LVCF_WIDTH;
            col.pszText = (char*)heads[i];
            col.cx = S(PB_COLS[i]);
            SendMessageA(g_pbList, LVM_INSERTCOLUMNA, i, (LPARAM)&col);
        }
        g_pbFoot = CreateWindowExA(0, "STATIC", "", WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, 0, 0, 10, 10, g_pbWnd,
                                   NULL, GetModuleHandleA(NULL), NULL);
        SendMessageA(g_pbFoot, WM_SETFONT, (WPARAM)g_small, TRUE);
        layoutPhonebook();
        SetTimer(g_pbWnd, 1, 1000, NULL);
    }
    fillPhonebook();
    ShowWindow(g_pbWnd, SW_SHOWNORMAL);
    SetForegroundWindow(g_pbWnd);
}

static bool endsWithNoCase(const char* s, const char* end)
{
    size_t a = strlen(s), b = strlen(end);
    return a >= b && _stricmp(s + a - b, end) == 0;
}

static void groupDigits(unsigned long v, char* out, int cap)   // 156743 -> "156,743"
{
    char raw[24];
    snprintf(raw, sizeof raw, "%lu", v);
    int len = (int)strlen(raw), o = 0;
    for (int i = 0; i < len && o < cap - 2; i++) {
        if (i > 0 && (len - i) % 3 == 0) out[o++] = ',';
        out[o++] = raw[i];
    }
    out[o] = '\0';
}

// A file or recording for this station has arrived (transfer.cpp records it)
static void onTransferArrived(const TransferInfo* t)
{
    char fromLb[40];
    stationLabel(t->from, fromLb, sizeof fromLb);   // "Ahmad (41)" or "Station 41"
    if (t->result == TRANSFER_FAILED) {
        toast(C_DANGER, "A recording or file from %s arrived damaged (CRC FAIL) and was dropped.", fromLb);
        return;
    }
    if (t->result == TRANSFER_AUDIO && t->damaged) {
        toast(C_WARN, t->damaged == TRANSFER_DAMAGED_CRC
              ? "Recording from %s failed the CRC (noisy line) - played anyway; bad bytes are short clicks."
              : "Recording from %s was cut off - played what arrived, the end is silence.", fromLb);
        return;
    }
    if (t->result != TRANSFER_FILE) return;          // recordings: the Received recordings list says it
    char bytes[24], extra[80] = "";
    groupDigits(t->plainBytes, bytes, sizeof bytes);
    if (t->compression || t->crypt)
        snprintf(extra, sizeof extra, ", %s%s%s", t->compression ? codecName(t->compression) : "",
                 t->compression && t->crypt ? " + " : "", t->crypt ? cryptName(t->crypt) : "");
    char took[32];
    if (t->seconds >= 0.1) snprintf(took, sizeof took, "in %.1f s", t->seconds);
    else snprintf(took, sizeof took, "instantly (virtual port)");
    if (endsWithNoCase(t->name, ".bmp")) {
        char title[120], cap[320];
        snprintf(title, sizeof title, "Received picture - %s", t->name);
        BITMAP bm = { 0 };
        HBITMAP probe = (HBITMAP)LoadImageA(NULL, t->path, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION);
        if (probe) { GetObjectA(probe, sizeof bm, &bm); DeleteObject(probe); }
        snprintf(cap, sizeof cap, "%s from %s, %ld x %ld pixels\n%s bytes %s%s.  CRC-32 PASS: a perfect copy.",
                 t->name, fromLb, (long)bm.bmWidth, (long)(bm.bmHeight < 0 ? -bm.bmHeight : bm.bmHeight), bytes, took, extra);
        if (showPicture(t->path, title, cap)) {
            toast(C_OK, "Picture %s from %s: %s bytes %s, CRC PASS. Shown in its own window.", t->name, fromLb, bytes, took);
            return;
        }
        toast(C_WARN, "%s arrived (CRC PASS) but Windows could not open it as a BMP picture.", t->name);
        return;
    }
    toast(C_OK, "File %s from %s: %s bytes %s%s, CRC PASS. Saved in C:\\myfiles\\received.", t->name, fromLb, bytes, took, extra);
}

// Encryption check card (Diagnostics): the last data encrypted or decrypted, both ways round
static void showCryptSample(const CryptSample* c)
{
    const int SHOW = 16;                              // fits the box on one line: 16 x "XX "
    int n = c->n < SHOW ? c->n : SHOW;
    char wireHex[SHOW * 3 + 1], wireTxt[SHOW + 1], plainHex[SHOW * 3 + 1], plainTxt[SHOW + 1];
    cryptHex(c->wire, n, wireHex, sizeof wireHex);
    cryptPrintable(c->wire, n, wireTxt, sizeof wireTxt);
    cryptHex(c->plain, n, plainHex, sizeof plainHex);
    cryptPrintable(c->plain, n, plainTxt, sizeof plainTxt);
    const char* more = c->total > (unsigned long)n ? " ..." : "";
    char who[32];
    if (c->station == 255) snprintf(who, sizeof who, "everyone");
    else snprintf(who, sizeof who, "station %d", c->station);
    char b[900];
    snprintf(b, sizeof b,
             "%s %s: %s, %s, %lu bytes\r\n"
             "\r\n"
             "On the wire (encrypted):\r\n"
             "  %s%s\r\n"
             "  %s\r\n"
             "\r\n"
             "%s:\r\n"
             "  %s%s\r\n"
             "  %s",
             c->sent ? "Sent to" : "Received from", who, c->what, cryptName(c->method), c->total,
             wireHex, more, wireTxt,
             c->sent ? "Before encrypting (what was typed or recorded)" : "After decrypting with this station's key",
             plainHex, more, plainTxt);
    SetWindowTextA(item(ID_CRYPT_VIEW), b);
}

static void refreshStatus(void)
{
    static unsigned long clashesShown = 0;
    if (receiverIdClashes() != clashesShown) {
        clashesShown = receiverIdClashes();
        toast(C_DANGER, "Another station uses this station's ID %d. Pick a different name or number in Settings.", commsGetStationId());
    }
    char st[128];
    receiverStatusText(st, sizeof st);
    COLORREF c = strstr(st, "listening") ? C_OK : strstr(st, "receiving") ? C_PRIMARY : C_WARN;
    const char* shortText = strstr(st, "ON - ") ? st + 5 : st;
    char unplugged[64];
    if (strstr(st, "waiting")) {                 // say why: unplugged is the usual reason
        int i = portFind(g_ports, g_portCount, commsGetRxPort());
        if (i < 0 || !g_ports[i].present) {
            snprintf(unplugged, sizeof unplugged, "%s is not plugged in", commsGetRxPort());
            shortText = unplugged;
            c = C_DANGER;
        }
    }
    if (strcmp(shortText, g_status) || c != g_statusColor) {
        snprintf(g_status, sizeof g_status, "%s", shortText);
        g_statusColor = c;
        RECT r;
        GetClientRect(g_wnd, &r);
        r.top = r.bottom - S(140); r.right = S(g_sideW);
        InvalidateRect(g_wnd, &r, TRUE);
        updatePortStatus();                      // the Settings line follows the receiver
        updatePortRowTexts();
    }
    refreshList(false);
    {   // a recording arrived (or was deleted): refill the list
        static long seen = -1;
        long v = recordingsVersion();
        if (v != seen) {
            int before = g_recCount;
            bool first = seen < 0;
            seen = v;
            fillRecordings();
            if (!first && g_recCount > before)
                toast(C_OK, "Recording received and kept: Audio & files > Received recordings plays it again any time.");
        }
    }
    {   // a file or recording for this station arrived: say so, open BMP pictures
        static long seenTx = -1;
        TransferInfo ti;
        transferLastReceived(&ti);
        if (seenTx < 0) seenTx = ti.seq;
        else if (ti.seq != seenTx) { seenTx = ti.seq; onTransferArrived(&ti); }
    }
    {   // something was encrypted or decrypted: show it in Diagnostics > Encryption check
        static long seenCrypt = 0;
        CryptSample cs;
        if (cryptLastSample(&cs) && cs.seq != seenCrypt) { seenCrypt = cs.seq; showCryptSample(&cs); }
    }
    refreshProgress();
    refreshAudioInfo();
    refreshStats();
    if (g_toastTime && GetTickCount() - g_toastTime > 8000 && g_toastColor != C_MUTED) {   // fade old results to grey
        g_toastColor = C_MUTED;
        InvalidateRect(item(ID_TOAST), NULL, TRUE);
    }
}

// ---------------------------------------------------------------------------------------
// Drawing: sidebar, page header, cards, owner-drawn buttons, coloured list rows
// ---------------------------------------------------------------------------------------
static void fillRound(HDC dc, RECT r, COLORREF fill, COLORREF border, int radius)
{
    HBRUSH b = CreateSolidBrush(fill);
    HPEN p = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, S(radius), S(radius));
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(b); DeleteObject(p);
}

static void drawText(HDC dc, const char* t, RECT r, HFONT f, COLORREF c, UINT flags)
{
    HGDIOBJ of = SelectObject(dc, f);
    SetTextColor(dc, c);
    SetBkMode(dc, TRANSPARENT);
    DrawTextA(dc, t, -1, &r, flags | DT_NOPREFIX);
    SelectObject(dc, of);
}

static void paint(HDC dc)
{
    RECT client;
    GetClientRect(g_wnd, &client);
    RECT side = { 0, 0, S(g_sideW), client.bottom };
    RECT main = { S(g_sideW), 0, client.right, client.bottom };
    FillRect(dc, &main, g_brPage);
    HBRUSH sb = CreateSolidBrush(C_SIDEBAR);
    FillRect(dc, &side, sb);
    DeleteObject(sb);

    // brand
    RECT r = { S(20), S(20), S(g_sideW - 10), S(46) };
    drawText(dc, "CMS", r, g_brand, RGB(255, 255, 255), DT_LEFT | DT_SINGLELINE);
    char sub[48];
    if (commsGetStationName()[0]) snprintf(sub, sizeof sub, "%s - station %d", commsGetStationName(), commsGetStationId());
    else snprintf(sub, sizeof sub, "Station %d", commsGetStationId());
    r = { S(20), S(48), S(g_sideW - 10), S(68) };
    drawText(dc, sub, r, g_font, C_SIDE_DIM, DT_LEFT | DT_SINGLELINE);

    // connection status at the bottom of the sidebar (follows the bottom edge when resized)
    int y = client.bottom - S(124);
    r = { S(20), y, S(g_sideW - 10), y + S(20) };
    drawText(dc, "CONNECTION", r, g_small, C_SIDE_DIM, DT_LEFT | DT_SINGLELINE);
    HBRUSH dot = CreateSolidBrush(g_statusColor);
    HPEN np = CreatePen(PS_SOLID, 1, g_statusColor);
    HGDIOBJ ob = SelectObject(dc, dot), op = SelectObject(dc, np);
    Ellipse(dc, S(20), y + S(30), S(30), y + S(40));
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(dot); DeleteObject(np);
    r = { S(38), y + S(24), S(g_sideW - 8), y + S(64) };
    drawText(dc, g_status, r, g_font, RGB(255, 255, 255), DT_LEFT | DT_WORDBREAK);
    char line[64];
    snprintf(line, sizeof line, "%d baud  |  headers %s", commsGetBaudRate(), commsGetHeadersOn() ? "on" : "off");
    r = { S(20), y + S(70), S(g_sideW - 8), y + S(110) };
    drawText(dc, line, r, g_small, C_SIDE_DIM, DT_LEFT | DT_WORDBREAK);   // two lines in the thin sidebar

    // page header
    int right = client.right - S(16);
    r = { MX(SIDEBAR_W + 24), S(22) - g_scrollY, right, S(54) - g_scrollY };
    drawText(dc, PAGE_TITLE[g_page], r, g_title, C_TEXT, DT_LEFT | DT_SINGLELINE);
    r = { MX(SIDEBAR_W + 24), S(56) - g_scrollY, right, S(80) - g_scrollY };
    drawText(dc, PAGE_SUB[g_page], r, g_font, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

    for (int i = 0; i < g_cardCount[g_page]; i++) {
        const RECT& d = g_cards[g_page][i];
        int dx = g_narrow ? g_cardDx[g_page][i] : 0, dy = g_narrow ? g_cardDy[g_page][i] : 0;
        RECT cr = { MX(d.left + dx), S(d.top + dy) - g_scrollY, MX(d.right + dx), S(d.bottom + dy) - g_scrollY };
        fillRound(dc, cr, C_CARD, C_BORDER, 12);
    }
}

static void drawButton(const DRAWITEMSTRUCT* d)
{
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    int look = (int)GetWindowLongPtrA(d->hwndItem, GWLP_USERDATA);
    bool down = (d->itemState & ODS_SELECTED) != 0;
    bool off  = (d->itemState & ODS_DISABLED) != 0;
    bool hot  = d->hwndItem == g_hot && !off;
    bool focus = (d->itemState & ODS_FOCUS) != 0 && !(d->itemState & ODS_NOFOCUSRECT);
    char label[64];
    GetWindowTextA(d->hwndItem, label, sizeof label);

    if (look == BTN_NAV) {
        int page = d->CtlID - ID_NAV_MESSAGES;
        bool active = page == (int)g_page;
        HBRUSH bg = CreateSolidBrush(active || hot ? C_SIDE_HOT : C_SIDEBAR);
        FillRect(dc, &r, bg);
        DeleteObject(bg);
        if (active) {
            RECT bar = { r.left, r.top + S(6), r.left + S(4), r.bottom - S(6) };
            HBRUSH a = CreateSolidBrush(RGB(59, 130, 246));
            FillRect(dc, &bar, a);
            DeleteObject(a);
        }
        RECT t = { r.left + S(24), r.top, r.right - S(8), r.bottom };
        drawText(dc, label, t, active ? g_semi : g_font, active ? RGB(255, 255, 255) : C_SIDE_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        if (page == PAGE_MESSAGES) {                // unread badge
            int unread = unreadCount();
            if (unread > 0) {
                char n[8];
                snprintf(n, sizeof n, "%d", unread);
                RECT pill = { r.right - S(46), r.top + S(10), r.right - S(14), r.bottom - S(10) };
                fillRound(dc, pill, C_PRIMARY, C_PRIMARY, 16);
                drawText(dc, n, pill, g_small, RGB(255, 255, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        }
        return;
    }

    // page buttons sit on white cards
    HBRUSH bgc = CreateSolidBrush(C_CARD);
    FillRect(dc, &r, bgc);
    DeleteObject(bgc);
    COLORREF fill, border, ink;
    if (look == BTN_PRIMARY)      { fill = down || hot ? C_PRIMARY_H : C_PRIMARY; border = fill; ink = RGB(255, 255, 255); }
    else if (look == BTN_DANGER)  { fill = hot ? RGB(254, 242, 242) : C_CARD; border = RGB(252, 165, 165); ink = C_DANGER; }
    else if (look == BTN_TOGGLE) {
        bool on = (d->CtlID == ID_SORT_PRIORITY) == g_sortPriority;
        fill = on ? RGB(219, 234, 254) : (hot ? RGB(248, 250, 252) : C_CARD);
        border = on ? RGB(147, 197, 253) : C_BORDER; ink = on ? C_PRIMARY_H : C_MUTED;
    }
    else                          { fill = down || hot ? RGB(241, 245, 249) : C_CARD; border = RGB(203, 213, 225); ink = C_TEXT; }
    if (off) { fill = RGB(241, 245, 249); border = C_BORDER; ink = RGB(148, 163, 184); }
    RECT b = r;
    if (down) OffsetRect(&b, 0, 1);
    fillRound(dc, b, fill, border, 10);
    drawText(dc, label, b, look == BTN_PRIMARY ? g_semi : g_font, ink, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (focus) {                                    // keyboard focus ring
        RECT fr = r;
        InflateRect(&fr, -S(3), -S(3));
        DrawFocusRect(dc, &fr);
    }
}

// Hover tracking and the hand cursor for owner-drawn buttons
static LRESULT CALLBACK buttonProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
{
    switch (msg) {
    case WM_MOUSEMOVE:
        if (g_hot != h) {
            HWND old = g_hot;
            g_hot = h;
            if (old) InvalidateRect(old, NULL, FALSE);
            InvalidateRect(h, NULL, FALSE);
            TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, h, 0 };
            TrackMouseEvent(&t);
        }
        break;
    case WM_MOUSELEAVE:
        if (g_hot == h) { g_hot = NULL; InvalidateRect(h, NULL, FALSE); }
        break;
    case WM_SETCURSOR:
        if (IsWindowEnabled(h)) { SetCursor(LoadCursor(NULL, IDC_HAND)); return TRUE; }
        break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

// Ctrl+Enter in the message box sends; Delete in the inbox dismisses
static LRESULT CALLBACK keyProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR)
{
    if (msg == WM_KEYDOWN) {
        if (id == ID_TEXT && wp == VK_RETURN && (GetKeyState(VK_CONTROL) & 0x8000)) {
            PostMessageA(g_wnd, WM_COMMAND, MAKEWPARAM(ID_SEND, BN_CLICKED), 0);
            return 0;
        }
        if (id == ID_LIST && wp == VK_DELETE) { dismissSelected(); return 0; }
    }
    if (msg == WM_CHAR && id == ID_TEXT && wp == '\n') return 0;    // Ctrl+Enter's own character
    return DefSubclassProc(h, msg, wp, lp);
}

static LRESULT listCustomDraw(NMLVCUSTOMDRAW* cd, HWND list)
{
    switch (cd->nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT:
        if (list == g_list) {
            int i = (int)cd->nmcd.dwItemSpec;
            if (i < g_rowCount) {
                bool unread = !isRead(&g_rows[i]);
                cd->clrTextBk = g_rows[i].priority >= 7 ? C_URGENT_BG : unread ? C_UNREAD_BG : C_CARD;
                SelectObject(cd->nmcd.hdc, unread ? g_semi : g_font);   // unread = bold
            }
        }
        return CDRF_NOTIFYSUBITEMDRAW | CDRF_NEWFONT;
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM:
        if (list == g_list && cd->iSubItem == 1) {
            int i = (int)cd->nmcd.dwItemSpec;
            int p = i < g_rowCount ? g_rows[i].priority : 0;
            cd->clrText = p >= 7 ? C_DANGER : p >= 5 ? C_WARN : C_MUTED;   // the word says it too, not colour alone
        } else {
            cd->clrText = C_TEXT;
        }
        return CDRF_DODEFAULT;
    }
    return CDRF_DODEFAULT;
}

// ---------------------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------------------
// Reads a To box: "Everyone (255)", "Station 2 (heard)" or a typed number
static int targetFrom(int id)
{
    char t[64];
    GetWindowTextA(item(id), t, sizeof t);
    if (_strnicmp(t, "every", 5) == 0 || _strnicmp(t, "all", 3) == 0) return FRAME_BROADCAST;
    bool hasDigit = false;
    for (const char* q = t; *q; q++) if (*q >= '0' && *q <= '9') hasDigit = true;
    if (!hasDigit && t[0]) {                           // a name (names instead of numbers): hash it, refuse collisions
        char why[96] = "";
        int byName = namesLookup(t, why, sizeof why);
        if (byName < 0) { toast(C_DANGER, "Cannot send to that name: %s.", why); SetFocus(item(id)); }
        return byName;
    }
    const char* p = t;
    while (*p && (*p < '0' || *p > '9')) p++;          // skip "Station "
    int to = *p ? atoi(p) : -1;
    if (to == FRAME_BROADCAST) return to;
    if (to < FRAME_MIN_ID || to > FRAME_MAX_ID) {
        toast(C_DANGER, "Choose who to send to: Everyone, or a station number from 1 to 254.");
        SetFocus(item(id));
        return -1;
    }
    return to;
}
static int targetStation(void) { return targetFrom(ID_TO); }

static void onSend(void)
{
    int to = targetStation();
    if (to < 0) return;
    GetWindowTextA(item(ID_TEXT), g_jobText, sizeof(g_jobText));
    for (char* p = g_jobText; *p; p++) if (*p == '\r' || *p == '\n') *p = ' ';   // one line per message
    if (g_jobText[0] == '\0') { toast(C_DANGER, "Type a message first."); focusText(); return; }
    g_jobTo = to;
    g_jobPriority = (int)SendMessageA(item(ID_PRIORITY), CB_GETCURSEL, 0, 0);
    if (g_jobPriority < 0) g_jobPriority = 3;
    startJob(JOB_SEND_TEXT, 0, "Sending...");
    SetWindowTextA(item(ID_TEXT), "");
    SetWindowTextA(item(ID_COUNT), "0 / 140");
    focusText();
}

// To lists (message, recording, file): Everyone, then the stations heard from, then 1-5 for convenience
static void fillToCombo(int id)
{
    HWND c = item(id);
    HWND f = GetFocus();
    if (f == c || GetParent(f) == c) return;      // being typed in: leave it alone
    char cur[64];
    GetWindowTextA(c, cur, sizeof cur);
    SendMessageA(c, CB_RESETCONTENT, 0, 0);
    SendMessageA(c, CB_ADDSTRING, 0, (LPARAM)"Everyone (255)");
    int ids[64]; long long when[64];
    int n = receiverGetStations(ids, when, 64);
    bool listed[256] = { false };
    for (int i = 0; i < n; i++) {
        if (ids[i] == commsGetStationId()) continue;
        char b[48], nm[24];
        receiverStationName(ids[i], nm, sizeof nm);                     // the name it announced
        if (!nm[0] && namesFor(ids[i])) snprintf(nm, sizeof nm, "%s", namesFor(ids[i]));
        if (nm[0]) snprintf(b, sizeof b, "%s (%d, heard)", nm, ids[i]);
        else snprintf(b, sizeof b, "Station %d (heard)", ids[i]);
        SendMessageA(c, CB_ADDSTRING, 0, (LPARAM)b);
        listed[ids[i]] = true;
    }
    for (int id = 1; id <= 5; id++) {
        if (listed[id] || id == commsGetStationId()) continue;
        char b[32];
        snprintf(b, sizeof b, "Station %d", id);
        SendMessageA(c, CB_ADDSTRING, 0, (LPARAM)b);
        listed[id] = true;
    }
    for (int i = 0; i < namesCount(); i++) {          // then names.txt: "Devin (80)" (names instead of numbers)
        int nid;
        const char* nm = namesGet(i, &nid);
        if (listed[nid] || nid == commsGetStationId()) continue;
        char b[48];
        snprintf(b, sizeof b, "%s (%d)", nm, nid);
        SendMessageA(c, CB_ADDSTRING, 0, (LPARAM)b);
        listed[nid] = true;
    }
    SetWindowTextA(c, cur);
}
static void fillToList(void) { fillToCombo(ID_TO); fillToCombo(ID_AUDIO_TO); fillToCombo(ID_FILE_TO); }

// The station number in a To entry: "Devin (80, heard)" -> 80, "Station 2 (heard)" -> 2
static int idOfEntry(const char* b)
{
    if (strncmp(b, "Station ", 8) == 0) return atoi(b + 8);
    const char* p = strchr(b, '(');
    return p ? atoi(p + 1) : -1;
}

// Put "Everyone (255)", "Devin (80)" or "Station N" in To, then go to the message box.
static void pickTo(int id)
{
    HWND c = item(ID_TO);
    char want[48];
    if (id == FRAME_BROADCAST) snprintf(want, sizeof want, "Everyone (255)");
    else stationLabel(id, want, sizeof want);
    int n = (int)SendMessageA(c, CB_GETCOUNT, 0, 0), idx = -1;
    for (int i = 0; i < n && idx < 0; i++) {                 // match on the number, whatever the name
        char b[64];
        SendMessageA(c, CB_GETLBTEXT, i, (LPARAM)b);
        if (idOfEntry(b) == id) idx = i;
    }
    if (idx >= 0) SendMessageA(c, CB_SETCURSEL, idx, 0);
    else SetWindowTextA(c, want);
    focusText();
}

// After "Who's online?": a menu under the button with "Message everyone" and every station that
// answered, so one click sets To. Nobody answered: offer "Message everyone anyway".
static void whoMenu(void)
{
    if (g_page != PAGE_MESSAGES) return;
    enum { CMD_ALL = 1, CMD_STATION = 1000 };
    HMENU m = CreatePopupMenu();
    char b[64];
    if (g_onlineCount > 0) {
        snprintf(b, sizeof b, "Message everyone  (%d online)", g_onlineCount);
        AppendMenuA(m, MF_STRING, CMD_ALL, b);
        AppendMenuA(m, MF_SEPARATOR, 0, NULL);
        for (int i = 0; i < g_onlineCount; i++) {
            char who[40];
            stationLabel(g_online[i], who, sizeof who);             // "Devin (80)" or "Station 80"
            snprintf(b, sizeof b, "Message %s", who);
            AppendMenuA(m, MF_STRING, CMD_STATION + g_online[i], b);
        }
    } else {
        AppendMenuA(m, MF_STRING | MF_GRAYED, 0, "Nobody answered");
        AppendMenuA(m, MF_STRING, CMD_ALL, "Message everyone anyway");
    }
    RECT r;
    GetWindowRect(item(ID_WHO), &r);
    SetForegroundWindow(g_wnd);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON, r.right, r.bottom + 2, 0, g_wnd, NULL);
    DestroyMenu(m);
    if (cmd == CMD_ALL) { pickTo(FRAME_BROADCAST); toast(C_PRIMARY, "To: everyone. Type the message and press Send."); }
    else if (cmd >= CMD_STATION) {
        char who[40];
        stationLabel(cmd - CMD_STATION, who, sizeof who);
        pickTo(cmd - CMD_STATION);
        toast(C_PRIMARY, "To: %s. Type the message and press Send.", who);
    }
}

static double sendSeconds(unsigned long bytes) { return (bytes + 20) * 10.0 / commsGetBaudRate() + 0.5; }

static void onCommand(int id, int code)
{
    switch (id) {
    case ID_NAV_MESSAGES: case ID_NAV_AUDIO: case ID_NAV_SETTINGS: case ID_NAV_DIAG:
        showPage((Page)(id - ID_NAV_MESSAGES));
        refreshList(true);
        refreshStats();
        break;
    case ID_SORT_ARRIVAL:
    case ID_SORT_PRIORITY:
        g_sortPriority = id == ID_SORT_PRIORITY;
        InvalidateRect(item(ID_SORT_ARRIVAL), NULL, FALSE);
        InvalidateRect(item(ID_SORT_PRIORITY), NULL, FALSE);
        refreshList(true);
        break;
    case ID_SEND:         onSend(); break;
    case ID_WHO:          startJob(JOB_PING, 0, "Asking everyone \"who is online?\"..."); break;
    case ID_REPLY: {
        int sel = ListView_GetNextItem(g_list, -1, LVNI_SELECTED);
        if (sel < 0 || sel >= g_rowCount || g_rows[sel].sender == 0) break;
        char b[48];
        stationLabel(g_rows[sel].sender, b, sizeof b);
        SetWindowTextA(item(ID_TO), b);
        focusText();
        toast(C_MUTED, "Replying to %s: type your message and press Send.", b);
        break;
    }
    case ID_DISMISS:      dismissSelected(); break;
    case ID_CLEAR:
        if (MessageBoxA(g_wnd, "Delete every message in the inbox?\n\nThis cannot be undone.", "Clear all",
                        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES) {
            queue_clear();
            refreshList(true);
            toast(C_MUTED, "Inbox cleared.");
        }
        break;
    case ID_TEXT:
        if (code == EN_CHANGE) {
            char b[32];
            int n = GetWindowTextLengthA(item(ID_TEXT));
            snprintf(b, sizeof b, "%d / 140", n);
            SetWindowTextA(item(ID_COUNT), b);
        }
        break;
    case ID_RECORD: {
        int si = (int)SendMessageA(item(ID_SECONDS), CB_GETCURSEL, 0, 0);
        int s = SECS_VALUE[si >= 0 && si < 4 ? si : 2];
        int rate = SendMessageA(item(ID_RATE), CB_GETCURSEL, 0, 0) == 1 ? 16000 : 8000;
        audioSetRecordSeconds(s);
        audioSetSampleRate(rate);
        startJob(JOB_RECORD, s, "Recording - speak now.");
        break;
    }
    case ID_PLAY: {
        long n = audioGetRecordedSamples();
        if (n == 0) { toast(C_DANGER, "Nothing to play yet: record first."); break; }
        startJob(JOB_PLAY, (double)n / audioGetSampleRate(), "Playing...");
        break;
    }
    case ID_REC_PLAY: playPickedRecording(); break;
    case ID_REC_DELETE: {
        int i = pickedRecording();
        if (i < 0) { toast(C_DANGER, "Click a recording in the list first."); break; }
        char q[160];
        snprintf(q, sizeof q, "Delete the recording from %s?\n\nThe file is removed from %s.", g_recs[i].when, RECORDINGS_FOLDER);
        if (MessageBoxA(g_wnd, q, "Coded Messaging System", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) break;
        bool ok = recordingsDelete(g_recs[i].path);
        fillRecordings();
        toast(ok ? C_OK : C_DANGER, ok ? "Recording deleted." : "Could not delete it (is it open in another program?).");
        break;
    }
    case ID_REC_FOLDER:
        CreateDirectoryA("C:\\myfiles", NULL);
        CreateDirectoryA("C:\\myfiles\\received", NULL);
        CreateDirectoryA(RECORDINGS_FOLDER, NULL);
        ShellExecuteA(g_wnd, "open", RECORDINGS_FOLDER, NULL, NULL, SW_SHOWNORMAL);
        break;
    case ID_SEND_AUDIO: {
        long n = audioGetRecordedSamples();
        if (n == 0) { toast(C_DANGER, "Record a message first (step 1)."); break; }
        int to = targetFrom(ID_AUDIO_TO);
        if (to < 0) break;
        g_jobTo = to;
        char w[64];
        snprintf(w, sizeof w, "Sending the recording to %s...", who(to));
        startJob(JOB_SEND_AUDIO, sendSeconds((unsigned long)n * (commsGetCompression() == CODEC_PCM8 ? 1 : 2)), w);
        break;
    }
    case ID_PICK_FILE: {
        char path[MAX_PATH] = "";
        OPENFILENAMEA ofn;
        memset(&ofn, 0, sizeof(ofn));
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = g_wnd;
        ofn.lpstrFilter = "All files\0*.*\0Pictures (*.bmp)\0*.bmp\0";
        ofn.lpstrFile = path;
        ofn.nMaxFile = sizeof(path);
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameA(&ofn)) {
            snprintf(g_pickedFile, sizeof g_pickedFile, "%s", path);
            WIN32_FILE_ATTRIBUTE_DATA a;
            char label[MAX_PATH + 40];
            const char* name = strrchr(path, '\\') ? strrchr(path, '\\') + 1 : path;
            if (GetFileAttributesExA(path, GetFileExInfoStandard, &a))
                snprintf(label, sizeof label, "%s  (%lu bytes, about %.0f s at %d baud)", name, a.nFileSizeLow,
                         sendSeconds(a.nFileSizeLow), commsGetBaudRate());
            else snprintf(label, sizeof label, "%s", name);
            SetWindowTextA(item(ID_FILE_NAME), label);
        }
        break;
    }
    case ID_SEND_FILE:
    case ID_TEST_FILE: {
        if (id == ID_TEST_FILE) {
            char exe[MAX_PATH];
            GetModuleFileNameA(NULL, exe, sizeof exe);
            char* slash = strrchr(exe, '\\');
            if (slash) slash[1] = '\0';
            snprintf(g_jobPath, sizeof g_jobPath, "%stest_all_bytes.bin", exe);
            if (GetFileAttributesA(g_jobPath) == INVALID_FILE_ATTRIBUTES) {
                toast(C_DANGER, "test_all_bytes.bin is not next to cms_gui.exe."); break;
            }
        } else {
            if (!g_pickedFile[0]) { toast(C_DANGER, "Choose a file first."); break; }
            snprintf(g_jobPath, sizeof g_jobPath, "%s", g_pickedFile);
        }
        int to = id == ID_TEST_FILE ? FRAME_BROADCAST : targetFrom(ID_FILE_TO);
        if (to < 0) break;
        g_jobTo = to;
        WIN32_FILE_ATTRIBUTE_DATA a;
        unsigned long size = GetFileAttributesExA(g_jobPath, GetFileExInfoStandard, &a) ? a.nFileSizeLow : 0;
        char w[64];
        snprintf(w, sizeof w, "Sending the file to %s...", who(to));
        startJob(JOB_SEND_FILE, sendSeconds(size), w);
        break;
    }
    case ID_FORTUNES: {
        int to = targetStation();
        if (to >= 0) { g_jobTo = to; startJob(JOB_FORTUNES, 0, "Sending 5 fortune messages..."); }
        break;
    }
    case ID_DAMAGE_ID:
    case ID_DAMAGE_TEXT: {
        int to = targetStation();
        if (to < 0 || g_busy) break;
        if (!receiverPause()) break;
        int r = commsSendDamagedFrame(to, id == ID_DAMAGE_ID ? 1 : 2);
        receiverResume();
        if (r >= 0) toast(C_OK, id == ID_DAMAGE_ID ? "Damaged-address frame sent to %s: it should be corrected there."
                                                   : "Damaged-text frame sent to %s: it should report a CRC error.", who(to));
        else toast(C_DANGER, "Could not send: check the COM port in Settings.");
        break;
    }
    case ID_NOISY_REC: case ID_CUT_REC: {
        if (audioGetRecordedSamples() == 0) { toast(C_DANGER, "Record a message first (Audio & files), then run this test."); break; }
        int to = targetFrom(ID_AUDIO_TO);
        if (to < 0) break;
        g_jobTo = to;
        g_jobDamage = id == ID_NOISY_REC ? TRANSFER_TEST_FLIP : TRANSFER_TEST_CUT;
        startJob(JOB_SEND_DAMAGED, 0, id == ID_NOISY_REC ? "Sending a recording with bits flipped on purpose..."
                                                         : "Sending a recording that stops at 70%...");
        break;
    }
    case ID_PHONEBOOK:
        printf("\n");
        phonebook_print();
        showPhonebook();
        toast(C_MUTED, "Phonebook opened in its own window (also printed in the activity log).");
        break;
    case ID_RESET_STATS:  receiverResetStats(); ListView_DeleteAllItems(g_stats); refreshStats(); toast(C_MUTED, "Statistics reset."); break;
    case ID_PORT_REFRESH: fillPorts(true); break;
    case ID_SAVE:         saveSettings(); break;
    case ID_STATION:
        if (code == EN_CHANGE) showStationName();
        break;
    case ID_ENCRYPT:
        if (code == CBN_SELCHANGE) showKeyFor((int)SendMessageA(item(ID_ENCRYPT), CB_GETCURSEL, 0, 0));
        break;
    default: break;
    }
}

static LRESULT CALLBACK wndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND:
        onCommand(LOWORD(wp), HIWORD(wp));
        return 0;
    case WM_NOTIFY: {
        NMHDR* h = (NMHDR*)lp;
        if (h->code == NM_CUSTOMDRAW && (h->idFrom == ID_LIST || h->idFrom == ID_STATS))
            return listCustomDraw((NMLVCUSTOMDRAW*)lp, h->hwndFrom);
        if (h->code == NM_CUSTOMDRAW && h->idFrom == ID_PORT) {
            NMLVCUSTOMDRAW* cd = (NMLVCUSTOMDRAW*)lp;
            int row = (int)cd->nmcd.dwItemSpec;
            switch (cd->nmcd.dwDrawStage) {
            case CDDS_PREPAINT: return CDRF_NOTIFYITEMDRAW;
            case CDDS_ITEMPREPAINT:
                // picked row: light blue, so the coloured status stays readable (no dark highlight)
                if (ListView_GetItemState(h->hwndFrom, row, LVIS_SELECTED)) {
                    cd->nmcd.uItemState &= ~(CDIS_SELECTED | CDIS_FOCUS);
                    cd->clrTextBk = RGB(219, 234, 254);
                } else cd->clrTextBk = C_CARD;
                return CDRF_NOTIFYSUBITEMDRAW;
            case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {
                bool unplugged = row < g_portCount && !g_ports[row].present;
                cd->clrText = cd->iSubItem == 2 ? textShade(g_rowColor[row]) : unplugged ? C_MUTED : C_TEXT;
                if (ListView_GetItemState(h->hwndFrom, row, LVIS_SELECTED)) cd->clrTextBk = RGB(219, 234, 254);
                return CDRF_DODEFAULT;
            }
            }
            return CDRF_DODEFAULT;
        }
        if (h->idFrom == ID_REC_LIST && h->code == NM_DBLCLK) playPickedRecording();
        if (h->idFrom == ID_PORT && h->code == LVN_ITEMCHANGED && !g_fillingPorts) {
            NMLISTVIEW* nm = (NMLISTVIEW*)lp;
            if ((nm->uNewState & LVIS_SELECTED) && !(nm->uOldState & LVIS_SELECTED)) {
                char name[16] = "";
                ListView_GetItemText(h->hwndFrom, nm->iItem, 0, name, sizeof name);
                snprintf(g_pickedPort, sizeof g_pickedPort, "%s", name);
                checkPickedPortBusy();
                updatePortRowTexts();
                updatePortStatus();
            }
        }
        if (h->idFrom == ID_LIST && h->code == LVN_ITEMCHANGED) {
            NMLISTVIEW* nm = (NMLISTVIEW*)lp;
            if ((nm->uNewState & LVIS_SELECTED) && !(nm->uOldState & LVIS_SELECTED)) showDetail(nm->iItem);
        }
        return 0;
    }
    case WM_DRAWITEM:
        drawButton((DRAWITEMSTRUCT*)lp);
        return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        paint(dc);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;                                   // WM_PAINT fills everything
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        HWND c = (HWND)lp;
        int id = GetDlgCtrlID(c);
        if (id == ID_TOAST || id == ID_TOAST_BAND) {
            SetTextColor(dc, g_toastColor);
            SetBkColor(dc, C_PAGE);
            return (LRESULT)g_brPage;
        }
        SetTextColor(dc, id == ID_PORT_STATUS ? g_portStatusColor : GetPropA(c, "muted") ? C_MUTED : C_TEXT);
        SetBkColor(dc, C_CARD);
        return (LRESULT)g_brCard;                   // every other static sits on a white card
    }
    case WM_TIMER:
        if (wp == ID_PORT_TIMER) { KillTimer(w, ID_PORT_TIMER); fillPorts(false); return 0; }
        { static int ticks = 0; if (++ticks % 4 == 0) pollPorts(); }   // every second
        refreshStatus();
        return 0;
    case WM_SIZE:
        layoutWindow();
        return 0;
    case WM_MOUSEWHEEL: {                        // scroll the page (lists and text boxes scroll themselves)
        int lines = GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA;
        int before = g_scrollY;
        setScroll(g_scrollY - lines * S(60));
        if (g_scrollY != before) placeControls();
        return 0;
    }
    case WM_VSCROLL: {
        SCROLLINFO si = { sizeof(si), SIF_ALL };
        GetScrollInfo(w, SB_VERT, &si);
        int y = si.nPos;
        switch (LOWORD(wp)) {
        case SB_LINEUP: y -= S(40); break;          case SB_LINEDOWN: y += S(40); break;
        case SB_PAGEUP: y -= (int)si.nPage; break;  case SB_PAGEDOWN: y += (int)si.nPage; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: y = si.nTrackPos; break;
        case SB_TOP: y = 0; break;                  case SB_BOTTOM: y = si.nMax; break;
        }
        if (y != g_scrollY) { setScroll(y); placeControls(); }
        return 0;
    }
    case WM_GETMINMAXINFO: {                     // never smaller than the smallest readable scale
        RECT r = { 0, 0, MulDiv(SIDEBAR_NARROW + NARROW_MAIN, MIN_DPI, 96), MulDiv(420, MIN_DPI, 96) };
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
        ((MINMAXINFO*)lp)->ptMinTrackSize.x = r.right - r.left;
        ((MINMAXINFO*)lp)->ptMinTrackSize.y = r.bottom - r.top;
        return 0;
    }
    case WM_DEVICECHANGE: {
        // Windows tells every window when a COM port appears or disappears (USB adapter plugged
        // in or out). Say which one, then re-read the list once Windows has finished with it.
        // (fillPorts compares with the last scan and says which port came or went)
        const DEV_BROADCAST_HDR* hdr = (const DEV_BROADCAST_HDR*)lp;
        if ((wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE) && hdr && hdr->dbch_devicetype == DBT_DEVTYP_PORT) {
            SetTimer(w, ID_PORT_TIMER, 600, NULL);
        } else if (wp == DBT_DEVNODES_CHANGED) {
            SetTimer(w, ID_PORT_TIMER, 1000, NULL);    // some drivers only send this one
        }
        return TRUE;
    }
    case WM_APP_LOG:
        appendLog((const char*)lp);
        free((void*)lp);
        return 0;
    case WM_APP_JOB_DONE: {
        bool ping = g_job == JOB_PING;
        if (ping) fillToList();
        setBusy(false);
        toast(wp ? C_OK : C_DANGER, "%s", (const char*)lp);
        free((void*)lp);
        refreshList(true);
        if (ping) whoMenu();
        return 0;
    }
    case WM_CLOSE:
        if (g_busy && MessageBoxA(w, "A send or recording is still running. Quit anyway?", "Coded Messaging System",
                                  MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return 0;
        DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        KillTimer(w, ID_TIMER);
        receiverStop();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(w, msg, wp, lp);
}

static HFONT font(int px, int weight) { return CreateFontA(-S(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI"); }

static void makeFonts(void)
{
    g_font  = font(14, FW_NORMAL);
    g_semi  = font(14, FW_SEMIBOLD);
    g_small = font(12, FW_NORMAL);
    g_title = font(24, FW_SEMIBOLD);
    g_brand = font(18, FW_BOLD);
    g_bigNum = font(20, FW_SEMIBOLD);
    g_mono  = CreateFontA(-S(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, "Consolas");
}

// ---------------------------------------------------------------------------------------
// Resizable window. The whole layout is drawn for 1120 x 700 (design units). When the window is
// resized, maximised or snapped to half the screen, everything is scaled to the biggest size that
// fits (same proportions), fonts included, and the pages are centred in any extra width.
// ---------------------------------------------------------------------------------------

// Narrow layout: each page's cards in one column, in reading order (top to bottom, left to right).
static void planNarrow(void)
{
    const int X = SIDEBAR_W + 24;
    for (int pg = 0; pg < PAGE_COUNT; pg++) {
        int n = g_cardCount[pg], order[6];
        for (int i = 0; i < n; i++) order[i] = i;
        for (int i = 1; i < n; i++)                       // insertion sort by (top, left)
            for (int j = i; j > 0; j--) {
                const RECT& a = g_cards[pg][order[j - 1]];
                const RECT& b = g_cards[pg][order[j]];
                if (a.top < b.top || (a.top == b.top && a.left <= b.left)) break;
                int t = order[j]; order[j] = order[j - 1]; order[j - 1] = t;
            }
        int y = 96;
        for (int k = 0; k < n; k++) {
            const RECT& r = g_cards[pg][order[k]];
            g_cardDx[pg][order[k]] = X - r.left;
            g_cardDy[pg][order[k]] = y - r.top;
            y += (r.bottom - r.top) + 20;
        }
        g_pageBottom[pg] = y - 20;
    }
}

static int contentHeight(void)                    // pixels the current page needs (toast included)
{
    return S((g_narrow ? g_pageBottom[g_page] : 652) + 60);
}

static void placeControls(void)
{
    RECT c;
    GetClientRect(g_wnd, &c);
    HDWP dw = BeginDeferWindowPos(g_placedCount);
    for (int i = 0; i < g_placedCount && dw; i++) {
        const Placed* p = &g_placed[i];
        int x, y, w, h;
        if (p->x < SIDEBAR_W) {                       // sidebar buttons: fixed, no scrolling
            x = S(p->x); y = S(p->y); w = S(g_sideW); h = S(p->y + p->h_) - y;
        } else if (GetDlgCtrlID(p->h) == ID_TOAST) {  // result line: always on the bottom edge
            x = MX(SIDEBAR_W + 24); y = c.bottom - S(40); w = c.right - S(16) - x; h = S(36);
        } else if (GetDlgCtrlID(p->h) == ID_TOAST_BAND) {
            x = S(g_sideW); y = c.bottom - S(44); w = c.right - x; h = S(44);
        } else {
            int dx = 0, dy = 0;
            if (g_narrow && p->page >= 0 && p->card >= 0) { dx = g_cardDx[(int)p->page][(int)p->card]; dy = g_cardDy[(int)p->page][(int)p->card]; }
            x = MX(p->x + dx); y = S(p->y + dy) - g_scrollY;
            w = MX(p->x + dx + p->w) - x; h = S(p->y + dy + p->h_) - S(p->y + dy);
        }
        dw = DeferWindowPos(dw, p->h, NULL, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (dw) EndDeferWindowPos(dw);
    SetWindowPos(item(ID_TOAST_BAND), HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(item(ID_TOAST), HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    RedrawWindow(g_wnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

static void setScroll(int y)
{
    RECT c;
    GetClientRect(g_wnd, &c);
    int maxY = contentHeight() - c.bottom;
    if (y > maxY) y = maxY;
    if (y < 0) y = 0;
    g_scrollY = y;
    SCROLLINFO si = { sizeof(si), SIF_RANGE | SIF_PAGE | SIF_POS, 0, contentHeight() - 1, (UINT)c.bottom, y, 0 };
    SetScrollInfo(g_wnd, SB_VERT, &si, TRUE);       // hides the bar when everything fits
}

static void layoutWindow(void)
{
    static bool busy = false;                     // showing/hiding the scroll bar resizes the client
    if (!g_ready || busy || IsIconic(g_wnd)) return;
    busy = true;
    for (int pass = 0; pass < 2; pass++) {
        RECT c;
        GetClientRect(g_wnd, &c);
        if (c.right <= 0 || c.bottom <= 0) break;
        // Normal size if it fits (a little smaller is fine); otherwise the one-column layout,
        // as big as the width allows. Never bigger than normal: extra room becomes margin.
        int wideDpi = MulDiv(c.right, 96, WIN_W), narrowDpi = MulDiv(c.right, 96, SIDEBAR_NARROW + NARROW_MAIN);
        if (wideDpi > g_baseDpi) wideDpi = g_baseDpi;
        if (narrowDpi > g_baseDpi) narrowDpi = g_baseDpi;
        bool narrow = wideDpi * 10 < g_baseDpi * 9;
        int dpi = narrow ? narrowDpi : wideDpi;
        if (dpi < MIN_DPI) dpi = MIN_DPI;
        bool rescale = dpi != g_dpi;
        g_dpi = dpi;
        g_narrow = narrow;
        g_sideW = narrow ? SIDEBAR_NARROW : SIDEBAR_W;
        int spare = c.right - S(g_sideW + (narrow ? NARROW_MAIN : WIN_W - SIDEBAR_W));
        g_offX = spare > 0 ? spare / 2 : 0;
        if (rescale) {
            HFONT old[7] = { g_font, g_semi, g_small, g_title, g_brand, g_bigNum, g_mono };
            makeFonts();
            for (int i = 0; i < g_placedCount; i++)
                SendMessageA(g_placed[i].h, WM_SETFONT, (WPARAM)fontByIndex(g_placed[i].font), FALSE);
            for (int i = 0; i < 4; i++) ListView_SetColumnWidth(g_list, i, S(INBOX_COLS[i]));
            for (int i = 0; i < 2; i++) ListView_SetColumnWidth(g_stats, i, S(STATS_COLS[i]));
            for (int i = 0; i < 3; i++) ListView_SetColumnWidth(item(ID_PORT), i, S(PORT_COLS[i]));
            for (int i = 0; i < 3; i++) ListView_SetColumnWidth(item(ID_REC_LIST), i, S(REC_COLS[i]));
            setListRowHeight(item(ID_REC_LIST), 26);
            setInboxRowHeight();
            setPortRowHeight();
            for (int i = 0; i < 7; i++) DeleteObject(old[i]);
        }
        setScroll(g_scrollY);
        RECT after;
        GetClientRect(g_wnd, &after);
        if (after.right == c.right) break;        // scroll bar did not change the width: done
    }
    placeControls();
    busy = false;
}

// Put the cursor in the message box and, in a short window, scroll so the box can be seen.
static void focusText(void)
{
    HWND t = item(ID_TEXT);
    SetFocus(t);
    RECT r, c;
    GetWindowRect(t, &r);
    MapWindowPoints(NULL, g_wnd, (POINT*)&r, 2);
    GetClientRect(g_wnd, &c);
    int bottomLimit = c.bottom - S(56);             // stay above the result line
    int y = g_scrollY;
    if (r.bottom > bottomLimit) y += r.bottom - bottomLimit;
    if (r.top - (y - g_scrollY) < S(8)) y = g_scrollY + r.top - S(8);
    if (y != g_scrollY) { setScroll(y); placeControls(); }
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int show)
{
    SetProcessDPIAware();                       // sharp text on high-resolution screens
    HDC screen = GetDC(NULL);
    g_dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(NULL, screen);
    // Small laptop screens at 150% scaling are only ~690 "96-dpi pixels" high: shrink everything
    // a little so the whole window (title bar included) always fits above the taskbar.
    RECT work;
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0);
    int need = MulDiv(WIN_H + 40, g_dpi, 96);
    int have = work.bottom - work.top;
    if (need > have) g_dpi = MulDiv(g_dpi, have, need);

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS };
    InitCommonControlsEx(&icc);
    makeFonts();
    g_brPage = CreateSolidBrush(C_PAGE);
    g_brCard = CreateSolidBrush(C_CARD);

    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.lpszClassName = "CmsWindow";
    RegisterClassA(&wc);
    WNDCLASSA pc = wc;                          // received BMP pictures
    pc.lpfnWndProc = picProc;
    pc.lpszClassName = "CmsPicture";
    RegisterClassA(&pc);
    WNDCLASSA pb = wc;                          // phonebook window
    pb.lpfnWndProc = pbProc;
    pb.lpszClassName = "CmsPhonebook";
    RegisterClassA(&pb);

    RECT r = { 0, 0, S(WIN_W), S(WIN_H) };
    // Normal resizable window: maximise button, drag the edges, Windows snap (Win+Left/Right,
    // drag to a screen edge, snap layouts on the maximise button).
    DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    AdjustWindowRect(&r, style, FALSE);
    // centre it in the screen area above the taskbar, so nothing ends up hidden behind it
    RECT wa;
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0);
    int ww = r.right - r.left, wh = r.bottom - r.top;
    int wx = wa.left + ((wa.right - wa.left) - ww) / 2, wy = wa.top + ((wa.bottom - wa.top) - wh) / 2;
    if (wy < wa.top) wy = wa.top;
    g_wnd = CreateWindowExA(0, wc.lpszClassName, "Coded Messaging System", style, wx, wy, ww, wh, NULL, NULL, inst, NULL);

    // sidebar navigation (always visible)
    g_building = -1;
    const char* nav[] = { "Messages", "Audio & files", "Settings", "Diagnostics" };
    for (int i = 0; i < 4; i++) button(nav[i], 0, 92 + i * 48, SIDEBAR_W, 44, ID_NAV_MESSAGES + i, BTN_NAV);
    // Result line on the bottom edge, on a page-coloured band so scrolled content slides under it
    add("STATIC", "", SS_LEFT, SIDEBAR_W, WIN_H - 44, WIN_W - SIDEBAR_W, 44, ID_TOAST_BAND);
    add("STATIC", "Ready.", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS | SS_CENTERIMAGE, SIDEBAR_W + 24, WIN_H - 40, WIN_W - SIDEBAR_W - 48, 36, ID_TOAST);

    buildMessagesPage();
    buildAudioPage();
    buildSettingsPage();
    buildDiagPage();
    g_building = -1;
    g_baseDpi = g_dpi;                          // normal size = what fits this screen at start
    planNarrow();
    g_ready = true;
    layoutWindow();
    SetWindowSubclass(item(ID_TEXT), keyProc, ID_TEXT, 0);
    SetWindowSubclass(g_list, keyProc, ID_LIST, 0);
    const int wheelIds[] = { ID_LIST, ID_STATS, ID_LOG, ID_DETAIL_TEXT, ID_TEXT, ID_PORT, ID_REC_LIST, ID_CRYPT_VIEW };
    for (int id : wheelIds) SetWindowSubclass(item(id), wheelProc, 2, 0);

    redirectStdout();
    transferSetProgressHandler(onTransferProgress);
    srand(GetTickCount());
    printf("Coded Messaging System (window version)\n");
    namesLoad();                                // before configLoad: station_id may be a name
    g_firstRun = !configLoad();
    phonebook_load();
    inboxLoad();                                // messages waiting when the program last stopped
    loadSettingsIntoForm();
    receiverStart();
    char title[64];
    {
        char me[48];
        stationLabel(commsGetStationId(), me, sizeof me);
        snprintf(title, sizeof title, "Coded Messaging System - %s", me);
    }
    SetWindowTextA(g_wnd, title);

    fillToList();                               // drops this station's own number from To
    SendMessageA(item(ID_TO), CB_SETCURSEL, 1, 0);  // first other station
    SendMessageA(item(ID_AUDIO_TO), CB_SETCURSEL, 0, 0);   // recordings and files: everyone unless you pick one
    SendMessageA(item(ID_FILE_TO), CB_SETCURSEL, 0, 0);
    showPage(g_firstRun ? PAGE_SETTINGS : PAGE_MESSAGES);
    if (g_firstRun) toast(C_PRIMARY, "First start on this PC: set the station ID and COM port, then Save settings.");
    else toast(C_MUTED, "Ready. This is station %d; messages arrive by themselves.", commsGetStationId());
    {
        char refused[300];
        if (namesCollisions(refused, sizeof refused) > 0)
            toast(C_WARN, "names.txt: refused because of a hash collision: %s.", refused);
    }
    refreshList(true);
    refreshStatus();
    SetTimer(g_wnd, ID_TIMER, 250, NULL);
    ShowWindow(g_wnd, show);
    UpdateWindow(g_wnd);

    MSG m;
    while (GetMessageA(&m, NULL, 0, 0) > 0) {
        if (!IsDialogMessageA(g_wnd, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
    return 0;
}

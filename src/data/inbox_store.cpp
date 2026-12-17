/*  inbox_store.cpp - The message queue kept on disk. See inbox_store.h.
 *  Owner: Ahmad
 */
#include "data/inbox_store.h"
#include "data/queue.h"
#include "comms/comms.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define INBOX_MAX 500                                 // more than any demo will ever hold

static unsigned long g_savedVersion = 0;

const char* inboxFile(void)
{
    static char path[MAX_PATH];
    snprintf(path, sizeof path, "C:\\myfiles\\inbox_station%d.dat", commsGetStationId());
    return path;
}
static bool g_ready = false;                          // nothing is saved until inboxLoad() has run

static void put16(FILE* f, unsigned v) { fputc(v & 0xFF, f); fputc((v >> 8) & 0xFF, f); }
static bool get16(FILE* f, unsigned* v)
{
    int a = fgetc(f), b = fgetc(f);
    if (a == EOF || b == EOF) return false;
    *v = (unsigned)a | ((unsigned)b << 8);
    return true;
}

int inboxLoad(void)
{
    g_ready = true;
    FILE* f = fopen(inboxFile(), "rb");
    if (!f) { g_savedVersion = queue_version(); return 0; }
    char magic[4];
    unsigned count = 0;
    int loaded = 0;
    if (fread(magic, 1, 4, f) == 4 && memcmp(magic, "G6IB", 4) == 0 && get16(f, &count)) {
        for (unsigned i = 0; i < count && i < INBOX_MAX; i++) {
            Message m;
            memset(&m, 0, sizeof m);
            unsigned id, from, to;
            long long when = 0;
            int pri = 0, type = 0, len = 0;
            if (!get16(f, &id) || !get16(f, &from) || !get16(f, &to)) break;
            if ((pri = fgetc(f)) == EOF || (type = fgetc(f)) == EOF) break;
            if (fread(&when, 8, 1, f) != 1 || (len = fgetc(f)) == EOF || len > QUEUE_MAX_TEXT) break;
            if (fread(m.text, 1, (size_t)len, f) != (size_t)len) break;
            m.text[len] = '\0';
            m.msg_id = (uint16_t)id; m.sender = (uint16_t)from; m.receiver = (uint16_t)to;
            m.priority = (uint8_t)pri; m.type = (uint8_t)type; m.received = (time_t)when;
            if (queue_enqueue(&m) != 0) break;
            loaded++;
        }
    }
    fclose(f);
    g_savedVersion = queue_version();                 // what is on disk is what is in the queue
    if (loaded) printf("  Inbox: %d message(s) from before the restart are back in the queue (%s).\n", loaded, inboxFile());
    return loaded;
}

void inboxSync(void)
{
    if (!g_ready) return;
    unsigned long v = queue_version();
    if (v == g_savedVersion) return;
    static Message all[INBOX_MAX];
    int n = queue_snapshot(all, INBOX_MAX, 0);        // arrival order (FIFO)
    CreateDirectoryA("C:\\myfiles", NULL);
    char tmp[MAX_PATH];
    char dest[MAX_PATH];
    snprintf(dest, sizeof dest, "%s", inboxFile());
    snprintf(tmp, sizeof tmp, "%s.tmp", dest);
    FILE* f = fopen(tmp, "wb");
    if (!f) return;                                   // try again next time
    fwrite("G6IB", 1, 4, f);
    put16(f, (unsigned)n);
    for (int i = 0; i < n; i++) {
        int len = (int)strlen(all[i].text);
        long long when = (long long)all[i].received;
        put16(f, all[i].msg_id); put16(f, all[i].sender); put16(f, all[i].receiver);
        fputc(all[i].priority, f); fputc(all[i].type, f);
        fwrite(&when, 8, 1, f);
        fputc(len, f);
        fwrite(all[i].text, 1, (size_t)len, f);
    }
    bool ok = fclose(f) == 0;
    // write to a temporary file first, then swap it in: a crash half way never leaves a broken inbox
    if (ok && MoveFileExA(tmp, dest, MOVEFILE_REPLACE_EXISTING)) g_savedVersion = v;
}

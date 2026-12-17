/*
 * queue.c -- linked-list message queue for the CMS receiving station
 *
 * FIFO by arrival (head = oldest). Priority order is produced on demand by a
 * stable sort of node pointers, so messages with equal priority stay in
 * arrival order. Assumption: priority 7 is the most urgent.
 *
 * Owner: Aaron. Copied from his queue.c into the main program as queue.cpp
 * (the build only compiles .cpp). Only change: C++ needs a cast on malloc().
 *
 * Ahmad, Nov 27: added a lock (Guard) at the top of every public function. The background
 * receiver (comms/receiver.cpp) adds messages from its own thread while the menu may be
 * listing or removing them; without the lock the list could be read half-changed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "data/queue.h"
#include <windows.h>

/* One lock for the whole queue. A critical section can be taken again by the thread that
 * already holds it, so queue_clear() calling queue_dequeue() is fine. */
static CRITICAL_SECTION g_lock;
static struct LockInit { LockInit() { InitializeCriticalSection(&g_lock); } } g_lockInit;
struct Guard {
    Guard()  { EnterCriticalSection(&g_lock); }
    ~Guard() { LeaveCriticalSection(&g_lock); }
};

typedef struct Node {
    Message      msg;
    struct Node *next;
} Node;

static Node *head  = NULL;
static Node *tail  = NULL;
static int   count = 0;
static unsigned long version = 0;   /* bumped on every change (for the window version) */

/* ------------------------------------------------------------------ */
/* Core operations                                                    */
/* ------------------------------------------------------------------ */
int queue_enqueue(const Message *m)
{
    Guard g;
    Node *n = (Node *)malloc(sizeof *n);
    if (!n) return -1;
    n->msg = *m;
    n->msg.text[QUEUE_MAX_TEXT] = '\0';
    n->msg.received = m->received ? m->received : time(NULL);   /* Ahmad, Dec 7: a message reloaded from
                                                                  inbox.dat keeps its arrival time */
    n->next = NULL;

    if (tail) tail->next = n; else head = n;
    tail = n;
    count++;
    version++;
    return 0;
}

int queue_peek(Message *out)
{
    Guard g;
    if (!head) return -1;
    *out = head->msg;
    return 0;
}

int queue_dequeue(Message *out)
{
    Guard g;
    if (!head) return -1;
    Node *n = head;
    if (out) *out = n->msg;
    head = n->next;
    if (!head) tail = NULL;
    free(n);
    count--;
    version++;
    return 0;
}

/* Removes the highest-priority message; oldest wins a tie. */
int queue_dequeue_highest(Message *out)
{
    Guard g;
    if (!head) return -1;

    Node *best = head, *best_prev = NULL, *prev = head;
    for (Node *p = head->next; p; prev = p, p = p->next) {
        if (p->msg.priority > best->msg.priority) {   /* strict: oldest wins */
            best = p;
            best_prev = prev;
        }
    }
    if (out) *out = best->msg;
    if (best_prev) best_prev->next = best->next; else head = best->next;
    if (best == tail) tail = best_prev;
    free(best);
    count--;
    version++;
    return 0;
}

void queue_clear(void)
{
    Guard g;
    while (queue_dequeue(NULL) == 0) {}
}

int queue_count(void) { Guard g; return count; }

/* ------------------------------------------------------------------ */
/* Display helpers                                                    */
/* ------------------------------------------------------------------ */
static void print_terse(int pos, const Message *m)
{
    char preview[40];
    snprintf(preview, sizeof preview, "%.30s%s", m->text,
             strlen(m->text) > 30 ? "..." : "");
    printf("%3d | %-6u | %-6u | %-3u | %s\n",
           pos, (unsigned)m->msg_id, (unsigned)m->sender,
           (unsigned)m->priority, preview);
}

static const char *type_name(uint8_t t)
{
    switch (t) { case 0: return "text"; case 1: return "audio";
                 case 2: return "file"; default: return "?"; }
}

/* ------------------------------------------------------------------ */
/* Functions called from the menu                                     */
/* ------------------------------------------------------------------ */
void queue_list_terse(void)
{
    Guard g;
    if (!head) { printf("  Queue is empty.\n"); return; }
    printf("  # | MsgID  | Sender | Pri | Text\n");
    printf("----+--------+--------+-----+----------------\n");
    int i = 1;
    for (Node *p = head; p; p = p->next) print_terse(i++, &p->msg);
    printf("\n%d message(s) waiting.\n", count);
}

void queue_show_front(void)
{
    Guard g;
    if (!head) { printf("  Queue is empty.\n"); return; }
    const Message *m = &head->msg;
    char when[32];
    strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", localtime(&m->received));

    printf("  Message ID : %u\n", (unsigned)m->msg_id);
    printf("  From       : %u\n", (unsigned)m->sender);
    printf("  To         : %u%s\n", (unsigned)m->receiver, m->receiver == 255 ? " (everyone)" : "");
    printf("  Priority   : %u\n", (unsigned)m->priority);
    printf("  Type       : %s\n", type_name(m->type));
    printf("  Received   : %s\n", when);
    printf("  Text       : %s\n", m->text);
}

void queue_remove_front(void)
{
    Guard g;
    Message m;
    if (queue_dequeue(&m) == 0)
        printf("\nRemoved message ID %u.\n", (unsigned)m.msg_id);
    else
        printf("\nQueue is empty.\n");
}

void queue_list_by_priority(void)
{
    Guard g;
    if (!head) { printf("  Queue is empty.\n"); return; }

    Node **arr = (Node **)malloc((size_t)count * sizeof *arr);
    if (!arr) { printf("  ! Out of memory.\n"); return; }

    int n = 0;
    for (Node *p = head; p; p = p->next) arr[n++] = p;

    /* Stable insertion sort: priority descending, arrival order kept. */
    for (int i = 1; i < n; i++) {
        Node *key = arr[i];
        int j = i - 1;
        while (j >= 0 && arr[j]->msg.priority < key->msg.priority) {
            arr[j + 1] = arr[j];
            j--;
        }
        arr[j + 1] = key;
    }

    printf("  # | MsgID  | Sender | Pri | Text\n");
    printf("----+--------+--------+-----+----------------\n");
    for (int i = 0; i < n; i++) print_terse(i + 1, &arr[i]->msg);
    printf("\n%d message(s) waiting.\n", n);
    free(arr);
}

/* Demo helper: adds a made-up message so the menu can be tried without
 * the receive hardware. */
void queue_add_test_message(void)
{
    Guard g;
    static uint16_t next_id = 100;
    static const char *samples[] = {
        "Meeting moved to 3 pm", "Battery low on unit 4", "Hello from home station",
        "Send status report", "Emergency stop requested", "Lunch at noon?"
    };
    Message m;
    memset(&m, 0, sizeof m);
    m.msg_id   = next_id;
    m.sender   = (uint16_t)(1 + next_id % 4);
    m.receiver = 2;
    m.priority = (uint8_t)((next_id * 5) % 8);
    m.type     = 0;
    snprintf(m.text, sizeof m.text, "%s", samples[next_id % 6]);
    next_id++;

    if (queue_enqueue(&m) == 0)
        printf("Added test message ID %u (priority %u).\n",
               (unsigned)m.msg_id, (unsigned)m.priority);
}
/* Copy of the queue for the window version to draw its list (Ahmad, Nov 27). */
int queue_snapshot(Message *out, int max, int by_priority)
{
    Guard g;
    int n = 0;
    for (Node *p = head; p && n < max; p = p->next) out[n++] = p->msg;
    if (by_priority) {
        /* same stable insertion sort as queue_list_by_priority() */
        for (int i = 1; i < n; i++) {
            Message key = out[i];
            int j = i - 1;
            while (j >= 0 && out[j].priority < key.priority) { out[j + 1] = out[j]; j--; }
            out[j + 1] = key;
        }
    }
    return n;
}

int queue_remove_id(uint16_t sender, uint16_t msg_id)
{
    Guard g;
    Node *prev = NULL;
    for (Node *p = head; p; prev = p, p = p->next) {
        if (p->msg.sender == sender && p->msg.msg_id == msg_id) {
            if (prev) prev->next = p->next; else head = p->next;
            if (p == tail) tail = prev;
            free(p);
            count--;
            version++;
            return 0;
        }
    }
    return -1;
}

unsigned long queue_version(void) { Guard g; return version; }

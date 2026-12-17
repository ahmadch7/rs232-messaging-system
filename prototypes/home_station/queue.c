/*
 * queue.c -- linked-list message queue for the CMS receiving station
 *
 * FIFO by arrival (head = oldest). Priority order is produced on demand by a
 * stable sort of node pointers, so messages with equal priority stay in
 * arrival order. Assumption: priority 7 is the most urgent.
 *
 * Build the demo:  gcc -Wall -Wextra -o queue_demo queue_demo.c queue.c
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "queue.h"

typedef struct Node {
    Message      msg;
    struct Node *next;
} Node;

static Node *head  = NULL;
static Node *tail  = NULL;
static int   count = 0;

/* ------------------------------------------------------------------ */
/* Core operations                                                    */
/* ------------------------------------------------------------------ */
int queue_enqueue(const Message *m)
{
    Node *n = malloc(sizeof *n);
    if (!n) return -1;
    n->msg = *m;
    n->msg.text[QUEUE_MAX_TEXT] = '\0';
    n->msg.received = time(NULL);
    n->next = NULL;

    if (tail) tail->next = n; else head = n;
    tail = n;
    count++;
    return 0;
}

int queue_peek(Message *out)
{
    if (!head) return -1;
    *out = head->msg;
    return 0;
}

int queue_dequeue(Message *out)
{
    if (!head) return -1;
    Node *n = head;
    if (out) *out = n->msg;
    head = n->next;
    if (!head) tail = NULL;
    free(n);
    count--;
    return 0;
}

/* Removes the highest-priority message; oldest wins a tie. */
int queue_dequeue_highest(Message *out)
{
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
    return 0;
}

void queue_clear(void)
{
    while (queue_dequeue(NULL) == 0) {}
}

int queue_count(void) { return count; }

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
    if (!head) { printf("  Queue is empty.\n"); return; }
    printf("  # | MsgID  | Sender | Pri | Text\n");
    printf("----+--------+--------+-----+----------------\n");
    int i = 1;
    for (Node *p = head; p; p = p->next) print_terse(i++, &p->msg);
    printf("\n%d message(s) waiting.\n", count);
}

void queue_show_front(void)
{
    if (!head) { printf("  Queue is empty.\n"); return; }
    const Message *m = &head->msg;
    char when[32];
    strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", localtime(&m->received));

    printf("  Message ID : %u\n", (unsigned)m->msg_id);
    printf("  From       : %u\n", (unsigned)m->sender);
    printf("  To         : %u\n", (unsigned)m->receiver);
    printf("  Priority   : %u\n", (unsigned)m->priority);
    printf("  Type       : %s\n", type_name(m->type));
    printf("  Received   : %s\n", when);
    printf("  Text       : %s\n", m->text);
}

void queue_remove_front(void)
{
    Message m;
    if (queue_dequeue(&m) == 0)
        printf("\nRemoved message ID %u.\n", (unsigned)m.msg_id);
    else
        printf("\nQueue is empty.\n");
}

void queue_list_by_priority(void)
{
    if (!head) { printf("  Queue is empty.\n"); return; }

    Node **arr = malloc((size_t)count * sizeof *arr);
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
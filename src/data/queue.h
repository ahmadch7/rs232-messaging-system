/* queue.h -- message queue for the CMS receiving station */
#ifndef QUEUE_H
#define QUEUE_H

#include <stdint.h>
#include <time.h>

#define QUEUE_MAX_TEXT 140

typedef struct {
    uint16_t msg_id;
    uint16_t sender;
    uint16_t receiver;
    uint8_t  priority;                    /* 0-7, 7 = most urgent */
    uint8_t  type;                        /* 0 text, 1 audio, 2 file */
    char     text[QUEUE_MAX_TEXT + 1];
    time_t   received;                    /* set by queue_enqueue() */
} Message;

/* Core queue operations */
int  queue_enqueue(const Message *m);             /* 0 ok, -1 no memory   */
int  queue_dequeue(Message *out);                 /* front (FIFO); 0 / -1 */
int  queue_dequeue_highest(Message *out);         /* highest priority     */
int  queue_peek(Message *out);                    /* front, not removed   */
void queue_clear(void);

/* Functions used by the menus (src/ui/menu.cpp, queue_demo.cpp) */
int  queue_count(void);
void queue_list_terse(void);
void queue_show_front(void);
void queue_remove_front(void);
void queue_list_by_priority(void);
void queue_add_test_message(void);                /* demo helper          */

/* For the window version (gui/): copies up to max messages into out, in arrival order
 * (by_priority = 0) or highest priority first, equal priorities in arrival order (1).
 * Returns how many were copied. Added by Ahmad, Nov 27. */
int  queue_snapshot(Message *out, int max, int by_priority);

/* Removes one message, picked by sender + message ID (the window's "Dismiss").
 * Returns 0 if it was found and removed, -1 if not. */
int  queue_remove_id(uint16_t sender, uint16_t msg_id);

/* Goes up by one every time the queue changes, so the window knows when to redraw. */
unsigned long queue_version(void);

#endif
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

#ifdef __cplusplus
extern "C" {
#endif

/* Core queue operations */
int  queue_enqueue(const Message *m);             /* 0 ok, -1 no memory   */
int  queue_dequeue(Message *out);                 /* front (FIFO); 0 / -1 */
int  queue_dequeue_highest(Message *out);         /* highest priority     */
int  queue_peek(Message *out);                    /* front, not removed   */
void queue_clear(void);

/* Functions used by main_menu.c */
int  queue_count(void);
void queue_list_terse(void);
void queue_show_front(void);
void queue_remove_front(void);
void queue_list_by_priority(void);
void queue_add_test_message(void);                /* demo helper          */

#ifdef __cplusplus
}
#endif

#endif
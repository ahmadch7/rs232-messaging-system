/*
 * queue_demo.c -- Demo: utility code manipulating a queue of structures.
 * Build: gcc -Wall -Wextra -o queue_demo queue_demo.c queue.c
 */
#include <stdio.h>
#include <string.h>
#include "queue.h"

static void add(uint16_t id, uint16_t from, uint8_t pri, const char *text)
{
    Message m;
    memset(&m, 0, sizeof m);
    m.msg_id = id; m.sender = from; m.receiver = 2; m.priority = pri;
    snprintf(m.text, sizeof m.text, "%s", text);
    queue_enqueue(&m);
}

int main(void)
{
    printf("== 1. Enqueue five messages ==\n");
    add(1, 5, 2, "Routine check-in");
    add(2, 7, 7, "URGENT: link failure");
    add(3, 5, 2, "Second routine message");
    add(4, 3, 5, "Please call back");
    add(5, 9, 7, "URGENT: power loss");
    printf("Messages waiting: %d\n\n", queue_count());

    printf("== 2. List in arrival order (FIFO) ==\n");
    queue_list_terse();

    printf("\n== 3. List by priority (7 = most urgent) ==\n");
    queue_list_by_priority();

    printf("\n== 4. Front message ==\n");
    queue_show_front();

    printf("\n== 5. Remove front (FIFO) ==\n");
    queue_remove_front();
    printf("Messages waiting: %d\n", queue_count());

    printf("\n== 6. Remove highest priority ==\n");
    Message m;
    if (queue_dequeue_highest(&m) == 0)
        printf("Removed ID %u (priority %u): %s\n",
               (unsigned)m.msg_id, (unsigned)m.priority, m.text);
    printf("Messages waiting: %d\n", queue_count());

    printf("\n== 7. Remaining queue ==\n");
    queue_list_terse();

    queue_clear();
    printf("\nCleared. Messages waiting: %d\n", queue_count());
    return 0;
}
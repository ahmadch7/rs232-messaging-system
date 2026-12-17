/*  queue_demo.cpp - Queue demonstration
 *  Owner: Aaron
 *
 *  queueDemo() is Aaron's queue_demo.c main() moved into a function so the
 *  main program can call it. queueMenu() lets you run each queue command by
 *  hand during the demo.
 */
#include "data/queue_demo.h"
#include "data/queue.h"
#include "ui/menu.h"
#include <stdio.h>
#include <string.h>

// Builds one message and puts it at the back of the queue.
static void add(uint16_t id, uint16_t from, uint8_t pri, const char* text)
{
    Message m;
    memset(&m, 0, sizeof m);
    m.msg_id = id; m.sender = from; m.receiver = 2; m.priority = pri;
    snprintf(m.text, sizeof m.text, "%s", text);
    queue_enqueue(&m);
}

void queueDemo(void)
{
    queue_clear();   // start from an empty queue so the output is always the same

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
}

void queueMenu(void)
{
    for (;;) {
        printf("\n---- Message queue (%d waiting) ----\n", queue_count());
        printf("  1  Run the full queue demo (clears the queue)\n");
        printf("  2  Add a test message\n");
        printf("  3  List messages (arrival order)\n");
        printf("  4  List messages by priority\n");
        printf("  5  Show front message\n");
        printf("  6  Remove front message\n");
        printf("  7  Remove highest-priority message\n");
        printf("  8  Clear the queue\n");
        printf("  0  Back\n");
        int choice = readInt("Choice: ");
        printf("\n");
        switch (choice) {
        case 1: queueDemo();              break;
        case 2: queue_add_test_message(); break;
        case 3: queue_list_terse();       break;
        case 4: queue_list_by_priority(); break;
        case 5: queue_show_front();       break;
        case 6: queue_remove_front();     break;
        case 7: {
            Message m;
            if (queue_dequeue_highest(&m) == 0)
                printf("Removed ID %u (priority %u): %s\n",
                       (unsigned)m.msg_id, (unsigned)m.priority, m.text);
            else
                printf("Queue is empty.\n");
            break;
        }
        case 8: queue_clear(); printf("Queue cleared.\n"); break;
        case 0: return;
        default: printf("Pick 0-8.\n"); break;
        }
    }
}

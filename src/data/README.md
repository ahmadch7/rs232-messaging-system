# src/data - queue, phonebook, settings, names

| File | Author | What it is |
|---|---|---|
| `queue.h / queue.cpp` | Aaron | Message queue (linked list). `Message` = msg ID, sender, receiver, priority 0-7 (7 = most urgent), type, text[140], time received. Enqueue, dequeue front, dequeue highest priority, peek, count, clear, list by arrival, list by priority (stable). Made thread-safe for the background receiver by Ahmad. |
| `queue_demo.h / queue_demo.cpp` | Aaron | `queueDemo()` scripted demo (Diagnostics -> 3) and `queueMenu()` to run each queue command by hand. |
| `phonebook.h / phonebook.cpp` | Aaron (BST), Ahmad (integration) | Binary search tree of senders: ID, message count, time of last message, saved to `C:\myfiles\phonebook.dat`. |
| `config.h / config.cpp` | Aaron (format), Ahmad (loader) | `cms.cfg` settings file: station ID, COM port, baud, encryption, compression. |
| `inbox_store.h / inbox_store.cpp` | Ahmad | Saves the queue to disk so the inbox survives a restart. |
| `names.h / names.cpp` | Ahmad | Names instead of station numbers: djb2 hash of the lower-case name to an ID 1-254, collisions refused. |

`queue.cpp` is Aaron's original `queue.c` (in `prototypes/home_station`) with casts on `malloc()` so it compiles as C++.

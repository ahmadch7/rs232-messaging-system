# prototypes/home_station - first home station prototype (C)

**Author: Aaron.** Kept as written; it builds as its own program, `home_station.exe`.

| File | What it is |
|---|---|
| `home_station.c / home_station.h` | Early home station: compose and send text with receiver ID and priority, fortune-cookie sender, config file, 64-byte test pattern, debug hex dump when no port is open. Frames: SYNC AA 55, RX, TX, MSG_ID, PRI, TYPE, FLAGS, LEN, payload, CRC-16. |
| `cms.cfg`, `fortunes.txt` | Sample config and fortune file, copied next to the .exe by the build. |
| `queue.h`, `queue.c`, `queue_demo.c` | Original queue; the main program uses the C++ copy in `src/data`. |

Its frame layout was the starting point for the final 24-byte frame in `src/comms/frame.h`
(see `docs/frame_design.md`). With no port opened, frames are printed as hex.

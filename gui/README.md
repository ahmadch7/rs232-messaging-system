# gui - window version (cms_gui.exe)

**Author: Ahmad Chahoud**

`cms_gui.exe` is the same program as `cms.exe` with a window instead of the console menu.
It is built from the same modules (`src/comms`, `src/audio`, `src/data`), so every feature and fix
in those folders shows up in both. Built with the plain Win32 API: nothing to install, the .exe runs
on any Windows PC (copy it with `fortunes.txt`).

| Part of the window | What it does |
|---|---|
| This station | Station ID, COM port, baud rate, headers on/off, auto-play. **Save settings** writes `cms.cfg`, shared with cms.exe. |
| COM port table | Live table of every serial port Windows knows (`src/comms/portlist.cpp`): port, Device Manager name with the adapter chip (FTDI, Prolific, ...), and status: *This station - listening*, *Plugged in*, *Plugged in just now*, *Unplugged just now*, *Not plugged in*, *In use by another program*. It follows the hardware by itself: Windows' plug/unplug message plus a check of Windows' list of present ports every second, so plugging or unplugging the USB adapter shows up within a second, with a message at the bottom. Click a row to pick it; the coloured line under the table says whether it can be used; **Save settings** switches to it. It cannot see the cable to the other PC (3-wire cable): use **Who's online?** for that. |
| Window | Resizable like any app: maximise, drag the edges, snap with Win+Left / Win+Right. Wide: the normal layout, centred. Narrow (half the screen): thinner sidebar, each page's cards stacked in one column, mouse wheel scrolls. The result line stays on the bottom edge. |
| Who's online? | Asks every station; a menu then lists **Message everyone** and **Message station N** for each one that answered, and sets To for you. |
| Send a text message | To station ID or Everyone (255), priority 0-7, up to 140 characters (counter below). **Send 5 fortunes** = diagnostic burst from fortunes.txt. |
| Audio and files | Record (5, 8, 10 or 15 s, 8 or 16 kHz), Play, send the recording or a file (file picker) to **one station or everyone** (To box). A transfer for another station is read past and ignored. |
| Received pictures | A BMP that arrives opens in its own window by itself, with the size, how long it took and the CRC-32 result underneath. The file is in C:\myfiles\received. |
| Encryption | Settings > Link options: Off, **XOR** (key 1-255) or **Vigenere** (password, 1-32 characters), for text, recordings and files. The method travels with each message, the key must match. Diagnostics > **Encryption check** shows the last data encrypted or decrypted: bytes on the wire vs the plain bytes. |
| Received recordings | Every recording that arrives is saved as a WAV in C:\myfiles\received\recordings and listed on Audio & files (newest first, time, length, quality). **Play** or double-click plays it again any time; **Delete** (asks first); **Open folder**. Console: Audio menu option 7. |
| Messages | The queue, filled by the background receiver. By arrival / by priority, double-click or **Show** for the full header, Remove first, Remove most urgent, Clear. |
| Log | Everything the modules print: sent, received, ignored, damaged frames, CRC results. |
| Status line | Station, receiver state (listening / waiting for port / receiving), baud, headers. |

Slow jobs (sending a recording: 167 s at 9600 baud) run on a worker thread, so the window never
freezes; the buttons are greyed out until the job finishes.

Build: it is the `cms_gui` target in CMakeLists.txt (Visual Studio: pick **cms_gui.exe** as the
startup item). Messages, settings and wire format are identical, so a cms_gui.exe station and a
cms.exe station talk to each other.

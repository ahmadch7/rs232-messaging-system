# src/ui - console menus

**Author: Aaron** (starter version and later menu options by Ahmad)

`menu.cpp` holds every console menu of `cms.exe`: send text, read the queue, audio, file transfer, diagnostics and
settings. `readLine()` and `readInt()` are used instead of `scanf` so bad input never gets stuck.

Rule: menus only ask and show. Real work lives in `comms/`, `audio/` and `data/`, which is why the same modules
also run behind the window version in `gui/`.

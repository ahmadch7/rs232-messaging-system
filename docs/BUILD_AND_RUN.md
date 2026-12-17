# Build and run the program

## Build in Visual Studio 2022

1. Open the repo folder: *File > Open > Folder...* > the cloned repo folder.
2. Wait for the *Output* window to say **CMake generation finished**. The first time takes a minute.
3. In the toolbar, the start button drop-down (next to the green arrow) should say **cms.exe**. If it says "Select Startup Item", pick `cms.exe`.
4. Press **F5** (run with debugger) or **Ctrl+F5** (run without). A console window opens with the main menu.

Build only: `Ctrl+Shift+B`. The program is built to `out\build\x64-Debug\cms.exe`.

You never need to edit `CMakeLists.txt`. Any `.cpp` file you add anywhere under `src/` is built automatically.
If Visual Studio doesn't pick up a new file, use *Project > Delete Cache and Reconfigure*.

## Set up virtual COM ports with com0com (once per laptop)

com0com creates two COM ports joined by a virtual cable: bytes written to one come out of the other. That lets you test on one laptop with no hardware.

1. Download com0com (signed version for 64-bit Windows) from https://sourceforge.net/projects/com0com/ and run the installer as administrator.
2. Open **Setup for com0com** from the Start menu (or `setupc.exe` in the install folder, run as administrator).
3. Rename the pair to normal COM names so the program can open them. In the command-line setup tool:
   ```
   change CNCA0 PortName=COM5
   change CNCB0 PortName=COM6
   ```
   In the graphical setup: select the pair, set the names to `COM5` and `COM6`, tick **use Ports class**, click **Apply**.
4. Check in *Device Manager > Ports (COM & LPT)*: you should see two com0com ports, COM5 and COM6.

If COM5/COM6 are already used on your laptop, pick two other free numbers and change them in the program under **7. Settings**.

## Window version
The build also makes **cms_gui.exe** next to cms.exe (in Visual Studio pick `cms_gui.exe` as the startup item, or
double-click it in `out\build\...`). Same settings (cms.cfg), same messages: a station running cms_gui.exe and one
running cms.exe talk to each other. Set the station ID and COM port at the top, click **Apply + save**, then use the
Send box; received messages appear in the list on the right as they arrive. See gui/README.md.

## Test the RS-232 link

### Test 1: loopback (one copy of the program)
Main menu > **6. Test / diagnostics** > **1. RS-232 loopback test**.
It sends a test string out of COM5 and reads it back on COM6. You should see `PASS: link is working.`

### Test 2: two stations, no "start the receiver first" (two copies of the program)
Every copy of cms.exe receives in the background from the moment it starts, whatever menu it is in.

1. Run cms.exe twice. In each copy go to **7. Settings**:
   - Copy A: **1** station ID `1`, **2** COM port `COM5`.
   - Copy B: **1** station ID `2`, **2** COM port `COM6`.
   - **10. Save settings** writes `cms.cfg` next to cms.exe, so next time it starts with them. (Two copies in the same
     folder share one cms.cfg, so for this one-PC test just set them by hand.)
2. Copy A: **1. Send a text message** > send to `2` > priority `5` > type `Hello`.
   Copy B prints `>> New message from station 1 (priority 5, ID 1) - 1 waiting` straight away, even sitting in the main menu.
3. Copy A: send one to station `3`. Copy B prints `.. Message for station 3 ignored`: it only keeps its own ID and 255.
4. Copy A: send to `255` (everyone). Copy B keeps it and marks it `to EVERYONE`.
5. Copy B: **2. Read messages** > 3 list by arrival, 4 by priority, 5 show the front message with its header, 6 remove it.
6. Copy A: **3. Send fortune-cookie messages** > to `2` > `5`: five messages with random priorities from fortunes.txt.
7. Copy B: **6** > **9. Receiver statistics**: messages kept, ignored, damaged.

### Test 3: send a recording or a file (two copies of the program)
Nobody presses Receive any more: the background receiver catches transfers too.
1. Sender: recording: Audio menu (4) > 1. Record, back, then main menu **5. Send the audio recording to everyone**.
   File: Test / diagnostics > **5. Send a file**, type the full path (e.g. `C:\myfiles\test_all_bytes.bin`).
2. The other copy prints the CRC-32 and `PASS`. A recording plays straight away (turn auto-play off in Settings > 7);
   files are saved in `C:\myfiles\received\`.
3. Both ends must use the same baud rate (Settings > 5). Time on a real cable: bytes x 10 / baud seconds.
   10 s of audio at 8 kHz is 160,000 bytes: about 167 s at 9600 baud, about 14 s at 115200.
   On com0com the transfer is instant, because com0com does not simulate the wire speed.
4. While a station is sending, its own receiver is paused (a COM port can only be open once), so don't send to a
   station while it is busy sending a recording.

### Real USB-to-serial adapters
**One adapter, no second PC:** put a jumper wire or a paper clip between **pin 2 and pin 3** of the DB9 plug
(top row, 2nd and 3rd pins). Set Tx to the adapter's COM number, then Test / diagnostics > **7. Single-port loopback**.
It sends all 256 byte values and checks they come back. `PASS` means the adapter, its driver and our port settings work.

**Two adapters:** join them with a **female-to-female null-modem cable** (TX/RX crossed). Find each adapter's COM number
with Settings > 9 (an FTDI adapter shows as `\Device\VCP0`). Both on one laptop: Tx = one adapter, Rx = the other, then run
Test 1 or Test 3 exactly as with com0com. Two laptops: Settings > 2 sets Tx and Rx to the adapter's number,
Settings > 1 gives each laptop its own station ID, then Settings > 10 saves it.
Use the same baud rate on both ends.

## Common errors

| Message | Cause | Fix |
|---|---|---|
| `Could not open COM5 (Windows error 2)` | That port doesn't exist | Check com0com names in Device Manager, or use **7 > 9. List COM ports** |
| `Could not open COM5 (Windows error 5)` | Another program has the port open | Close the other copy of cms.exe, PuTTY, Arduino IDE, etc. |
| Loopback says FAIL, 0 bytes received | Tx and Rx are not the two ends of the same pair | Tx = one end (COM5), Rx = the other (COM6) |
| Garbage characters | The two ends use different baud rates | Set the same baud rate on both |
| `header is corrupted` or CRC FAIL on a file/recording | Different baud rates, or a noisy/loose cable | Same baud rate on both ends; try a lower baud rate |
| `only X of Y bytes arrived` | Sender stopped, cable pulled, or wrong port | Check the cable and that the sender used the right Tx port |
| Single-port loopback: nothing came back | No jumper on pins 2-3, or wrong COM number | Fit the jumper; check the number with 7 > 9 |
| `Receiver: ON - waiting for COM9 (not found or in use)` | Adapter not plugged in, wrong number, or another program has it | Plug it in (the receiver reconnects by itself), check the number, close the other program |
| Messages never arrive, other station says Sent | Different station ID than you typed, or headers on at one end and off at the other | Check `This is STATION n` at the top of both; Settings > 6 the same on both |
| `LNK2019 ... waveInOpen` | Sound library not linked | Use our CMakeLists.txt build, don't create your own project |

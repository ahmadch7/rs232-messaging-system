/*
 * home_station.c  --  CMS Home Station (ESE S3 Project 2)
 *
 * Features
 *   - Main menu (compose/send text, select target, audio broadcast, diagnostics)
 *   - Message header with auto message ID, sender ID, receiver ID, priority 0-7
 *   - Frame builder with CRC-16 (placeholder error detection: swap in your own)
 *   - RS-232 serial layer for Windows and Linux
 *   - Debug path (no comms): frames are hex-dumped instead of sent
 *   - Diagnostics: test record/playback, compression on/off, send binary file
 *
 * Build with the main menu:
 *   gcc -Wall -Wextra -o cms main_menu.c home_station.c
 * Build standalone (home station only):
 *   gcc -Wall -Wextra -DHOME_STATION_STANDALONE -o home_station home_station.c
 *
 * TODO hooks are marked  >>> TODO <<<  (audio API, compression, encryption).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>
#include <time.h>

#ifdef _WIN32
  #include <windows.h>
#else
  #include <fcntl.h>
  #include <unistd.h>
  #include <termios.h>
#endif

/* ------------------------------------------------------------------ */
/* Constants                                                          */
/* ------------------------------------------------------------------ */
#define MAX_TEXT_LEN      140          /* spec: 140 characters      */
#define MAX_PRIORITY      7            /* spec: priority 0-7        */
#define BROADCAST_ID      0xFFFF
#define MAX_PAYLOAD       512          /* bytes per frame              */
#define SYNC0             0xAA
#define SYNC1             0x55
#define MIN_AUDIO_SECS    10           /* spec: k >= 10 seconds     */
#define SAMPLE_RATE       8000         /* Hz, adjust to your design    */

/* Frame types */
enum { TYPE_TEXT = 0, TYPE_AUDIO = 1, TYPE_FILE = 2 };

/* ------------------------------------------------------------------ */
/* Frame layout (all multi-byte fields big-endian on the wire)        */
/*                                                                    */
/*  | SYNC(2) | RX(2) | TX(2) | MSG_ID(2) | PRI(1) | TYPE(1) |        */
/*  | FLAGS(1)| LEN(2)| PAYLOAD(LEN) | CRC16(2) |                     */
/*                                                                    */
/* CRC covers everything after SYNC up to and including PAYLOAD.      */
/* The address field is "deadly if wrong": consider repeating RX or   */
/* adding a separate header CRC / Hamming code later.                 */
/* ------------------------------------------------------------------ */
#define HEADER_LEN  11          /* RX..LEN, excludes SYNC            */
#define FLAG_COMPRESSED  0x01
#define FLAG_ENCRYPTED   0x02

typedef struct {
    uint16_t receiver;
    uint16_t sender;
    uint16_t msg_id;
    uint8_t  priority;
    uint8_t  type;
    uint8_t  flags;
    uint16_t length;
} Header;

/* ------------------------------------------------------------------ */
/* Global station state                                               */
/* ------------------------------------------------------------------ */
typedef struct {
    uint16_t my_id;             /* sender ID                          */
    uint16_t target_id;         /* selected receiving station         */
    uint16_t next_msg_id;       /* auto-generated message identifier  */
    int      compression_on;
    int      debug_no_comms;    /* 1 = hex-dump instead of serial     */
    int      port_open;
    unsigned long frames_sent;
} Station;

static Station st = { 1, 2, 1, 1, 1, 0, 0 };

/* ------------------------------------------------------------------ */
/* Serial port layer                                                  */
/* ------------------------------------------------------------------ */
#ifdef _WIN32
static HANDLE hPort = INVALID_HANDLE_VALUE;

static int serial_open(const char *name, unsigned long baud)
{
    char full[64];
    snprintf(full, sizeof full, "\\\\.\\%s", name);   /* works for COM10+ */
    hPort = CreateFileA(full, GENERIC_READ | GENERIC_WRITE, 0, NULL,
                        OPEN_EXISTING, 0, NULL);
    if (hPort == INVALID_HANDLE_VALUE) return -1;

    DCB dcb;
    memset(&dcb, 0, sizeof dcb);
    dcb.DCBlength = sizeof dcb;
    if (!GetCommState(hPort, &dcb)) return -1;
    dcb.BaudRate = (DWORD)baud;
    dcb.ByteSize = 8;
    dcb.Parity   = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fOutxCtsFlow = FALSE;
    dcb.fRtsControl  = RTS_CONTROL_DISABLE;
    if (!SetCommState(hPort, &dcb)) return -1;

    COMMTIMEOUTS to = {0};
    to.WriteTotalTimeoutConstant = 1000;
    SetCommTimeouts(hPort, &to);
    return 0;
}

static int serial_write(const uint8_t *buf, size_t n)
{
    DWORD wrote = 0;
    if (!WriteFile(hPort, buf, (DWORD)n, &wrote, NULL)) return -1;
    return (int)wrote;
}

static void serial_close(void)
{
    if (hPort != INVALID_HANDLE_VALUE) CloseHandle(hPort);
    hPort = INVALID_HANDLE_VALUE;
}

#else /* Linux */
static int fdPort = -1;

static speed_t baud_to_speed(unsigned long b)
{
    switch (b) {
        case 9600:    return B9600;
        case 19200:   return B19200;
        case 38400:   return B38400;
        case 57600:   return B57600;
        case 115200:  return B115200;
        case 230400:  return B230400;
        default:      return 0;
    }
}

static int serial_open(const char *name, unsigned long baud)
{
    speed_t sp = baud_to_speed(baud);
    if (!sp) return -1;

    fdPort = open(name, O_RDWR | O_NOCTTY);
    if (fdPort < 0) return -1;

    struct termios tio;
    if (tcgetattr(fdPort, &tio) < 0) return -1;
    cfmakeraw(&tio);
    cfsetispeed(&tio, sp);
    cfsetospeed(&tio, sp);
    tio.c_cflag |= (CLOCAL | CREAD);
    tio.c_cflag &= ~(PARENB | CSTOPB | CRTSCTS);
    tio.c_cc[VMIN]  = 0;
    tio.c_cc[VTIME] = 10;
    return tcsetattr(fdPort, TCSANOW, &tio);
}

static int serial_write(const uint8_t *buf, size_t n)
{
    size_t done = 0;
    while (done < n) {
        ssize_t w = write(fdPort, buf + done, n - done);
        if (w < 0) return -1;
        done += (size_t)w;
    }
    tcdrain(fdPort);
    return (int)done;
}

static void serial_close(void)
{
    if (fdPort >= 0) close(fdPort);
    fdPort = -1;
}
#endif

/* ------------------------------------------------------------------ */
/* Helpers: input                                                     */
/* ------------------------------------------------------------------ */
static void read_line(const char *prompt, char *out, size_t size)
{
    printf("%s", prompt);
    fflush(stdout);
    if (!fgets(out, (int)size, stdin)) { out[0] = '\0'; return; }
    size_t n = strlen(out);
    if (n && out[n - 1] == '\n') out[n - 1] = '\0';
    else { int c; while ((c = getchar()) != '\n' && c != EOF) {} } /* flush */
}

/* Reads an integer in [lo, hi]. Re-prompts until valid. */
static long read_int(const char *prompt, long lo, long hi)
{
    char line[64];
    for (;;) {
        read_line(prompt, line, sizeof line);
        char *end;
        long v = strtol(line, &end, 0);       /* base 0 accepts 0x.. hex */
        if (end != line && *end == '\0' && v >= lo && v <= hi) return v;
        printf("  ! Enter a number from %ld to %ld.\n", lo, hi);
    }
}

static void pause_for_enter(void)
{
    char tmp[8];
    read_line("\nPress Enter to continue...", tmp, sizeof tmp);
}

/* ------------------------------------------------------------------ */
/* CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF)                      */
/* >>> TODO <<< replace/upgrade with your team's error detection/     */
/*              correction scheme (e.g. Hamming on header).           */
/* ------------------------------------------------------------------ */
static uint16_t crc16(const uint8_t *d, size_t n)
{
    uint16_t crc = 0xFFFF;
    while (n--) {
        crc ^= (uint16_t)(*d++) << 8;
        for (int i = 0; i < 8; i++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021)
                                 : (uint16_t)(crc << 1);
    }
    return crc;
}

/* ------------------------------------------------------------------ */
/* Optional processing hooks                                          */
/* ------------------------------------------------------------------ */

/* Weak XOR cipher (spec allows XOR or Vigenere). Symmetric. */
static void xor_cipher(uint8_t *buf, size_t n, const char *key)
{
    size_t k = strlen(key);
    if (!k) return;
    for (size_t i = 0; i < n; i++) buf[i] ^= (uint8_t)key[i % k];
}

/* >>> TODO <<< plug in your compression routine (RLE, Huffman, ADPCM...).
 * Must return the compressed length (<= out_max). The receiver detects
 * compression through FLAG_COMPRESSED (add a method byte if you have
 * more than one algorithm).
 * Placeholder: returns 0 = "not available", caller sends uncompressed. */
static size_t compress_buffer(const uint8_t *in, size_t n,
                              uint8_t *out, size_t out_max)
{
    (void)in; (void)n; (void)out; (void)out_max;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Frame build + transmit                                             */
/* ------------------------------------------------------------------ */
static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
}

static size_t build_frame(const Header *h, const uint8_t *payload,
                          uint8_t *out)
{
    size_t i = 0;
    out[i++] = SYNC0;
    out[i++] = SYNC1;
    size_t crc_start = i;

    put16(&out[i], h->receiver); i += 2;
    put16(&out[i], h->sender);   i += 2;
    put16(&out[i], h->msg_id);   i += 2;
    out[i++] = h->priority;
    out[i++] = h->type;
    out[i++] = h->flags;
    put16(&out[i], h->length);   i += 2;

    memcpy(&out[i], payload, h->length);
    i += h->length;

    uint16_t crc = crc16(&out[crc_start], i - crc_start);
    put16(&out[i], crc); i += 2;
    return i;
}

static void hex_dump(const uint8_t *buf, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        printf("%02X ", buf[i]);
        if ((i + 1) % 16 == 0) printf("\n");
    }
    if (n % 16) printf("\n");
}

/* Sends one frame. Returns 0 on success. */
static int send_frame(uint16_t receiver, uint8_t priority, uint8_t type,
                      uint8_t flags, const uint8_t *payload, uint16_t len)
{
    if (len > MAX_PAYLOAD) return -1;

    Header h;
    h.receiver = receiver;
    h.sender   = st.my_id;
    h.msg_id   = st.next_msg_id++;     /* auto-generated message ID */
    h.priority = priority;
    h.type     = type;
    h.flags    = flags;
    h.length   = len;

    uint8_t frame[MAX_PAYLOAD + HEADER_LEN + 4];
    size_t n = build_frame(&h, payload, frame);

    if (st.debug_no_comms || !st.port_open) {
        printf("\n[DEBUG PATH] Frame #%u (%zu bytes) -- not transmitted:\n",
               (unsigned)h.msg_id, n);
        hex_dump(frame, n);
    } else {
        if (serial_write(frame, n) < 0) {
            printf("  ! Serial write failed.\n");
            return -1;
        }
    }
    st.frames_sent++;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Menu actions                                                       */
/* ------------------------------------------------------------------ */
static void show_ids(void)
{
    if (st.target_id == BROADCAST_ID) printf("ALL (broadcast)");
    else printf("%u", (unsigned)st.target_id);
}

static void action_compose_send(void)
{
    char text[MAX_TEXT_LEN + 2];

    printf("\n--- Compose Text Message ---\n");
    printf("Sender ID: %u (from config)\n", (unsigned)st.my_id);
    long rx = read_int("Receiver ID (0-65534, 65535 = all): ", 0, 0xFFFF);
    uint8_t pri = (uint8_t)read_int("Priority (0-7): ", 0, MAX_PRIORITY);

    for (;;) {
        read_line("Message (max 140 chars): ", text, sizeof text);
        size_t n = strlen(text);
        if (n == 0)             { printf("  ! Message is empty.\n"); continue; }
        if (n > MAX_TEXT_LEN)   { printf("  ! Too long (%zu chars).\n", n); continue; }
        break;
    }

    uint8_t buf[MAX_TEXT_LEN + 1];
    uint16_t len = (uint16_t)strlen(text);
    memcpy(buf, text, len);

    /* Optional encryption (weak XOR). */
    uint8_t flags = 0;
    /* >>> TODO <<< enable once the receiver supports it:
     * xor_cipher(buf, len, "KEY"); flags |= FLAG_ENCRYPTED;           */
    (void)xor_cipher;

    if (send_frame((uint16_t)rx, pri, TYPE_TEXT, flags, buf, len) == 0)
        printf("\nSent: ID %u -> %u, priority %u, %u bytes.\n",
               (unsigned)(st.next_msg_id - 1), (unsigned)rx,
               (unsigned)pri, (unsigned)len);
    pause_for_enter();
}

static void action_select_target(void)
{
    printf("\n--- Select Target Station ---\n");
    st.target_id = (uint16_t)read_int(
        "Target station ID (0-65534, 65535 = all stations): ", 0, 0xFFFF);
    printf("Target set to: "); show_ids(); printf("\n");
    pause_for_enter();
}

/* >>> TODO <<< connect these to the provided sound API. */
static int audio_record(int16_t *buf, size_t nsamples)
{
    (void)buf; (void)nsamples;
    return -1;                       /* -1 = not implemented */
}

static int audio_play(const int16_t *buf, size_t nsamples)
{
    (void)buf; (void)nsamples;
    return -1;
}

static void action_audio_broadcast(void)
{
    printf("\n--- Record & Broadcast Audio ---\n");
    int k = (int)read_int("Duration in seconds (>= 10, max 30): ",
                          MIN_AUDIO_SECS, 30);
    size_t ns = (size_t)k * SAMPLE_RATE;
    int16_t *samples = malloc(ns * sizeof *samples);
    if (!samples) { printf("  ! Out of memory.\n"); pause_for_enter(); return; }

    printf("Recording %d s at %d Hz...\n", k, SAMPLE_RATE);
    if (audio_record(samples, ns) != 0) {
        printf("  ! Audio recording not implemented yet (see audio_record).\n");
        free(samples);
        pause_for_enter();
        return;
    }

    const uint8_t *raw = (const uint8_t *)samples;
    size_t rawlen = ns * sizeof *samples;
    uint8_t *tx = (uint8_t *)malloc(rawlen);
    uint8_t flags = 0;
    size_t txlen = rawlen;

    if (tx) {
        memcpy(tx, raw, rawlen);
        if (st.compression_on) {
            size_t c = compress_buffer(raw, rawlen, tx, rawlen);
            if (c > 0) { txlen = c; flags |= FLAG_COMPRESSED; }
        }
    }

    /* Split into frames. */
    size_t sent = 0;
    unsigned frames = 0;
    while (tx && sent < txlen) {
        size_t chunk = txlen - sent;
        if (chunk > MAX_PAYLOAD) chunk = MAX_PAYLOAD;
        if (send_frame(BROADCAST_ID, MAX_PRIORITY, TYPE_AUDIO, flags,
                       tx + sent, (uint16_t)chunk) != 0) break;
        sent += chunk;
        frames++;
    }
    printf("Broadcast: %zu of %zu bytes in %u frames (compression %s).\n",
           sent, txlen, frames, (flags & FLAG_COMPRESSED) ? "ON" : "off");

    free(tx);
    free(samples);
    pause_for_enter();
}

/* ---- Config file --------------------------------------------------- */
/* cms.cfg format (one key=value per line, # starts a comment):
 *     station_id=3
 *     com_port=COM4
 *     baud=115200
 *     fortune_file=fortunes.txt
 */
typedef struct {
    char          path[128];
    char          com_port[64];
    char          fortune_file[128];
    unsigned long baud;
    int           found;            /* 1 if the file was read */
} Config;

static Config cfg = { "cms.cfg", "", "fortunes.txt", 9600, 0 };

static char *trim(char *t)
{
    while (isspace((unsigned char)*t)) t++;
    char *e = t + strlen(t);
    while (e > t && isspace((unsigned char)e[-1])) *--e = '\0';
    return t;
}

static void config_load(void)
{
    FILE *f = fopen(cfg.path, "r");
    cfg.found = (f != NULL);
    if (!f) return;

    char line[256];
    while (fgets(line, sizeof line, f)) {
        char *l = trim(line);
        if (*l == '#' || *l == '\0') continue;
        char *eq = strchr(l, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = trim(l), *val = trim(eq + 1);

        if (!strcmp(key, "station_id")) {
            long v = strtol(val, NULL, 0);
            if (v >= 0 && v <= 0xFFFE) st.my_id = (uint16_t)v;
        } else if (!strcmp(key, "com_port")) {
            snprintf(cfg.com_port, sizeof cfg.com_port, "%s", val);
        } else if (!strcmp(key, "baud")) {
            long v = strtol(val, NULL, 10);
            if (v > 0) cfg.baud = (unsigned long)v;
        } else if (!strcmp(key, "fortune_file")) {
            snprintf(cfg.fortune_file, sizeof cfg.fortune_file, "%s", val);
        }
    }
    fclose(f);
}

static void diag_show_config(void)
{
    printf("\n--- Configuration ---\n");
    printf("  Config file  : %s (%s)\n", cfg.path,
           cfg.found ? "loaded" : "NOT FOUND - using defaults");
    printf("  Station ID   : %u\n", (unsigned)st.my_id);
    printf("  COM port     : %s\n", cfg.com_port[0] ? cfg.com_port : "(not set)");
    printf("  Baud rate    : %lu\n", cfg.baud);
    printf("  Fortune file : %s\n", cfg.fortune_file);
    printf("  Target       : "); show_ids(); printf("\n");
    printf("  Link         : %s\n", st.debug_no_comms ? "DEBUG"
                                   : (st.port_open ? "RS-232" : "CLOSED"));
    pause_for_enter();
}

/* ---- Fortune cookie ------------------------------------------------ */
/* Picks one random non-blank line from the fortune file (reservoir
 * sampling, so the file is read once and never stored in memory). */
static void diag_fortune_cookie(void)
{
    printf("\n--- Fortune Cookie ---\n");
    FILE *f = fopen(cfg.fortune_file, "r");
    if (!f) {
        printf("  ! Cannot open '%s'.\n", cfg.fortune_file);
        pause_for_enter();
        return;
    }

    char line[256], pick[256] = "";
    int n = 0;
    while (fgets(line, sizeof line, f)) {
        char *l = trim(line);
        if (*l == '\0') continue;
        n++;
        if (rand() % n == 0) snprintf(pick, sizeof pick, "%s", l);
    }
    fclose(f);

    if (n == 0) {
        printf("  ! '%s' has no fortunes.\n", cfg.fortune_file);
        pause_for_enter();
        return;
    }

    size_t len = strlen(pick);
    if (len > MAX_TEXT_LEN) len = MAX_TEXT_LEN;     /* spec: 140 chars */
    printf("  Your fortune: %.*s\n", (int)len, pick);

    if (send_frame(st.target_id, 1, TYPE_TEXT, 0,
                   (const uint8_t *)pick, (uint16_t)len) == 0) {
        printf("  Sent to ");
        show_ids();
        printf(".\n");
    }
    pause_for_enter();
}

/* ---- Diagnostics -------------------------------------------------- */
static void diag_record_playback(void)
{
    printf("\n--- Test Record / Playback (3 s) ---\n");
    size_t ns = 3 * SAMPLE_RATE;
    int16_t *s = malloc(ns * sizeof *s);
    if (!s) return;
    if (audio_record(s, ns) == 0 && audio_play(s, ns) == 0)
        printf("Record/playback OK.\n");
    else
        printf("  ! Audio functions not implemented yet.\n");
    free(s);
    pause_for_enter();
}

static void diag_toggle_compression(void)
{
    st.compression_on = !st.compression_on;
    printf("\nCompression is now %s.\n", st.compression_on ? "ON" : "OFF");
    pause_for_enter();
}

static void diag_send_file(void)
{
    char path[256];
    printf("\n--- Send Binary File ---\n");
    read_line("File path: ", path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) { printf("  ! Cannot open file.\n"); pause_for_enter(); return; }

    uint8_t buf[MAX_PAYLOAD];
    size_t n, total = 0;
    unsigned frames = 0;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        if (send_frame(st.target_id, 0, TYPE_FILE, 0, buf, (uint16_t)n) != 0)
            break;
        total += n;
        frames++;
    }
    fclose(f);
    printf("Sent %zu bytes in %u frames to ", total, frames);
    show_ids();
    printf(".\n");
    pause_for_enter();
}

static void diag_toggle_debug(void)
{
    st.debug_no_comms = !st.debug_no_comms;
    printf("\nDebug path (no comms) is now %s.\n",
           st.debug_no_comms ? "ON" : "OFF");
    if (!st.debug_no_comms && !st.port_open)
        printf("  Note: no serial port is open, frames will still be dumped.\n");
    pause_for_enter();
}

static void diag_test_pattern(void)
{
    printf("\n--- Send Test Pattern ---\n");
    uint8_t pat[64];
    for (int i = 0; i < 64; i++) pat[i] = (uint8_t)i;
    send_frame(st.target_id, 0, TYPE_FILE, 0, pat, sizeof pat);
    pause_for_enter();
}

static void menu_diagnostics(void)
{
    for (;;) {
        printf("\n+----------- DIAGNOSTICS ------------+\n");
        printf("| 1. Test record / playback          |\n");
        printf("| 2. Toggle compression  (now %-3s)   |\n",
               st.compression_on ? "ON" : "OFF");
        printf("| 3. Send binary file                |\n");
        printf("| 4. Send 64-byte test pattern       |\n");
        printf("| 5. Toggle debug path   (now %-3s)   |\n",
               st.debug_no_comms ? "ON" : "OFF");
        printf("| 6. Send fortune cookie             |\n");
        printf("| 7. Show config file                |\n");
        printf("| 0. Back                            |\n");
        printf("+------------------------------------+\n");
        switch (read_int("Choice: ", 0, 7)) {
            case 1: diag_record_playback();   break;
            case 2: diag_toggle_compression();break;
            case 3: diag_send_file();         break;
            case 4: diag_test_pattern();      break;
            case 5: diag_toggle_debug();      break;
            case 6: diag_fortune_cookie();    break;
            case 7: diag_show_config();       break;
            case 0: return;
        }
    }
}

/* ---- Serial setup ------------------------------------------------- */
static void action_open_port(void)
{
    char name[64], in[64];
    printf("\n--- Open Serial Port ---\n");
#ifdef _WIN32
    printf("Port name (e.g. COM3)");
#else
    printf("Port name (e.g. /dev/ttyUSB0)");
#endif
    if (cfg.com_port[0]) printf(" [%s]", cfg.com_port);
    read_line(": ", name, sizeof name);
    if (name[0] == '\0') snprintf(name, sizeof name, "%s", cfg.com_port);
    if (name[0] == '\0') { printf("  ! No port given.\n"); pause_for_enter(); return; }

    long baud = (long)cfg.baud;
    char prompt[64];
    snprintf(prompt, sizeof prompt, "Baud rate [%lu]: ", cfg.baud);
    for (;;) {
        read_line(prompt, in, sizeof in);
        if (in[0] == '\0') break;                      /* keep default */
        char *end;
        long v = strtol(in, &end, 10);
        if (*end == '\0' && v >= 9600 && v <= 230400) { baud = v; break; }
        printf("  ! Enter 9600 to 230400, or press Enter.\n");
    }

    if (st.port_open) { serial_close(); st.port_open = 0; }
    if (serial_open(name, (unsigned long)baud) == 0) {
        st.port_open = 1;
        st.debug_no_comms = 0;
        printf("Opened %s at %ld baud.\n", name, baud);
    } else {
        printf("  ! Could not open %s.\n", name);
    }
    pause_for_enter();
}

/* ---- Main menu ---------------------------------------------------- */
static void print_home_menu(void)
{
    printf("\n");
    printf("+==================================================+\n");
    printf("|        CODED MESSAGING SYSTEM - HOME STATION     |\n");
    printf("+==================================================+\n");
    printf("| My ID: %-5u   Target: ", (unsigned)st.my_id);
    if (st.target_id == BROADCAST_ID) printf("%-5s", "ALL");
    else printf("%-5u", (unsigned)st.target_id);
    printf("   Link: %-9s   |\n",
           st.debug_no_comms ? "DEBUG" : (st.port_open ? "RS-232" : "CLOSED"));
    printf("| Frames sent: %-6lu   Compression: %-3s           |\n",
           st.frames_sent, st.compression_on ? "ON" : "OFF");
    printf("+--------------------------------------------------+\n");
    printf("| 1. Compose & send text message                   |\n");
    printf("| 2. Select target station                         |\n");
    printf("| 3. Record & broadcast audio                      |\n");
    printf("| 4. Open serial port                              |\n");
    printf("| 5. Diagnostics                                   |\n");
    printf("| 0. Back to main menu                             |\n");
    printf("+==================================================+\n");
}

/* ---- Public interface used by main_menu.c --------------------------- */
const char *home_station_link_text(void)
{
    return st.debug_no_comms ? "DEBUG" : (st.port_open ? "RS-232" : "CLOSED");
}

void home_station_shutdown(void)
{
    if (st.port_open) { serial_close(); st.port_open = 0; }
}

void home_station_menu(void)
{
    static int inited = 0;
    if (!inited) {
        srand((unsigned)time(NULL));
        config_load();
        inited = 1;
    }
    for (;;) {
        print_home_menu();
        switch (read_int("Choice: ", 0, 5)) {
            case 1: action_compose_send();    break;
            case 2: action_select_target();   break;
            case 3: action_audio_broadcast(); break;
            case 4: action_open_port();       break;
            case 5: menu_diagnostics();       break;
            case 0: return;
        }
    }
}

#ifdef HOME_STATION_STANDALONE
int main(void)
{
    home_station_menu();
    home_station_shutdown();
    return 0;
}
#endif

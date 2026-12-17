/*
 * phonebook.cpp -- sender phonebook as a binary search tree (CMS, ESE S3 Proj 2)
 * Owner: Aaron (BST, file format). Dec 5, Ahmad: public functions adapted to the repo's
 * phonebook.h (record with a time, print, count, snapshot for the window, bool save/load) and
 * a lock, because the background receiver thread and the window both use the tree.
 *
 *   key      : sender ID (uint16_t)
 *   per node : message count, date/time of the most recent message
 *   persists : C:\myfiles\phonebook.dat  (override with -DPHONEBOOK_PATH="...")
 *
 * The tree is not self-balancing; with at most 65,536 possible IDs that is
 * fine for the demo.
 */
#include "data/phonebook.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#ifdef _WIN32
  #include <windows.h>
  #include <direct.h>
  #define MKDIR(p) _mkdir(p)
#else
  #include <sys/stat.h>
  #define MKDIR(p) mkdir((p), 0777)
#endif

#ifndef PHONEBOOK_PATH
  #define PHONEBOOK_PATH PHONEBOOK_FILE          /* C:\\myfiles\\phonebook.dat, from phonebook.h */
#endif

/* 1 = save after every phonebook_record() so the file is always current
 * (the receiver only has to call phonebook_record). 0 = save manually. */
#ifndef PHONEBOOK_AUTOSAVE
  #define PHONEBOOK_AUTOSAVE 0                   /* 0: the receiver already calls phonebook_save() */
#endif

namespace {

struct Node {
    uint16_t id;
    uint32_t count;
    int64_t  last;            /* time_t as 64-bit so the file format is fixed */
    Node    *left;
    Node    *right;
};

Node *root   = nullptr;
int   n_keys = 0;
bool  loaded = false;         /* lazy load done? */

const char   kMagic[4] = { 'P', 'B', 'K', '1' };

/* The receiver thread adds senders while the window may be printing the tree: one lock. */
CRITICAL_SECTION g_lock;
struct LockInit { LockInit() { InitializeCriticalSection(&g_lock); } } g_lockInit;
struct Guard { Guard() { EnterCriticalSection(&g_lock); } ~Guard() { LeaveCriticalSection(&g_lock); } };

int load_unlocked();
int save_unlocked();

/* In-order copy for the window version */
void copy_inorder(const Node *n, PhonebookEntry *out, int max, int *k)
{
    if (!n || *k >= max) return;
    copy_inorder(n->left, out, max, k);
    if (*k < max) {
        PhonebookEntry *e = &out[(*k)++];
        e->id = n->id;
        e->name[0] = '\0';
        e->count = n->count;
        e->last = static_cast<time_t>(n->last);
    }
    copy_inorder(n->right, out, max, k);
}

Node *make_node(uint16_t id, uint32_t count, int64_t last)
{
    Node *n = static_cast<Node *>(std::malloc(sizeof *n));
    if (!n) return nullptr;
    n->id = id; n->count = count; n->last = last;
    n->left = n->right = nullptr;
    return n;
}

/* Insert, or update if the ID exists. add = how much to add to the count
 * when the node already exists (0 while loading from file). */
bool insert(uint16_t id, uint32_t count, int64_t last, bool update_existing)
{
    Node **link = &root;
    while (*link) {
        Node *p = *link;
        if (id == p->id) {
            if (update_existing) { p->count += count; p->last = last; }
            return true;
        }
        link = (id < p->id) ? &p->left : &p->right;
    }
    *link = make_node(id, count, last);
    if (!*link) return false;
    n_keys++;
    return true;
}

void free_tree(Node *n)
{
    if (!n) return;
    free_tree(n->left);
    free_tree(n->right);
    std::free(n);
}

void print_inorder(const Node *n)
{
    if (!n) return;
    print_inorder(n->left);

    char when[32] = "?";
    time_t t = static_cast<time_t>(n->last);
    std::tm *lt = std::localtime(&t);
    if (lt) std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", lt);
    std::printf(" %-6u | %-8u | %s\n", (unsigned)n->id, (unsigned)n->count, when);

    print_inorder(n->right);
}

/* Pre-order write: reloading in this order rebuilds the same tree shape
 * (an in-order write would reload as a linked list). */
bool write_preorder(std::FILE *f, const Node *n)
{
    if (!n) return true;
    if (std::fwrite(&n->id,    sizeof n->id,    1, f) != 1) return false;
    if (std::fwrite(&n->count, sizeof n->count, 1, f) != 1) return false;
    if (std::fwrite(&n->last,  sizeof n->last,  1, f) != 1) return false;
    return write_preorder(f, n->left) && write_preorder(f, n->right);
}

/* Creates the folder part of PHONEBOOK_PATH (one level, e.g. C:\myfiles). */
void ensure_folder()
{
    char dir[260];
    std::snprintf(dir, sizeof dir, "%s", PHONEBOOK_PATH);
    char *slash = std::strrchr(dir, '\\');
    char *fwd   = std::strrchr(dir, '/');
    if (fwd > slash) slash = fwd;
    if (slash) { *slash = '\0'; MKDIR(dir); }   /* fails harmlessly if it exists */
}

void ensure_loaded()
{
    if (!loaded) { loaded = true; load_unlocked(); }
}

} // namespace

/* ------------------------------------------------------------------ */
/* Public interface (declared in data/phonebook.h)                     */
/* ------------------------------------------------------------------ */
void phonebook_record(uint16_t sender_id, time_t when)
{
    Guard g;
    ensure_loaded();
    insert(sender_id, 1, static_cast<int64_t>(when ? when : std::time(nullptr)), true);
#if PHONEBOOK_AUTOSAVE
    static bool warned = false;
    if (save_unlocked() != 0 && !warned) {
        warned = true;
        std::fprintf(stderr, "phonebook: cannot save to %s\n", PHONEBOOK_PATH);
    }
#endif
}

void phonebook_print(void)
{
    Guard g;
    ensure_loaded();
    if (!root) { std::printf("  Phonebook is empty: no messages received yet.\n"); return; }
    std::printf(" Sender | Messages | Last message\n");
    std::printf("--------+----------+---------------------\n");
    print_inorder(root);
    std::printf("\n%d sender(s). Saved in %s\n", n_keys, PHONEBOOK_PATH);
}

int phonebook_count(void)
{
    Guard g;
    ensure_loaded();
    return n_keys;
}

int phonebook_snapshot(PhonebookEntry *out, int max)
{
    Guard g;
    ensure_loaded();
    int k = 0;
    copy_inorder(root, out, max, &k);
    return k;
}

bool phonebook_save(void) { Guard g; return save_unlocked() == 0; }
bool phonebook_load(void) { Guard g; return load_unlocked() == 0; }

namespace {

int save_unlocked()
{
    ensure_folder();
    std::FILE *f = std::fopen(PHONEBOOK_PATH, "wb");
    if (!f) return -1;

    uint32_t n = static_cast<uint32_t>(n_keys);
    bool ok = std::fwrite(kMagic, 1, sizeof kMagic, f) == sizeof kMagic
           && std::fwrite(&n, sizeof n, 1, f) == 1
           && write_preorder(f, root);
    if (std::fclose(f) != 0) ok = false;
    return ok ? 0 : -1;
}

int load_unlocked()
{
    loaded = true;                                 /* avoid recursion */
    std::FILE *f = std::fopen(PHONEBOOK_PATH, "rb");
    if (!f) return -1;

    char magic[4];
    uint32_t n = 0;
    if (std::fread(magic, 1, 4, f) != 4 || std::memcmp(magic, kMagic, 4) != 0 ||
        std::fread(&n, sizeof n, 1, f) != 1) {
        std::fclose(f);
        return -1;
    }

    free_tree(root); root = nullptr; n_keys = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint16_t id; uint32_t count; int64_t last;
        if (std::fread(&id,    sizeof id,    1, f) != 1 ||
            std::fread(&count, sizeof count, 1, f) != 1 ||
            std::fread(&last,  sizeof last,  1, f) != 1) {
            std::fclose(f);
            free_tree(root); root = nullptr; n_keys = 0;   /* corrupt file: start clean */
            return -1;
        }
        insert(id, count, last, false);
    }
    std::fclose(f);
    return 0;
}

} // namespace

/* About lines storage. See aboutlines.h. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aboutlines.h"

typedef struct ent {
    unsigned long long size, mtime;
    unsigned seq;
    bool dead;
    char *dir, *name, *text;   /* three strings in one allocation, starting at dir */
} ent;

static struct { ent *e; int n, cap; bool loaded, off, sorted; unsigned seq; } S;   /* no initializer: it stays out of the exe file */

static int cmp_key(const char *d1, const char *n1, const char *d2, const char *n2) {
    int c = _stricmp(d1, d2);
    return c ? c : _stricmp(n1, n2);
}
static int cmp_ent(const void *a, const void *b) { const ent *x = a, *y = b; return cmp_key(x->dir, x->name, y->dir, y->name); }
static int cmp_seq(const void *a, const void *b) { const ent *x = a, *y = b; return x->seq < y->seq ? -1 : x->seq > y->seq; }

static bool file_path(wchar_t *out, size_t cap, const wchar_t *name) {
    wchar_t root[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"APPDATA", root, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    _snwprintf(out, cap, L"%ls\\dio-file-manager\\%ls", root, name);
    out[cap - 1] = 0;
    return true;
}

size_t al_clean_text(const char *in, char *out, size_t cap) {
    size_t n = 0, lim = cap - 1 < AL_TEXT_MAX ? cap - 1 : AL_TEXT_MAX;
    const unsigned char *c = (const unsigned char *)in;
    for (; *c && *c != 10 && *c != 13; c++) {
        /* U+202A..202E and U+2066..2069 turn the text around: never kept */
        if (c[0] == 0xE2 && ((c[1] == 0x80 && c[2] >= 0xAA && c[2] <= 0xAE) || (c[1] == 0x81 && c[2] >= 0xA6 && c[2] <= 0xA9))) { c += 2; continue; }
        if (n + 1 > lim) break;
        out[n++] = *c < 32 ? ' ' : (char)*c;
    }
    if ((*c & 0xC0) == 0x80) {   /* cut inside a character: back to its start */
        while (n && ((unsigned char)out[n - 1] & 0xC0) == 0x80) n--;
        if (n) n--;
    }
    while (n && out[n - 1] == ' ') n--;
    size_t s = 0;
    while (s < n && out[s] == ' ') s++;
    memmove(out, out + s, n - s);
    n -= s;
    out[n] = 0;
    return n;
}

static void add(const char *dir, const char *name, unsigned long long size, unsigned long long mtime, const char *text, unsigned seq) {
    if (S.n == S.cap) {
        int nc = S.cap ? S.cap * 2 : 256;
        ent *ne = realloc(S.e, (size_t)nc * sizeof *ne);
        if (!ne) return;
        S.e = ne; S.cap = nc;
    }
    size_t dl = strlen(dir) + 1, nl = strlen(name) + 1, tl = strlen(text) + 1;
    char *b = malloc(dl + nl + tl);
    if (!b) return;
    ent *e = &S.e[S.n++];
    memcpy(b, dir, dl); memcpy(b + dl, name, nl); memcpy(b + dl + nl, text, tl);
    *e = (ent){ size, mtime, seq, false, b, b + dl, b + dl + nl };
    S.sorted = false;
}

static void load(void) {
    if (S.loaded) return;
    S.loaded = true;
    wchar_t p[MAX_PATH];
    FILE *f = NULL;
    if (!file_path(p, MAX_PATH, L"aboutlines.txt") || _wfopen_s(&f, p, L"rb") || !f) return;
    static char line[1024];
    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (!strcmp(line, "#off")) { S.off = true; continue; }
        char *t[4];
        unsigned long long size = strtoull(line, &t[0], 10);
        if (*t[0] != '\t') continue;
        unsigned long long mtime = strtoull(t[0] + 1, &t[1], 10);
        if (*t[1] != '\t') continue;
        char *dir = t[1] + 1, *nm = strchr(dir, '\t');
        if (!nm) continue;
        *nm++ = 0;
        char *tx = strchr(nm, '\t');
        if (!tx) continue;
        *tx++ = 0;
        char clean[AL_TEXT_MAX + 4];   /* a damaged or edited file gets the same cleaning as a new line */
        if (*dir && *nm && *tx && al_clean_text(tx, clean, sizeof clean)) add(dir, nm, size, mtime, clean, ++S.seq);
    }
    fclose(f);
}

static void sort(void) {
    if (!S.sorted) { qsort(S.e, (size_t)S.n, sizeof *S.e, cmp_ent); S.sorted = true; }
}

static ent *lookup(const char *dir, const char *name) {
    load(); sort();
    int lo = 0, hi = S.n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2, c = cmp_key(dir, name, S.e[mid].dir, S.e[mid].name);
        if (!c) return &S.e[mid];
        if (c < 0) hi = mid - 1; else lo = mid + 1;
    }
    return NULL;
}

const char *al_find(const char *dir, const char *name, unsigned long long size, unsigned long long mtime) {
    ent *e = lookup(dir, name);
    return e && !e->dead && e->size == size && e->mtime == mtime ? e->text : NULL;
}

bool al_put(const char *dir, const char *name, unsigned long long size, unsigned long long mtime, const char *text) {
    char t[AL_TEXT_MAX + 4];
    if (!dir[0] || !name[0] || strpbrk(dir, "\t\r\n") || strpbrk(name, "\t\r\n") || !al_clean_text(text, t, sizeof t)) return false;
    ent *e = lookup(dir, name);
    if (e) {   /* the same file: the new line replaces it (the old strings go once the new ones are made) */
        ent old = *e;
        S.n--;   /* add() appends; put the old slot back below */
        S.e[e - S.e] = S.e[S.n];
        free(old.dir);
        S.sorted = false;
    }
    add(dir, name, size, mtime, t, ++S.seq);
    return true;
}

int al_count_dir(const char *dir) {
    int k = 0;
    load();
    for (int i = 0; i < S.n; i++) if (!S.e[i].dead && !_stricmp(S.e[i].dir, dir)) k++;
    return k;
}

static int mark(const char *dir, bool from, bool to) {
    int k = 0;
    load();
    for (int i = 0; i < S.n; i++) if (S.e[i].dead == from && !_stricmp(S.e[i].dir, dir)) { S.e[i].dead = to; k++; }
    if (k) al_save();
    return k;
}
int al_clear_dir(const char *dir) {   /* a new clear forgets what an earlier one kept for Undo */
    load();
    for (int i = 0; i < S.n;) {
        if (S.e[i].dead && !_stricmp(S.e[i].dir, dir)) { free(S.e[i].dir); S.e[i] = S.e[--S.n]; S.sorted = false; } else i++;
    }
    return mark(dir, false, true);
}
int al_restore_dir(const char *dir) { return mark(dir, true, false); }

bool al_off(void) { load(); return S.off; }
void al_set_off(bool off) { load(); if (S.off != off) { S.off = off; al_save(); } }

bool al_save(void) {
    wchar_t p[MAX_PATH], tmp[MAX_PATH], dir[MAX_PATH];
    load();
    if (!file_path(p, MAX_PATH, L"aboutlines.txt") || !file_path(tmp, MAX_PATH, L"aboutlines.tmp") || !file_path(dir, MAX_PATH, L"")) return false;
    int live = 0;
    for (int i = 0; i < S.n; i++) live += !S.e[i].dead;
    if (live > AL_ENTRIES_MAX) {   /* the oldest go */
        qsort(S.e, (size_t)S.n, sizeof *S.e, cmp_seq);
        int drop = live - AL_ENTRIES_MAX;
        int w = 0;
        for (int i = 0; i < S.n; i++) {
            if (!S.e[i].dead && drop > 0) { free(S.e[i].dir); drop--; continue; }
            S.e[w++] = S.e[i];
        }
        S.n = w; S.sorted = false;
    }
    CreateDirectoryW(dir, NULL);
    FILE *f = NULL;
    if (_wfopen_s(&f, tmp, L"wb") || !f) return false;
    if (S.off) fputs("#off\n", f);
    for (int i = 0; i < S.n; i++) if (!S.e[i].dead)
        fprintf(f, "%llu\t%llu\t%s\t%s\t%s\n", S.e[i].size, S.e[i].mtime, S.e[i].dir, S.e[i].name, S.e[i].text);
    bool ok = !ferror(f);
    ok = fclose(f) == 0 && ok;
    return ok && MoveFileExW(tmp, p, MOVEFILE_REPLACE_EXISTING);
}

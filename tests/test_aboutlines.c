/* Console checks of the About lines store (src/aboutlines.c): a line belongs to folder, name, size and time; a changed file
 * loses it; the text is made safe (one line, no direction marks, 160 bytes at a character edge); the file is written and read
 * back, also Persian; clear and Undo; the 3000 cap drops the oldest; the file stays small and stays in the sandbox APPDATA.
 * No window, no agent. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aboutlines.h"

#ifndef DFM_TEST_WORK
#define DFM_TEST_WORK ".agent-work\\console"
#endif

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } else printf("ok   %s\n", #c); } while (0)

#define PAPERS "C:\\Papers"

static void keyed(void) {
    CHECK(al_put(PAPERS, "a.pdf", 100, 7, "Bank statement for October"), "put");
    CHECK(al_find(PAPERS, "a.pdf", 100, 7) && !strcmp(al_find("c:\\papers", "A.PDF", 100, 7), "Bank statement for October"), "found, case-blind like Windows");
    CHECK(!al_find(PAPERS, "a.pdf", 101, 7), "another size: no line");
    CHECK(!al_find(PAPERS, "a.pdf", 100, 8), "another time: no line");
    CHECK(!al_find("C:\\Other", "a.pdf", 100, 7), "another folder: no line");
    CHECK(al_put(PAPERS, "a.pdf", 101, 9, "Changed file") && !al_find(PAPERS, "a.pdf", 100, 7) && al_find(PAPERS, "a.pdf", 101, 9), "the same file again replaces its line");
    CHECK(al_count_dir(PAPERS) == 1, "still one line: %d", al_count_dir(PAPERS));
}

static void safe_text(void) {
    char o[400];
    CHECK(al_clean_text("Line one\nline two", o, sizeof o) == 8 && !strcmp(o, "Line one"), "first line only: %s", o);
    CHECK(al_clean_text("  tab\tinside \xE2\x80\xAE" "gnp.exe ", o, sizeof o) && !strstr(o, "\xE2\x80\xAE") && !strchr(o, '\t'), "controls and direction marks gone: %s", o);
    char big[600];
    memset(big, 'a', sizeof big); big[599] = 0;
    CHECK(al_clean_text(big, o, sizeof o) == AL_TEXT_MAX, "cut at the limit");
    char fa[600] = "";
    for (int i = 0; i < 100; i++) strcat(fa, "\xD8\xB3");   /* 200 bytes of Persian */
    size_t n = al_clean_text(fa, o, sizeof o);
    CHECK(n <= AL_TEXT_MAX && n % 2 == 0, "cut at a character edge: %zu", n);
    CHECK(!al_put("C:\\X", "n.txt", 1, 1, "   \n"), "an empty answer is no line");
    CHECK(!al_put("C:\\X", "bad\tname", 1, 1, "x"), "a tab in a name is refused");
}

static void app_file(wchar_t *p) {
    wchar_t root[MAX_PATH];
    GetEnvironmentVariableW(L"APPDATA", root, MAX_PATH);
    _snwprintf(p, MAX_PATH, L"%ls\\dio-file-manager\\aboutlines.txt", root);
}

static void saved(void) {
    CHECK(al_put(PAPERS, "\xD9\xBE\xD8\xA7\xD8\xB3\xD9\xBE\xD9\x88\xD8\xB1\xD8\xAA.jpg", 5, 6, "\xD8\xA7\xD8\xB3\xDA\xA9\xD9\x86 \xD9\xBE\xD8\xA7\xD8\xB3\xD9\xBE\xD9\x88\xD8\xB1\xD8\xAA"), "persian put");
    CHECK(al_save(), "saved");
    wchar_t p[MAX_PATH];
    app_file(p);
    WIN32_FILE_ATTRIBUTE_DATA d;
    CHECK(GetFileAttributesExW(p, GetFileExInfoStandard, &d) && d.nFileSizeLow > 50 && d.nFileSizeLow < 400, "small file");
    CHECK(al_clear_dir(PAPERS) == 2 && !al_find(PAPERS, "a.pdf", 101, 9) && al_count_dir(PAPERS) == 0, "clear hides");
    CHECK(al_restore_dir(PAPERS) == 2 && al_find(PAPERS, "a.pdf", 101, 9), "Undo brings them back");
    al_set_off(true);
    CHECK(al_off(), "off");
    al_set_off(false);
}

static void cap(void) {
    char nm[32];
    for (int i = 0; i < AL_ENTRIES_MAX + 200; i++) { snprintf(nm, sizeof nm, "f%d.txt", i); al_put("C:\\Big", nm, (unsigned)i, 1, "A line about the file that is some words long"); }
    al_save();
    CHECK(al_count_dir("C:\\Big") <= AL_ENTRIES_MAX, "capped: %d", al_count_dir("C:\\Big"));
    CHECK(!al_find("C:\\Big", "f0.txt", 0, 1) && al_find("C:\\Big", "f3199.txt", 3199, 1), "the oldest went, the newest stays");
    wchar_t p[MAX_PATH];
    app_file(p);
    WIN32_FILE_ATTRIBUTE_DATA d;
    GetFileAttributesExW(p, GetFileExInfoStandard, &d);
    printf("file: %lu bytes with up to %d entries\n", d.nFileSizeLow, AL_ENTRIES_MAX);
    CHECK(d.nFileSizeLow < 1048576, "file under 1 MB");
}

static void hostile_file(void) {   /* before the first load: a damaged or edited file gets the same cleaning as a new line */
    wchar_t p[MAX_PATH], d[MAX_PATH];
    app_file(p);
    _snwprintf(d, MAX_PATH, L"%.*ls", (int)(wcsrchr(p, L'\\') - p), p);
    CreateDirectoryW(d, NULL);
    FILE *f = _wfopen(p, L"wb");
    fprintf(f, "5\t6\tC:\\Hostile\tbad.txt\t");
    fputs("\xE2\x80\xAEreversed", f);
    for (int i = 0; i < 250; i++) fputc('x', f);
    fputs("\n", f);
    fclose(f);
    const char *t = al_find("C:\\Hostile", "bad.txt", 5, 6);
    CHECK(t && !strstr(t, "\xE2\x80\xAE") && strlen(t) <= AL_TEXT_MAX, "a loaded line is cleaned: %u bytes", t ? (unsigned)strlen(t) : 0);
}

static void undo_scope(void) {   /* Undo brings back only the last clear's lines */
    CHECK(al_put("C:\\Two", "a.txt", 1, 1, "A") && al_put("C:\\Two", "b.txt", 1, 1, "B"), "two lines");
    CHECK(al_clear_dir("C:\\Two") == 2, "first clear");
    CHECK(al_put("C:\\Two", "a.txt", 1, 1, "A again"), "A written again");
    CHECK(al_clear_dir("C:\\Two") == 1, "second clear takes only A");
    CHECK(al_restore_dir("C:\\Two") == 1 && al_find("C:\\Two", "a.txt", 1, 1) && !al_find("C:\\Two", "b.txt", 1, 1), "Undo brings back A only");
}

int main(void) {
    char dir[MAX_PATH];
    snprintf(dir, sizeof dir, "%s\\aboutlines-%lu", DFM_TEST_WORK, GetCurrentProcessId());
    CreateDirectoryA(DFM_TEST_WORK, NULL);
    CreateDirectoryA(dir, NULL);
    SetEnvironmentVariableA("APPDATA", dir);   /* never the real one */
    hostile_file(); keyed(); safe_text(); saved(); undo_scope(); cap();
    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}

/* Console checks of the agent base (src/agent.c): what a coding agent's answer may do to a file name (illegal characters,
 * device names, a path smuggled into a name, the extension kept, a name the same as the old one), reading the answer
 * (fences, chatter, a cut-off answer, \u escapes, Persian), which names count as machine-made, the prompt carrying the
 * start of a Persian text file, and the process runner: a big prompt and a big answer through the pipes without a
 * deadlock, Cancel and the timeout ending the process, a missing program failing. The runner uses findstr as the stand-in
 * agent (it copies its input to its output); the choice file goes to a sandbox APPDATA, never the real one. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "agent.h"

#ifndef DFM_TEST_WORK
#define DFM_TEST_WORK ".agent-work\\console"
#endif

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } else printf("ok   %s\n", #c); } while (0)

static bool clean(const char *old, const char *sug, char *out) { return agent_clean_name(old, sug, out, 300); }

static void names_cleaned(void) {
    char o[300];
    CHECK(clean("IMG_1.jpg", "Beach holiday.jpg", o) && !strcmp(o, "Beach holiday.jpg"), "plain name: %s", o);
    CHECK(clean("IMG_1.jpg", "Beach holiday", o) && !strcmp(o, "Beach holiday.jpg"), "the old extension is kept: %s", o);
    CHECK(clean("IMG_1.jpg", "Beach holiday.png", o) && !strcmp(o + strlen(o) - 4, ".jpg"), "a changed extension goes back: %s", o);
    CHECK(clean("IMG_1.jpg", "Trip: \"Rome\" <1> | what?*.jpg", o) && !strpbrk(o, "\\/:*?\"<>|"), "illegal characters gone: %s", o);
    CHECK(clean("IMG_1.jpg", "..\\..\\evil\\Trip.jpg", o) && !strpbrk(o, "\\/") && strcmp(o, "..") != 0, "a path becomes a leaf: %s", o);
    CHECK(clean("IMG_1.jpg", "C:\\Windows\\win.ini", o) && !strpbrk(o, "\\/:"), "a drive path becomes a leaf: %s", o);
    CHECK(clean("IMG_1.jpg", "CON.jpg", o) && _stricmp(o, "CON.jpg") != 0, "a device name is avoided: %s", o);
    CHECK(clean("IMG_1.jpg", "nul", o) && _stricmp(o, "nul.jpg") != 0, "a device name without extension: %s", o);
    CHECK(clean("IMG_1.jpg", "Holiday . .jpg", o) && o[strlen(o) - 5] != ' ' && o[strlen(o) - 5] != '.', "trailing dots and spaces before the extension: %s", o);
    CHECK(!clean("IMG_1.jpg", "IMG_1.jpg", o), "the same name is no suggestion");
    CHECK(!clean("IMG_1.jpg", "", o), "an empty name is no suggestion");
    CHECK(!clean("IMG_1.jpg", " . ", o) && !clean("IMG_1.jpg", "///", o), "a name of nothing is no suggestion");
    char big[800];
    memset(big, 'a', sizeof big - 1); big[sizeof big - 1] = 0;
    CHECK(clean("IMG_1.jpg", big, o) && strlen(o) == 44 && !strcmp(o + strlen(o) - 4, ".jpg"), "a long word with no separator is cut at 40 characters, extension kept (%zu)", strlen(o));
    CHECK(clean("IMG_1.jpg", "Invoice Nordlicht web hosting 2026 November.jpg", o) && !strcmp(o, "Invoice Nordlicht web hosting.jpg"), "more than four words: the first four stay: %s", o);
    CHECK(clean("IMG_1.jpg", "Invoice-Nordlicht-web-hosting-2026.jpg", o) && !strcmp(o, "Invoice-Nordlicht-web-hosting.jpg"), "words split at a hyphen: %s", o);
    CHECK(clean("IMG_1.jpg", "Budget_meeting_minutes_Oct_12.jpg", o) && !strcmp(o, "Budget_meeting_minutes_Oct.jpg"), "words split at an underscore: %s", o);
    CHECK(clean("IMG_1.jpg", "Four words are fine here.jpg", o) && !strcmp(o, "Four words are fine.jpg") && clean("IMG_1.jpg", "One two three four.jpg", o) && !strcmp(o, "One two three four.jpg"), "four words stay as they are: %s", o);
    CHECK(clean("IMG_1.jpg", "Extraordinarily Internationalization Documentation.jpg", o) && !strcmp(o, "Extraordinarily Internationalization.jpg"), "over 40 characters: cut before the word that crosses it: %s", o);
    CHECK(clean("tmp7731.txt", "گزارش هزینه‌های ماهانه خانه در ماه آبان.txt", o) && !strcmp(o, "گزارش هزینه‌های ماهانه خانه.txt"), "a Persian name of eight words keeps four: %s", o);
    CHECK(clean("tmp7731.txt", "گزارش_هزینه_ماهانه_خانه_آبان_۱۴۰۵.txt", o) && !strcmp(o, "گزارش_هزینه_ماهانه_خانه.txt"), "Persian words split at an underscore: %s", o);
    CHECK(clean("tmp7731.txt", "گزارش فروش ماه آبان.txt", o) && !strcmp(o, "گزارش فروش ماه آبان.txt"), "a Persian name stays as it is: %s", o);
    CHECK(clean("tmp7731.txt", "گزارش\xE2\x80\xAE فروش.txt", o) && !strstr(o, "\xE2\x80\xAE"), "a right-to-left override is dropped: %s", o);
}

static void machine_made(void) {
    const char *yes[] = { "IMG_4821.jpg", "Screenshot 2026-11-17 093012.png", "a8f3c2e1.pdf", "Untitled", "Untitled.docx", "download (3).pdf", "DSC01234.JPG", "WhatsApp Image 2026-11-17 at 09.30.12.jpeg" };
    const char *no[] = { "report-final.docx", "Lasagna recipe.md", "گزارش فروش.txt", "Invoice Nordlicht 2026-114.pdf", "notes.txt", "Boarding pass Berlin Lisbon.png" };
    for (size_t i = 0; i < sizeof yes / sizeof *yes; i++) CHECK(agent_looks_machine_made(yes[i]), "machine-made: %s", yes[i]);
    for (size_t i = 0; i < sizeof no / sizeof *no; i++) CHECK(!agent_looks_machine_made(no[i]), "a real name: %s", no[i]);
}

static void answers_read(void) {
    agent_pair p[8];
    int n = agent_parse_names("{\"names\":[{\"old\":\"a.jpg\",\"new\":\"Beach.jpg\"},{\"old\":\"b.pdf\",\"new\":\"Invoice.pdf\"}]}", p, 8);
    CHECK(n == 2 && !strcmp(p[0].old_name, "a.jpg") && !strcmp(p[1].new_name, "Invoice.pdf"), "plain JSON (%d)", n);
    n = agent_parse_names("Here you go:\n```json\n{\"names\":[{\"old\":\"a.jpg\",\"new\":\"Beach.jpg\"}]}\n```\nAnything else?", p, 8);
    CHECK(n == 1 && !strcmp(p[0].new_name, "Beach.jpg"), "fence and chatter (%d)", n);
    n = agent_parse_names("{\"names\":[{\"old\":\"a.jpg\",\"new\":\"Beach", p, 8);
    CHECK(n == 0, "an answer cut off in the middle gives nothing (%d)", n);
    n = agent_parse_names("I could not do that.", p, 8);
    CHECK(n == 0, "no JSON at all (%d)", n);
    n = agent_parse_names("{\"names\":[{\"old\":\"a.jpg\",\"new\":\"Caf\\u00e9 \\u06af\\u0632\\u0627\\u0631\\u0634 \\\"x\\\".jpg\"}]}", p, 8);
    CHECK(n == 1 && !strcmp(p[0].new_name, "Café گزارش \"x\".jpg"), "\\u escapes and a quote: %s", n ? p[0].new_name : "");
    n = agent_parse_names("{\"names\":[{\"old\":\"a.jpg\",\"new\":\"x\\uD800\\u", p, 8);
    CHECK(n == 0, "a surrogate escape cut off at the end reads nothing past the text (%d)", n);
    n = agent_parse_names("{\"names\":[{\"old\":\"a.jpg\",\"new\":\"1.jpg\"},{\"old\":\"b.jpg\",\"new\":\"2.jpg\"},{\"old\":\"c.jpg\",\"new\":\"3.jpg\"}]}", p, 2);
    CHECK(n == 2, "never more than the room given (%d)", n);
}

static char sandbox[MAX_PATH];

static void write_text(const char *name, const char *text) {
    char p[MAX_PATH]; FILE *f;
    snprintf(p, sizeof p, "%s\\%s", sandbox, name);
    if (!fopen_s(&f, p, "wb")) { fputs(text, f); fclose(f); }
}

static void prompt_carries_content(void) {
    const char *names[] = { "tmp7731.txt", "IMG_1.jpg" };
    char *pr = malloc(200000);
    agent_build_prompt(sandbox, names, 2, pr, 200000);
    char *t = strstr(pr, "1. tmp7731.txt");
    CHECK(t && strstr(t, "the file starts with: گزارش فروش") != NULL, "a Persian text file's start is in the prompt");
    char *img = strstr(pr, "2. IMG_1.jpg");
    CHECK(img && !strstr(img, "the file starts with"), "a picture carries no snippet");
    CHECK(strstr(pr, "only read") != NULL, "the prompt tells the agent it may only read");
    free(pr);
}

static void run_to_end(agent_job *j, int *state, const char **text) {
    DWORD t = GetTickCount();
    while ((*state = agent_poll(j, text, NULL)) == AGENT_RUNNING && GetTickCount() - t < 60000) Sleep(20);
}

static void runner(void) {
    agent_test_hooks("findstr \"^\"", true);
    agent_detect();
    CHECK(agent_found_count() == 1, "only the stand-in is found (%d)", agent_found_count());
    agent_choice_set(agent_count() - 1, 0);
    int a, m;
    CHECK(agent_choice(&a, &m) && a == agent_count() - 1, "the choice is kept");
    char c[96];
    agent_choice_text(c, sizeof c);
    CHECK(c[0] != 0, "the choice has a text");

    size_t big = 600000;   /* a prompt and an answer much bigger than a pipe: neither side may wait for the other */
    char *prompt = malloc(big + 1);
    for (size_t i = 0; i < big; i++) prompt[i] = (i % 80 == 79) ? '\n' : (char)('a' + i % 26);
    prompt[big] = 0;
    agent_job *j = agent_start(prompt, sandbox, 60000);
    int st; const char *out;
    CHECK(j != NULL, "the job starts");
    if (j) {
        run_to_end(j, &st, &out);
        CHECK(st == AGENT_DONE, "a big prompt and a big answer finish (%d)", st);
        size_t got = 0; for (const char *q = out; *q; q++) if (*q != '\r' && *q != '\n') got++;
        size_t want = 0; for (size_t i = 0; i < big; i++) if (prompt[i] != '\n') want++;
        CHECK(got == want, "the whole answer came back (%zu of %zu)", got, want);
        agent_free(j);
    }
    free(prompt);

    agent_test_hooks("cmd /d /c ping -n 30 127.0.0.1 >nul", true);
    agent_detect();
    j = agent_start("x", sandbox, 400);
    if (j) { run_to_end(j, &st, &out); CHECK(st == AGENT_TIMEOUT, "a slow agent is stopped by the timeout (%d)", st); agent_free(j); }
    j = agent_start("x", sandbox, 60000);
    if (j) {
        Sleep(300);
        DWORD t = GetTickCount();
        agent_cancel(j);
        run_to_end(j, &st, &out);
        CHECK(st == AGENT_CANCELLED && GetTickCount() - t < 5000, "Cancel ends it at once (%d, %lu ms)", st, (unsigned long)(GetTickCount() - t));
        agent_free(j);
    }

    agent_test_hooks("definitely-not-a-program-xyz", true);
    agent_detect();
    j = agent_start("x", sandbox, 20000);
    if (j) { run_to_end(j, &st, &out); CHECK(st == AGENT_FAILED, "a missing program is a failure, not a hang (%d)", st); agent_free(j); }
}

static int lines_in(const char *name) {   /* how many times a stand-in ran: each run adds a line to its own file */
    char p[MAX_PATH], b[256] = ""; FILE *f; int n = 0;
    snprintf(p, sizeof p, "%s\\%s", sandbox, name);
    if (!fopen_s(&f, p, "rb")) { size_t r = fread(b, 1, sizeof b - 1, f); fclose(f); for (size_t i = 0; i < r; i++) n += b[i] == '\n'; }
    return n;
}

/* An older Claude Code does not know --safe-mode and says so. The job then runs once more without the flag, with the hooks
   switched off by the setting instead; any other failure is not run twice. The stand-ins are batch files that act as the CLI. */
static void older_claude(void) {
    char cmd[MAX_PATH * 2], p[MAX_PATH];
    int st; const char *out;
    write_text("old.cmd", "@echo off\necho x>>\"%~dp0old.runs\"\necho %* | findstr /c:\"safe-mode\" >nul && (echo error: unknown option '--safe-mode' 1>&2 & exit /b 1)\n"
                          "echo %* | findstr /c:\"disableAllHooks\" >nul || exit /b 3\necho hooks-off\nfindstr \"^\"\n");
    write_text("bad.cmd", "@echo off\necho x>>\"%~dp0bad.runs\"\necho Please log in first 1>&2\nexit /b 1\n");
    write_text("new.cmd", "@echo off\necho x>>\"%~dp0new.runs\"\necho %* | findstr /c:\"safe-mode\" >nul || exit /b 3\necho accepted\nfindstr \"^\"\n");
    const char *names[] = { "old", "bad", "new" };
    for (int k = 0; k < 3; k++) {
        snprintf(p, sizeof p, "%s\\%s.runs", sandbox, names[k]); DeleteFileA(p);
        snprintf(cmd, sizeof cmd, "cmd /d /s /c \"\"%s\\%s.cmd\" --safe-mode\"", sandbox, names[k]);
        agent_test_hooks(cmd, true);
        agent_detect();
        agent_job *j = agent_start("the prompt", sandbox, 30000);
        CHECK(j != NULL, "the %s stand-in starts", names[k]);
        if (!j) continue;
        run_to_end(j, &st, &out);
        if (k == 0) CHECK(st == AGENT_DONE && strstr(out, "hooks-off") && strstr(out, "the prompt") && !strstr(out, "unknown option") && lines_in("old.runs") == 2,
                          "a refused flag: once more without it, hooks off by the setting, the complaint not in the answer (%d, %d runs)", st, lines_in("old.runs"));
        if (k == 1) CHECK(st == AGENT_FAILED && lines_in("bad.runs") == 1, "another failure is not run twice (%d, %d runs)", st, lines_in("bad.runs"));
        if (k == 2) CHECK(st == AGENT_DONE && strstr(out, "accepted") && lines_in("new.runs") == 1, "a flag that is known: one run (%d, %d runs)", st, lines_in("new.runs"));
        agent_free(j);
    }
}

static void why_checks(void) {
    char made[240], used[240], *pr = malloc(60000);
    int v = -1;
    char sub[MAX_PATH];
    snprintf(sub, sizeof sub, "%s\\cache-x", sandbox);
    CreateDirectoryA(sub, NULL);
    write_text("cache-x\\readme.txt", "Made by the sample tool.\n");
    agent_build_why_prompt(sandbox, "cache-x", true, pr, 60000);
    CHECK(strstr(pr, "the folder \"cache-x\"") && strstr(pr, "readme.txt (") && strstr(pr, "Containing folder:") && strstr(pr, "tmp7731.txt"), "a folder's prompt lists what is inside and next to it");
    CHECK(strstr(pr, "Never run commands") && strstr(pr, "Do not try to list folders") && strstr(pr, "made_by"), "the prompt uses the app's listing and allows individual file reads only");
    agent_build_why_prompt(sandbox, "tmp7731.txt", false, pr, 60000);
    CHECK(strstr(pr, "the file \"tmp7731.txt\"") && strstr(pr, "The file starts with: ") && strstr(pr, "Size: "), "a text file's prompt has its start and size");
    const char *neighbors = strstr(pr, "Containing folder:");
    CHECK(neighbors && strstr(neighbors, "cache-x/ (modified ") && strstr(neighbors, "  tmp7731.txt (") && strstr(neighbors, ", created "), "a file's prompt has the selection and sibling metadata");
    snprintf(sub, sizeof sub, "%s\\why-lone-config", sandbox);
    CreateDirectoryA(sub, NULL);
    write_text("why-lone-config\\settings.toml", "# Generated by the sample tool.\n");
    agent_build_why_prompt(sub, "settings.toml", false, pr, 60000);
    CHECK(strstr(pr, "  settings.toml (") && strstr(pr, "read the selected file") && !strstr(pr, "The file starts with:"),
        "a lone file without a snippet may still be read by exact path");
    for (int i = 0; i < 31; i++) {
        char neighbor[48]; snprintf(neighbor, sizeof neighbor, "cache-x\\neighbor-%02d.txt", i);
        write_text(neighbor, "x");
    }
    snprintf(sub, sizeof sub, "%s\\cache-x", sandbox);
    agent_build_why_prompt(sub, "readme.txt", false, pr, 60000);
    int listed = 0;
    for (const char *p = pr; (p = strstr(p, "  neighbor-")) != NULL; p++) listed++;
    CHECK(strstr(pr, "(1 bytes, modified ") && strstr(pr, "(more entries omitted)") && listed <= 30, "the sibling list includes file sizes and stops at 30 entries");
    write_text("cache-x\\zz-Manual-v2.zip", "archive");
    snprintf(sub, sizeof sub, "%s\\cache-x\\zz-Manual-v2", sandbox);
    CreateDirectoryA(sub, NULL);
    write_text("cache-x\\zz-Manual-v2.exe", "binary");
    write_text("cache-x\\zz-Manual-v20.log", "unrelated");
    snprintf(sub, sizeof sub, "%s\\cache-x", sandbox);
    agent_build_why_prompt(sub, "zz-Manual-v2.zip", false, pr, 60000);
    neighbors = strstr(pr, "Containing folder:");
    const char *selected = neighbors ? strstr(neighbors, "  zz-Manual-v2.zip (7 bytes, modified ") : NULL;
    const char *folder = neighbors ? strstr(neighbors, "  zz-Manual-v2/ (modified ") : NULL;
    const char *binary = neighbors ? strstr(neighbors, "  zz-Manual-v2.exe (6 bytes, modified ") : NULL;
    const char *ordinary = neighbors ? strstr(neighbors, "  neighbor-") : NULL;
    listed = 0;
    if (neighbors) for (const char *p = neighbors; (p = strstr(p, "\n  ")) != NULL; p++) listed++;
    CHECK(selected && folder && binary && ordinary && selected < folder && selected < binary && folder < ordinary && binary < ordinary && listed == 31,
        "in an over-bound folder a late selection and exact same-stem folder/binary precede ordinary entries; 30 rows plus omission marker");
    CHECK(strstr(pr, "not archives") && strstr(pr, "Never put your own read") && strstr(pr, "completed build log") && strstr(pr, "matching folder name alone"),
        "the prompt judges unreadable types from evidence, keeps failures out of the answer and distinguishes disposable outputs from unique content");
    free(pr);
    CHECK(agent_parse_why("```json\n{\"made_by\":\"The sample tool.\",\"used\":\"Nothing uses it.\",\"trash\":\"safe\"}\n```", made, sizeof made, used, sizeof used, &v) && v == 0 && !strcmp(made, "The sample tool.") && !strcmp(used, "Nothing uses it."), "fenced answer, safe");
    CHECK(agent_parse_why("Sure: {\"made_by\":\"a\",\"used\":\"b\",\"trash\":\"KEEP\"}", made, sizeof made, used, sizeof used, &v) && v == 2, "chatter before, keep in capitals");
    CHECK(agent_parse_why("{\"made_by\":\"a\",\"used\":\"b\",\"trash\":\"delete it now\"}", made, sizeof made, used, sizeof used, &v) && v == 1, "an unknown verdict reads as careful, never safe");
    CHECK(!agent_parse_why("{\"made_by\":\"a\",\"used\":\"b", made, sizeof made, used, sizeof used, &v), "a cut answer is refused");
    CHECK(!agent_parse_why("{\"made_by\":\"\",\"used\":\"\",\"trash\":\"safe\"}", made, sizeof made, used, sizeof used, &v), "an empty answer is refused");
    CHECK(!agent_parse_why("{\"example\":{\"trash\":\"safe\"},\"made_by\":\"a\",\"used\":\"b\",\"trash\":\"keep\"}", made, sizeof made, used, sizeof used, &v), "a nested object cannot lend its verdict");
    CHECK(agent_parse_why("{\"made_by\":\"A template tool.\",\"used\":\"The build expands ${HOME}.\",\"trash\":\"keep\"}", made, sizeof made, used, sizeof used, &v) && v == 2, "a brace inside a sentence is fine");
    CHECK(!agent_parse_why("{\"made_by\":\"a\",\"used\":\"b\",\"trash\":\"keep\",\"trash\":\"safe\"}", made, sizeof made, used, sizeof used, &v), "two verdicts are refused");
    {   /* a long name in the listing: 100 Chinese characters (300 bytes of UTF-8) arrive whole */
        wchar_t wn[MAX_PATH]; wcscpy_s(wn, MAX_PATH, L"cache-x\\"); for (int i = 0; i < 100; i++) wn[8 + i] = 0x4E2D; wn[108] = 0;
        wchar_t wd[MAX_PATH]; MultiByteToWideChar(CP_UTF8, 0, sandbox, -1, wd, MAX_PATH);
        wchar_t wf[MAX_PATH * 2]; _snwprintf(wf, MAX_PATH * 2, L"%ls\\%ls", wd, wn); wf[MAX_PATH * 2 - 1] = 0;
        FILE *lf = NULL; if (!_wfopen_s(&lf, wf, L"wb") && lf) fclose(lf);
        char *pr2 = malloc(60000); agent_build_why_prompt(sandbox, "cache-x", true, pr2, 60000);
        char want[400] = ""; WideCharToMultiByte(CP_UTF8, 0, wn + 8, -1, want, sizeof want, NULL, NULL);
        CHECK(strstr(pr2, want) != NULL, "a 100-character name is listed whole");
        free(pr2);
    }
    {   /* the "Don't offer" switch is kept before any agent is chosen */
        agent_why_offer_set(false);
        char f[MAX_PATH]; snprintf(f, sizeof f, "%s\\appdata\\dio-file-manager\\agent.txt", sandbox);
        char txt[200] = ""; FILE *af = NULL;
        if (!fopen_s(&af, f, "rb") && af) { size_t got = fread(txt, 1, sizeof txt - 1, af); txt[got] = 0; fclose(af); }
        CHECK(strstr(txt, "why_offer=0") && !strstr(txt, "agent="), "the switch is on disk with no agent chosen");
        agent_why_offer_set(true);
    }
    CHECK(agent_why_offer(), "the offer is on at first");
    agent_choice_set(0, 1);
    agent_why_offer_set(false);
    CHECK(!agent_why_offer(), "turned off");
    agent_choice_set(0, 2);   /* a later choice keeps the switch */
    CHECK(!agent_why_offer(), "a new choice keeps the offer off");
    agent_why_offer_set(true);
    CHECK(agent_why_offer(), "turned on again");
}

static void what_checks(void) {
    char prompt[60000], out[1400];
    agent_build_what_prompt(sandbox, "tmp7731.txt", false, prompt, sizeof prompt);
    CHECK(strstr(prompt, "What is this: describe the file") && strstr(prompt, "The file starts with:") && strstr(prompt, "description") && !strstr(prompt, "made_by"), "What carries one file's evidence and asks only for its description");
    agent_build_what_prompt(sandbox, "cache-x", true, prompt, sizeof prompt);
    CHECK(strstr(prompt, "Inside the selected folder") && strstr(prompt, "readme.txt") && strstr(prompt, "Never run commands"), "What reuses bounded folder evidence and read-only permissions");
    CHECK(agent_parse_what("```json\n{\"description\":\"گزارش فروش ماه گذشته است.\"}\n```", out, sizeof out) && strstr(out, "گزارش"), "a Persian description is intact");
    CHECK(!agent_parse_what("{\"description\":\"cut", out, sizeof out), "cut answer refused");
    CHECK(!agent_parse_what("{\"description\":\"\"}", out, sizeof out), "empty answer refused");
    CHECK(!agent_parse_what("{\"description\":\"a\",\"description\":\"b\"}", out, sizeof out), "duplicate description refused");
    CHECK(!agent_parse_what("{\"nested\":{\"description\":\"a\"}}", out, sizeof out), "nested description refused");
    char longtext[500]; memset(longtext, 'a', 400); longtext[400] = 0;
    snprintf(prompt, sizeof prompt, "{\"description\":\"%s\"}", longtext);
    CHECK(!agent_parse_what(prompt, out, sizeof out), "overlong answer refused rather than cut");
    CHECK(!agent_parse_what("{\"description\":\"sample\"}", out, 4), "small output buffer refuses truncation");
}

static int real_why(const char *path) {   /* a real agent (Claude Code, Haiku) on one real item: DFM_REAL_WHY=<file or folder>; prints the prompt size and the answer */
    char dir[MAX_PATH], name[MAX_PATH];
    snprintf(dir, sizeof dir, "%s", path);
    char *cut = strrchr(dir, '\\');
    if (!cut) return 2;
    snprintf(name, sizeof name, "%s", cut + 1);
    *cut = 0;
    DWORD at = GetFileAttributesA(path);
    char *pr = malloc(60000);
    size_t n = agent_build_why_prompt(dir, name, at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY), pr, 60000);
    agent_detect();
    agent_choice_set(0, 1);
    agent_job *j = agent_start(pr, dir, 180000);
    if (!j) { printf("no agent started\n"); return 2; }
    int st; const char *out;
    DWORD t = GetTickCount();
    run_to_end(j, &st, &out);
    char made[240] = "", used[240] = "";
    int v = -1;
    bool ok = st == AGENT_DONE && agent_parse_why(out, made, sizeof made, used, sizeof used, &v);
    printf("prompt %zu bytes, state %d, %lu ms, parsed %d, verdict %d\nmade: %s\nused: %s\nraw: %.300s\n", n, st, (unsigned long)(GetTickCount() - t), ok, v, made, used, st == AGENT_DONE ? out : "");
    agent_free(j);
    free(pr);
    return ok ? 0 : 1;
}

int main(void) {
    char appdata[MAX_PATH];
    if (GetEnvironmentVariableA("DFM_REAL_WHY", appdata, sizeof appdata)) {
        char ad[MAX_PATH];
        snprintf(ad, sizeof ad, "%s\\agent\\appdata", DFM_TEST_WORK);
        CreateDirectoryA(DFM_TEST_WORK, NULL); snprintf(appdata, sizeof appdata, "%s\\agent", DFM_TEST_WORK); CreateDirectoryA(appdata, NULL); CreateDirectoryA(ad, NULL);
        SetEnvironmentVariableA("APPDATA", ad);
        char p[MAX_PATH];
        GetEnvironmentVariableA("DFM_REAL_WHY", p, sizeof p);
        return real_why(p);
    }
    snprintf(sandbox, sizeof sandbox, "%s\\agent", DFM_TEST_WORK);
    CreateDirectoryA(DFM_TEST_WORK, NULL);
    CreateDirectoryA(sandbox, NULL);
    snprintf(appdata, sizeof appdata, "%s\\appdata", sandbox);
    CreateDirectoryA(appdata, NULL);
    SetEnvironmentVariableA("APPDATA", appdata);   /* the choice file never goes to the real settings */
    { char old[MAX_PATH]; snprintf(old, sizeof old, "%s\\dio-file-manager\\agent.txt", appdata); DeleteFileA(old); }   /* a choice from an earlier run would hide the first-use cases */
    write_text("tmp7731.txt", "گزارش فروش ماه آبان: فروش ده درصد بیشتر شد.\n");
    names_cleaned();
    machine_made();
    answers_read();
    prompt_carries_content();
    why_checks();
    what_checks();
    runner();
    older_claude();
    printf(failures ? "%d FAILED\n" : "all agent checks passed\n", failures);
    return failures ? 1 : 0;
}

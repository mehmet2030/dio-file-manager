#ifndef DFM_ABOUTLINES_H
#define DFM_ABOUTLINES_H
/* About lines: the one line the agent wrote about a file, kept in the app's own file %APPDATA%\dio-file-manager\aboutlines.txt.
   Nothing is written into the user's folders. A line belongs to a folder, a name, a size and a modified time: a file that
   changed loses its line (it is simply not found any more). No CUI here. UTF-8 everywhere.
   File: one entry per line, "size TAB mtime TAB folder TAB name TAB text"; a first line "#off" while the lines are switched off. */
#include <stdbool.h>
#include <stddef.h>

enum { AL_TEXT_MAX = 160, AL_ENTRIES_MAX = 3000 };

const char *al_find(const char *dir, const char *name, unsigned long long size, unsigned long long mtime);   /* NULL: no line */
bool al_put(const char *dir, const char *name, unsigned long long size, unsigned long long mtime, const char *text);   /* the text made safe; false when nothing is left */
int al_count_dir(const char *dir);                 /* lines of this folder */
int al_clear_dir(const char *dir);                 /* hides and saves them (Undo keeps them in memory); returns how many */
int al_restore_dir(const char *dir);               /* Undo of the last clear */
bool al_off(void);
void al_set_off(bool off);
bool al_save(void);                                /* at most AL_ENTRIES_MAX entries, the oldest dropped */
size_t al_clean_text(const char *in, char *out, size_t cap);   /* first line, controls and direction marks gone, at most AL_TEXT_MAX bytes */
#endif

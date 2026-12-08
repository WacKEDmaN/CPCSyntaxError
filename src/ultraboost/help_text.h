// help_text.h - |HELP's text (help_text.c, generated from help/help.txt by help/make_help.py)
#pragma once

typedef struct { const char *name, *text; } help_entry_t;   // sorted by name
extern const char help_overview[];
extern const help_entry_t help_entries[];
extern const unsigned help_count;

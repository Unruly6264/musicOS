/* layout_check.h - does every label on the screen fit?  Used by layout_test.c. */
#ifndef LAYOUT_CHECK_H
#define LAYOUT_CHECK_H

#include <stdio.h>

#include "lvgl/lvgl.h"

/* Made-up data (titles, names, paths) starts with this and may be cut. */
#define LAYOUT_DATA_MARK "Zażółć"

/* Each screen is checked in a process of its own.  There the findings go to
 * `out` (NULL: nowhere), one a line: SCREEN | KIND | TEXT | DETAILS. */
void layout_check_to(FILE *out);
/* All the visible labels below `root`; returns how many there were. */
int layout_check(lv_obj_t *root, const char *screen);
/* A hash of the visible labels, to tell one state of a screen from another.
 * Without the digits: the clock in the status bar is a real one. */
unsigned layout_check_state(lv_obj_t *root);

/* The parent collects the lines.  1: new; 0: an exception, or the same text and
 * kind are known from an earlier screen; -1: not a finding. */
int layout_check_merge(const char *line, const char *lang);
/* All of them to `out` and the first `show` to the terminal; returns how many,
 * with the exceptions nobody needed. */
int layout_check_end(FILE *out, int show);

#endif

/* layout_data.h - made-up data for layout-test.
 *
 * Every string that stands for user data (title, artist, album, file, folder,
 * playlist) starts with "Zażółć" and is at least 60 characters long: those may
 * end in an ellipsis.  Everything else looks like the device at its largest. */
#ifndef PLAYER_LAYOUT_DATA_H
#define PLAYER_LAYOUT_DATA_H

#include "musicos_frontend/mf.h"
#include "sdk/src/mf_internal.h"

typedef enum { LAYOUT_ONE, LAYOUT_TWENTY_TWO, LAYOUT_MANY } LayoutSize;

extern MfClient layout_client;

/* Call before player_ui_init(): the paths are read from the environment once.
 * Returns the configuration directory, below ../.tmp (run from player/). */
const char *layout_data_make_dirs(void);
/* Switch the data set; the library generation and the queue epoch move on.
 * Open pages have to be opened again. */
void layout_data_set(LayoutSize size);
/* Fill client->view and take the settings hooks; after player_ui_init().
 * The client has to be layout_client. */
void layout_data_bind(MfClient *client);

/* layout_hooks.c */
int layout_data_count(void);            /* 1, 22 or 9999: numbers only */
void layout_hooks_bind(void);

#endif

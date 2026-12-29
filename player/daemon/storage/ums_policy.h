/* storage/ums_policy.h - may a computer get the internal storage (p29) now?
 *
 * An image that the system runs from can be a file on p29.  The mount below it
 * was made in the ramdisk; after switch_root no mount table shows it any more,
 * so "/contents is not mounted" proves nothing.  What still tells the truth is
 * the file behind each loop device, and whether p29 can be opened exclusively.
 *
 * Only with MUSICOS_FEATURE_UMS_STRICT (NW-A55).  On the other models nothing
 * is looked at and nothing is refused.
 *
 * No state besides the folder names; daemon main loop and --storage-helper. */
#ifndef PLAYER_STORAGE_UMS_POLICY_H
#define PLAYER_STORAGE_UMS_POLICY_H

/* Before anything is stopped or unmounted.  NULL: go ahead, otherwise the
 * "@i18n:..." reason.  Switching off never asks. */
const char *storage_ums_refusal(void);

/* 1: refused because the system lives on p29, only the boot menu can do it. */
int storage_ums_in_menu(void);

/* Again after /data and /contents are gone, right before the switch-on.  Now
 * neither they nor any file on p29 may be in use, and nothing may have p29
 * mounted, visible or not.  1: free. */
int storage_ums_released(void);

/* Tests: other places than /sys/block and /proc/self/mountinfo.  NULL folder:
 * nothing is looked at (default of the desktop build). */
void storage_ums_policy_setup(const char *block, const char *mountinfo);

#endif /* PLAYER_STORAGE_UMS_POLICY_H */

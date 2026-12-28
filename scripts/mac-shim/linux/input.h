/* Mac only: the few parts of linux/input.h that bootui.c uses. */
#ifndef MACSHIM_INPUT_H
#define MACSHIM_INPUT_H
#include <stdint.h>
#include <sys/time.h>
#include <sys/ioctl.h>
struct input_event { struct timeval time; uint16_t type, code; int32_t value; };
struct input_absinfo { int32_t value, minimum, maximum, fuzz, flat, resolution; };
#define EVIOCGABS(a) _IOR('E', 0x40 + (a), struct input_absinfo)
#define EV_KEY 1
#define EV_ABS 3
#define ABS_X 0
#define ABS_Y 1
#define ABS_MT_POSITION_X 0x35
#define ABS_MT_POSITION_Y 0x36
#define BTN_TOUCH 0x14a
#define KEY_ESC 1
#define KEY_ENTER 28
#define KEY_UP 103
#define KEY_DOWN 108
#define KEY_VOLUMEDOWN 114
#define KEY_VOLUMEUP 115
#define KEY_BACK 158
#define KEY_PLAYPAUSE 164
#define KEY_PLAY 207
#endif

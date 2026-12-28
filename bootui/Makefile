# Cross-compile bootui for the initramfs, plus host-only preview/test targets.
# Usage: make EGL_LIBS=/path/to/egl/libs [DEVICE=a55 | PANEL_H=854]
CROSS_CC ?= zig cc -target arm-linux-gnueabihf.2.23
EGL_LIBS ?= ../../egl/libs
PANEL_H ?= 800
# NW-A55 has its own time limits, see bootui.c.  A mistyped name must not give
# the menu that starts musicOS by itself.
ifneq ($(filter-out a55 zx300a wm1a,$(DEVICE)),)
$(error unknown DEVICE '$(DEVICE)': a55, zx300a or wm1a)
endif
DEVICE_CFLAGS = $(if $(filter a55,$(DEVICE)),-DMUSICOS_DEVICE_A55)
CFLAGS ?= -O3 -Wall -I. -I../player/platform/include
LDLIBS = -L$(EGL_LIBS) -lEGL -lGLESv2 -lm

PRESENT_SRCS = ../player/platform/device/present_fbdev.c \
               ../player/platform/device/present_fbdev_upload.c \
               ../player/platform/common/mp_log.c
PRESENT_HEADERS = ../player/platform/include/musicos_platform/present.h \
                  ../player/platform/include/musicos_platform/log.h \
                  ../player/platform/device/present_fbdev_gl.h \
                  ../player/platform/device/present_fbdev_internal.h

SOURCES = bootui.c $(PRESENT_SRCS) ums.c
HEADERS = $(PRESENT_HEADERS) ums.h font8x16.h ../panel_geometry.h

bootui: $(SOURCES) $(HEADERS) Makefile
	$(CROSS_CC) $(CFLAGS) $(DEVICE_CFLAGS) -DMUSICOS_PANEL_H=$(PANEL_H) -o $@ $(SOURCES) $(LDLIBS)

# Host targets: `make test` exercises the UMS gadget sequence against a fake
# sysfs tree, `make dump` renders one view to a PPM for layout review.
HOST_CC ?= cc
HOST_CFLAGS ?= -O2 -Wall -Wextra -I. -I../player/platform/include

test: ums_test
	./ums_test

ums_test: ums_test.c ums.c ums.h
	$(HOST_CC) $(HOST_CFLAGS) $(DEVICE_CFLAGS) -o $@ ums_test.c ums.c

# Time limits and choices of the menu itself, with a simulated clock.
timeout-test: timeout_test.c bootui.c ums.h font8x16.h ../panel_geometry.h
	$(HOST_CC) $(HOST_CFLAGS) $(DEVICE_CFLAGS) \
		-DMUSICOS_PANEL_H=$(if $(filter wm1a,$(DEVICE)),854,800) \
		-o timeout_test timeout_test.c
	./timeout_test

dump: bootui-dump
bootui-dump: bootui.c ums.c present_stub.c $(HEADERS) Makefile
	$(HOST_CC) $(HOST_CFLAGS) $(DEVICE_CFLAGS) -DBOOTUI_DUMP -DMUSICOS_PANEL_H=$(PANEL_H) \
		-o $@ bootui.c ums.c present_stub.c

clean:
	rm -f bootui bootui-dump ums_test timeout_test

# ums_test: built again every time, it may be left from another DEVICE.
.PHONY: clean test ums_test timeout-test dump

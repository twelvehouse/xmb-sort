TARGET = xmbsort
OBJS = main.o mini.o imports.o

CFLAGS = -Os -G0 -Wall -fno-builtin
ASFLAGS = $(CFLAGS)
LDFLAGS = -nostartfiles

BUILD_PRX = 1
USE_USER_LIBS = 1
USE_USER_LIBC = 0

LIBS = -lpspctrl -lpsprtc

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak

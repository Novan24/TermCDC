CC = clang
CFLAGS ?= -std=c11 -Wall -Wextra -Wpedantic -O2
LDFLAGS ?=
PKG_CONFIG ?= pkg-config

LIBUSB_CFLAGS := $(shell $(PKG_CONFIG) --cflags libusb-1.0 2>/dev/null)
LIBUSB_LIBS := $(shell $(PKG_CONFIG) --libs libusb-1.0 2>/dev/null)
CPPFLAGS += $(LIBUSB_CFLAGS)
LDLIBS += $(if $(strip $(LIBUSB_LIBS)),$(LIBUSB_LIBS),-lusb-1.0)

SRC = src/main.c src/usb.c src/terminal.c
OUT = termcdc

.PHONY: all clean

all: $(OUT)

$(OUT): $(SRC) src/usb.h src/terminal.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SRC) -o $(OUT) $(LDFLAGS) $(LDLIBS)

clean:
	rm -f $(OUT) *.o src/*.o

CC = clang

CFLAGS = -Wall -Wextra -O2
LDFLAGS = -lusb-1.0

SRC = src/main.c src/usb.c
OUT = termcdc

all:
	$(CC) $(CFLAGS) $(SRC) -o $(OUT) $(LDFLAGS)

clean:
	rm -f $(OUT)
.POSIX:
CC = cc
CFLAGS = -O2

mailarchive: mailarchive.c
	$(CC) $(CFLAGS) -std=c99 -pedantic-errors $(LDFLAGS) -o $@ mailarchive.c

test: mailarchive
	sh test.sh

clean:
	rm -f mailarchive

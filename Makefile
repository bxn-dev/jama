.POSIX:
CC = cc
CFLAGS = -O2

jama: jama.c
	$(CC) $(CFLAGS) -std=c99 -pedantic-errors $(LDFLAGS) -o $@ jama.c

test: jama
	sh test.sh

clean:
	rm -f jama

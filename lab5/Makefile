CC = cc
CFLAGS = -std=gnu11 -Wall -Wextra

all: libimpl1.so libimpl2.so program1 program2

libimpl1.so: impl1.c contract.h
	$(CC) $(CFLAGS) -fPIC -shared -o ./libimpl1.so impl1.c -lm

libimpl2.so: impl2.c contract.h
	$(CC) $(CFLAGS) -fPIC -shared -o ./libimpl2.so impl2.c -lm

program1: program1.c contract.h libimpl1.so
	$(CC) $(CFLAGS) -o program1 program1.c ./libimpl1.so

program2: program2.c
	$(CC) $(CFLAGS) -o program2 program2.c -ldl

clean:
	rm -f program1 program2 libimpl1.so libimpl2.so

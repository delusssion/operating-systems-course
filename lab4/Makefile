CC = cc
CFLAGS = -std=gnu11 -Wall -Wextra

all: parent child

parent: parent.c shared.h
	$(CC) $(CFLAGS) -o parent parent.c

child: child.c shared.h
	$(CC) $(CFLAGS) -o child child.c

clean:
	rm -f parent child

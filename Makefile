CC=gcc
CFLAGS=-Wall -Wextra -pthread -g
OBJS=server.o server_client.o list.o

all: server

server: $(OBJS)
	$(CC) $(CFLAGS) -o server $(OBJS)

server.o: server.c server.h list.h
	$(CC) $(CFLAGS) -c server.c

server_client.o: server_client.c server.h list.h
	$(CC) $(CFLAGS) -c server_client.c

list.o: list.c list.h server.h
	$(CC) $(CFLAGS) -c list.c

clean:
	rm -f *.o server

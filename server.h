#ifndef SERVER_H
#define SERVER_H

#include <pthread.h>

// constants
#define PORT 8888
#define MAXLINE 1024
#define MAXNAME 64

// forward declarations from list.h
#include "list.h"

// global data structure (declared in server.c)
extern int listen_fd;
extern volatile int server_running;

// global locks for data structures (reader-writer style)
extern pthread_rwlock_t global_rwlock; // protects users and rooms lists

// helper functions
void broadcast_server_message(const char *msg); // send msg to all connected users (used for shutdown)
void remove_user_by_sock(int sock);
void cleanup_and_exit(int code);

#endif // SERVER_H

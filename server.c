#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <pthread.h>

#include "server.h"
#include "list.h"

int listen_fd = -1;
volatile int server_running = 1;
pthread_rwlock_t global_rwlock = PTHREAD_RWLOCK_INITIALIZER;

/* other globals */
static pthread_t accept_thread;

static void sigintHandler(int signo) {
    (void)signo;
    fprintf(stderr, "\nSIGINT caught: shutting down server...\n");
    server_running = 0;
    // close listening socket to break accept
    if (listen_fd >= 0) close(listen_fd);
}

/* broadcast a message to all connected users */
void broadcast_server_message(const char *msg) {
    pthread_rwlock_rdlock(&global_rwlock);
    User *u = users_head;
    while (u) {
        send(u->sockfd, msg, strlen(msg), 0);
        u = u->next;
    }
    pthread_rwlock_unlock(&global_rwlock);
}

void remove_user_by_sock(int sock) {
    pthread_rwlock_wrlock(&global_rwlock);
    User *u = find_user_by_sock(sock);
    if (u) {
        remove_user(u);
    }
    pthread_rwlock_unlock(&global_rwlock);
}

void cleanup_and_exit(int code) {
    // notify clients
    broadcast_server_message("Server shutting down...\n");
    // close all client sockets
    pthread_rwlock_wrlock(&global_rwlock);
    User *u = users_head;
    while (u) {
        close(u->sockfd);
        u = u->next;
    }
    // free data
    free_all_data();
    pthread_rwlock_unlock(&global_rwlock);
    if (listen_fd >= 0) close(listen_fd);
    exit(code);
}

/* Spawned thread from main accept loop is in server_client.c */
extern void *client_thread_func(void *arg);

int main(int argc, char **argv) {
    struct sockaddr_in servaddr;
    int opt=1;

    signal(SIGINT, sigintHandler);

    // create default lobby room
    pthread_rwlock_wrlock(&global_rwlock);
    create_room("Lobby");
    pthread_rwlock_unlock(&global_rwlock);

    listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) { perror("socket"); return 1; }

    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    memset(&servaddr, 0, sizeof(servaddr));
    servaddr.sin_family = AF_INET;
    servaddr.sin_addr.s_addr = htonl(INADDR_ANY);
    servaddr.sin_port = htons(PORT);

    if (bind(listen_fd, (struct sockaddr*)&servaddr, sizeof(servaddr)) < 0) {
        perror("bind"); return 1;
    }

    if (listen(listen_fd, 10) < 0) {
        perror("listen"); return 1;
    }

    printf("Server listening on port %d\n", PORT);

    while (server_running) {
        struct sockaddr_in cliaddr;
        socklen_t clilen = sizeof(cliaddr);
        int connfd = accept(listen_fd, (struct sockaddr*)&cliaddr, &clilen);
        if (connfd < 0) {
            if (!server_running) break;
            perror("accept");
            continue;
        }

        // create guest username based on sock
        char guestname[64];
        snprintf(guestname, sizeof(guestname), "guest%d", connfd);

        // add user to global lists
        pthread_rwlock_wrlock(&global_rwlock);
        User *u = create_user(guestname, connfd);
        Room *lobby = find_room("Lobby");
        if (!lobby) lobby = create_room("Lobby");
        add_user_to_room(u, lobby);
        pthread_rwlock_unlock(&global_rwlock);

        // spawn thread
        pthread_t tid;
        int *pfd = malloc(sizeof(int));
        *pfd = connfd;
        if (pthread_create(&tid, NULL, client_thread_func, pfd) != 0) {
            perror("pthread_create");
            close(connfd);
            remove_user_by_sock(connfd);
            free(pfd);
        } else {
            pthread_detach(tid);
        }

        // announce join
        char announce[128];
        snprintf(announce, sizeof(announce), "%s has connected and joined Lobby\n", guestname);
        broadcast_server_message(announce);
    }

    // graceful cleanup
    cleanup_and_exit(0);
    return 0;
}

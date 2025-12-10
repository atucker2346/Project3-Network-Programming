#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <ctype.h>

#include "server.h"
#include "list.h"

static void trim_newline(char *s) {
    char *p = s + strlen(s) - 1;
    while (p >= s && (*p == '\n' || *p == '\r')) { *p = '\0'; --p; }
}

/* Helper: send string to single user by username (if exists) */
static int send_to_user_by_name(const char *name, const char *msg) {
    pthread_rwlock_rdlock(&global_rwlock);
    User *u = find_user_by_name(name);
    int ret = -1;
    if (u) {
        ret = send(u->sockfd, msg, strlen(msg), 0);
    }
    pthread_rwlock_unlock(&global_rwlock);
    return ret;
}

/* Rename user safely */
static int rename_user(User *u, const char *newname) {
    if (!u || !newname) return -1;
    // check name collision
    if (find_user_by_name(newname)) return -1;
    strncpy(u->name, newname, MAXNAME-1);
    return 0;
}

/* parse single token command */
static void handle_command(User *u, char *line) {
    char *cmd = strtok(line, " ");
    if (!cmd) return;

    if (strcmp(cmd, "login") == 0) {
        char *name = strtok(NULL, " \n");
        if (!name) { send(u->sockfd, "Usage: login <username>\n", 22, 0); return; }

        pthread_rwlock_wrlock(&global_rwlock);
        if (find_user_by_name(name)) {
            pthread_rwlock_unlock(&global_rwlock);
            send(u->sockfd, "Username already taken\n", 22, 0);
            return;
        }
        char oldname[MAXNAME]; strncpy(oldname, u->name, MAXNAME);
        rename_user(u, name);
        pthread_rwlock_unlock(&global_rwlock);
        char out[256];
        snprintf(out, sizeof(out), "%s is now known as %s\n", oldname, u->name);
        broadcast_server_message(out);
        return;
    }

    if (strcmp(cmd, "create") == 0) {
        char *rname = strtok(NULL, " \n");
        if (!rname) { send(u->sockfd, "Usage: create <room>\n", 20, 0); return; }
        pthread_rwlock_wrlock(&global_rwlock);
        if (find_room(rname)) {
            pthread_rwlock_unlock(&global_rwlock);
            send(u->sockfd, "Room already exists\n", 20, 0);
            return;
        }
        create_room(rname);
        pthread_rwlock_unlock(&global_rwlock);
        char out[128]; snprintf(out, sizeof(out), "Room %s created\n", rname);
        send(u->sockfd, out, strlen(out), 0);
        return;
    }

    if (strcmp(cmd, "join") == 0) {
        char *rname = strtok(NULL, " \n");
        if (!rname) { send(u->sockfd, "Usage: join <room>\n", 19, 0); return; }
        pthread_rwlock_wrlock(&global_rwlock);
        Room *r = find_room(rname);
        if (!r) {
            r = create_room(rname);
        }
        add_user_to_room(u, r);
        pthread_rwlock_unlock(&global_rwlock);
        char out[128]; snprintf(out, sizeof(out), "Joined room %s\n", rname);
        send(u->sockfd, out, strlen(out), 0);
        return;
    }

    if (strcmp(cmd, "leave") == 0) {
        char *rname = strtok(NULL, " \n");
        if (!rname) { send(u->sockfd, "Usage: leave <room>\n", 20, 0); return; }
        pthread_rwlock_wrlock(&global_rwlock);
        Room *r = find_room(rname);
        if (!r) {
            pthread_rwlock_unlock(&global_rwlock);
            send(u->sockfd, "Room does not exist\n", 20, 0);
            return;
        }
        remove_user_from_room(u, r);
        pthread_rwlock_unlock(&global_rwlock);
        char out[128]; snprintf(out, sizeof(out), "Left room %s\n", rname);
        send(u->sockfd, out, strlen(out), 0);
        return;
    }

    if (strcmp(cmd, "users") == 0) {
        pthread_rwlock_rdlock(&global_rwlock);
        char *s = list_all_users_str();
        pthread_rwlock_unlock(&global_rwlock);
        if (s) {
            send(u->sockfd, s, strlen(s), 0);
            free(s);
        }
        return;
    }

    if (strcmp(cmd, "rooms") == 0) {
        pthread_rwlock_rdlock(&global_rwlock);
        char *s = list_all_rooms_str();
        pthread_rwlock_unlock(&global_rwlock);
        if (s) {
            send(u->sockfd, s, strlen(s), 0);
            free(s);
        }
        return;
    }

    if (strcmp(cmd, "connect") == 0) {
        char *target = strtok(NULL, " \n");
        if (!target) { send(u->sockfd, "Usage: connect <user>\n", 22, 0); return; }
        pthread_rwlock_wrlock(&global_rwlock);
        User *t = find_user_by_name(target);
        if (!t) {
            pthread_rwlock_unlock(&global_rwlock);
            send(u->sockfd, "User not found\n", 15, 0);
            return;
        }
        connect_users_dm(u, target);
        pthread_rwlock_unlock(&global_rwlock);
        char out[128]; snprintf(out, sizeof(out), "Connected DM to %s\n", target);
        send(u->sockfd, out, strlen(out), 0);
        return;
    }

    if (strcmp(cmd, "disconnect") == 0) {
        char *target = strtok(NULL, " \n");
        if (!target) { send(u->sockfd, "Usage: disconnect <user>\n", 26, 0); return; }
        pthread_rwlock_wrlock(&global_rwlock);
        disconnect_users_dm(u, target);
        pthread_rwlock_unlock(&global_rwlock);
        char out[128]; snprintf(out, sizeof(out), "Disconnected DM to %s\n", target);
        send(u->sockfd, out, strlen(out), 0);
        return;
    }

    if (strcmp(cmd, "exit") == 0 || strcmp(cmd, "logout") == 0) {
        // close and cleanup user
        char out[128];
        snprintf(out, sizeof(out), "%s is logging out\n", u->name);
        broadcast_server_message(out);

        close(u->sockfd);
        pthread_rwlock_wrlock(&global_rwlock);
        remove_user(u);
        pthread_rwlock_unlock(&global_rwlock);
        pthread_exit(NULL);
        return;
    }

    send(u->sockfd, "Unknown command\n", 16, 0);
}

/* main client thread function */
void *client_thread_func(void *arg) {
    int *pfd = (int*)arg;
    int connfd = *pfd;
    free(pfd);

    // find user
    pthread_rwlock_rdlock(&global_rwlock);
    User *u = find_user_by_sock(connfd);
    pthread_rwlock_unlock(&global_rwlock);
    if (!u) { close(connfd); return NULL; }

    char buf[MAXLINE];
    ssize_t n;
    while ((n = recv(connfd, buf, sizeof(buf)-1, 0)) > 0) {
        buf[n] = '\0';
        trim_newline(buf);
        if (strlen(buf) == 0) continue;

        // check if input is a command (starts with known commands)
        // Very simple heuristic: if first token matches a command, run it.
        char copy[MAXLINE];
        strncpy(copy, buf, MAXLINE);
        char *first = strtok(copy, " ");
        if (first) {
            const char *cmds[] = {"login","create","join","leave","users","rooms","connect","disconnect","exit","logout"};
            int is_cmd = 0;
            for (size_t i=0;i<sizeof(cmds)/sizeof(cmds[0]);i++) {
                if (strcmp(first, cmds[i]) == 0) { is_cmd = 1; break; }
            }
            if (is_cmd) {
                pthread_rwlock_wrlock(&global_rwlock);
                handle_command(u, buf);
                pthread_rwlock_unlock(&global_rwlock);
                continue;
            }
        }

        // otherwise broadcast according to rooms/dms
        pthread_rwlock_rdlock(&global_rwlock);
        int sent = send_message_from_user(u, buf);
        pthread_rwlock_unlock(&global_rwlock);
        if (sent <= 0) {
            // notify sender if no recipients
            const char *noone = "No recipients (not in same room or DM)\n";
            send(connfd, noone, strlen(noone), 0);
        }
    }

    // connection closed or error
    if (n <= 0) {
        pthread_rwlock_wrlock(&global_rwlock);
        remove_user(u);
        pthread_rwlock_unlock(&global_rwlock);
        close(connfd);
        char announce[128];
        snprintf(announce, sizeof(announce), "%s disconnected\n", u ? u->name : "unknown");
        broadcast_server_message(announce);
    }
    return NULL;
}

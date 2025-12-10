#define _POSIX_C_SOURCE 200809L
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "list.h"
#include "server.h"

/* Global heads */
User *users_head = NULL;
Room *rooms_head = NULL;

/* Utility: create user, add to global users list */
User *create_user(const char *name, int sockfd) {
    User *u = calloc(1, sizeof(User));
    if (!u) return NULL;
    strncpy(u->name, name, MAXNAME-1);
    u->sockfd = sockfd;
    u->rooms = NULL;
    u->dms = NULL;

    // insert at head
    u->next = users_head;
    users_head = u;
    return u;
}

User *find_user_by_name(const char *name) {
    User *cur = users_head;
    while (cur) {
        if (strcmp(cur->name, name) == 0) return cur;
        cur = cur->next;
    }
    return NULL;
}
User *find_user_by_sock(int sockfd) {
    User *cur = users_head;
    while (cur) {
        if (cur->sockfd == sockfd) return cur;
        cur = cur->next;
    }
    return NULL;
}

void remove_user(User *u) {
    if (!u) return;
    // remove from users_head list
    User **p = &users_head;
    while (*p && *p != u) p = &(*p)->next;
    if (*p == u) *p = u->next;

    // remove user from any rooms
    Room *r = rooms_head;
    while (r) {
        remove_user_from_room(u, r);
        r = r->next;
    }

    // free user's rooms list
    RoomList *rl = u->rooms;
    while (rl) {
        RoomList *tmp = rl;
        rl = rl->next;
        free(tmp);
    }
    // free dms
    DMList *dm = u->dms;
    while (dm) {
        DMList *tmp = dm;
        dm = dm->next;
        free(tmp);
    }
    free(u);
}

/* Room functions */
Room *create_room(const char *roomname) {
    // if exists return existing
    Room *r = find_room(roomname);
    if (r) return r;

    r = calloc(1, sizeof(Room));
    if (!r) return NULL;
    strncpy(r->name, roomname, MAXNAME-1);
    r->users = NULL;

    r->next = rooms_head;
    rooms_head = r;
    return r;
}

Room *find_room(const char *roomname) {
    Room *cur = rooms_head;
    while (cur) {
        if (strcmp(cur->name, roomname) == 0) return cur;
        cur = cur->next;
    }
    return NULL;
}

static int userlist_contains(UserList *ul, User *u) {
    UserList *c = ul;
    while (c) {
        if (c->user == u) return 1;
        c = c->next;
    }
    return 0;
}

void add_user_to_room(User *u, Room *r) {
    if (!u || !r) return;
    // already in room?
    if (userlist_contains(r->users, u)) return;
    // add to room->users
    UserList *nu = calloc(1, sizeof(UserList));
    nu->user = u;
    nu->next = r->users;
    r->users = nu;
    // add to user's room list
    RoomList *ur = calloc(1, sizeof(RoomList));
    ur->room = r;
    ur->next = u->rooms;
    u->rooms = ur;
}

void remove_user_from_room(User *u, Room *r) {
    if (!u || !r) return;
    // remove from room->users
    UserList **pp = &r->users;
    while (*pp) {
        if ((*pp)->user == u) {
            UserList *tmp = *pp;
            *pp = (*pp)->next;
            free(tmp);
            break;
        }
        pp = &(*pp)->next;
    }
    // remove from user's room list
    RoomList **rp = &u->rooms;
    while (*rp) {
        if ((*rp)->room == r) {
            RoomList *tmp = *rp;
            *rp = (*rp)->next;
            free(tmp);
            break;
        }
        rp = &(*rp)->next;
    }
}

/* listing functions build returned malloc'd strings */
char *list_all_users_str() {
    size_t cap = 512;
    char *buf = malloc(cap);
    if (!buf) return NULL;
    buf[0] = 0;
    strcat(buf, "Users:\n");
    User *u = users_head;
    while (u) {
        size_t need = strlen(buf) + strlen(u->name) + 32;
        if (need > cap) {
            cap *= 2;
            buf = realloc(buf, cap);
        }
        char tmp[256];
        snprintf(tmp, sizeof(tmp), " - %s (sock=%d)\n", u->name, u->sockfd);
        strcat(buf, tmp);
        u = u->next;
    }
    return buf;
}

char *list_all_rooms_str() {
    size_t cap = 512;
    char *buf = malloc(cap);
    if (!buf) return NULL;
    buf[0] = 0;
    strcat(buf, "Rooms:\n");
    Room *r = rooms_head;
    while (r) {
        size_t need = strlen(buf) + strlen(r->name) + 128;
        if (need > cap) {
            cap *= 2;
            buf = realloc(buf, cap);
        }
        char tmp[256];
        // count users
        int cnt = 0;
        UserList *ul = r->users;
        while (ul) { cnt++; ul = ul->next; }
        snprintf(tmp, sizeof(tmp), " - %s (%d users)\n", r->name, cnt);
        strcat(buf, tmp);
        r = r->next;
    }
    return buf;
}

/* DM connect/disconnect (stored in user's DM list by name) */
int connect_users_dm(User *a, const char *target_name) {
    if (!a || !target_name) return -1;
    if (strcmp(a->name, target_name) == 0) return -1; // can't DM self
    // already connected?
    DMList *d = a->dms;
    while (d) {
        if (strcmp(d->name, target_name) == 0) return 0;
        d = d->next;
    }
    DMList *nd = calloc(1, sizeof(DMList));
    strncpy(nd->name, target_name, MAXNAME-1);
    nd->next = a->dms;
    a->dms = nd;
    return 0;
}
int disconnect_users_dm(User *a, const char *target_name) {
    if (!a || !target_name) return -1;
    DMList **p = &a->dms;
    while (*p) {
        if (strcmp((*p)->name, target_name) == 0) {
            DMList *tmp = *p;
            *p = (*p)->next;
            free(tmp);
            return 0;
        }
        p = &(*p)->next;
    }
    return -1;
}

/* send_message_from_user:
   - sends 'message' to:
     * all users who share ANY room with sender
     * plus users who are DM-connected to sender (both directions)
   - returns number of recipients (or -1 on error)
*/
#include <unistd.h>
#include <sys/socket.h>

int send_message_from_user(User *sender, const char *message) {
    if (!sender || !message) return -1;

    // Build recipient set by collecting user pointers in a dynamic array (avoid duplicates)
    User **recips = NULL;
    size_t rcap = 0, rlen = 0;

    // gather all users from each room sender is in
    RoomList *rl = sender->rooms;
    while (rl) {
        UserList *ul = rl->room->users;
        while (ul) {
            User *u = ul->user;
            // skip sender
            if (u == sender) { ul = ul->next; continue; }
            // dedupe: linear search
            int found = 0;
            for (size_t i=0;i<rlen;i++) if (recips[i] == u) { found = 1; break; }
            if (!found) {
                if (rlen + 1 > rcap) {
                    rcap = rcap ? rcap*2 : 8;
                    recips = realloc(recips, rcap * sizeof(User*));
                }
                recips[rlen++] = u;
            }
            ul = ul->next;
        }
        rl = rl->next;
    }

    // gather DM recipients: anyone who is in sender->dms (sender initiated)
    DMList *dm = sender->dms;
    while (dm) {
        User *u = find_user_by_name(dm->name);
        if (u && u != sender) {
            int found = 0;
            for (size_t i=0;i<rlen;i++) if (recips[i] == u) { found = 1; break; }
            if (!found) {
                if (rlen + 1 > rcap) {
                    rcap = rcap ? rcap*2 : 8;
                    recips = realloc(recips, rcap * sizeof(User*));
                }
                recips[rlen++] = u;
            }
        }
        dm = dm->next;
    }

    // Also gather users who have a DM to sender (i.e., others with sender.name in their dms)
    User *u = users_head;
    while (u) {
        DMList *d2 = u->dms;
        while (d2) {
            if (strcmp(d2->name, sender->name) == 0) {
                if (u != sender) {
                    int found = 0;
                    for (size_t i=0;i<rlen;i++) if (recips[i] == u) { found = 1; break; }
                    if (!found) {
                        if (rlen + 1 > rcap) {
                            rcap = rcap ? rcap*2 : 8;
                            recips = realloc(recips, rcap * sizeof(User*));
                        }
                        recips[rlen++] = u;
                    }
                }
            }
            d2 = d2->next;
        }
        u = u->next;
    }

    // prepare message buffer: "<sender>: message\n"
    char out[MAXLINE+128];
    snprintf(out, sizeof(out), "%s: %s\n", sender->name, message);

    // send to recips
    int sent = 0;
    for (size_t i=0;i<rlen;i++) {
        ssize_t w = send(recips[i]->sockfd, out, strlen(out), 0);
        if (w > 0) sent++;
    }

    free(recips);
    return sent;
}

void free_all_data() {
    // Free all users (and their sublists)
    while (users_head) {
        User *tmp = users_head;
        users_head = users_head->next;
        // free sublists
        RoomList *rl = tmp->rooms;
        while (rl) { RoomList *t=rl; rl=rl->next; free(t); }
        DMList *dm = tmp->dms;
        while (dm) { DMList *t=dm; dm=dm->next; free(t); }
        free(tmp);
    }
    // Free rooms and their user lists
    while (rooms_head) {
        Room *tmp = rooms_head;
        rooms_head = rooms_head->next;
        UserList *ul = tmp->users;
        while (ul) { UserList *t=ul; ul=ul->next; free(t); }
        free(tmp);
    }
}

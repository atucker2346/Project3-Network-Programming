#ifndef LIST_H
#define LIST_H

#include <stddef.h>

#define MAXNAME 64

typedef struct User {
    char name[MAXNAME];      // username (guest<sock> initially)
    int sockfd;              // socket descriptor
    struct RoomList *rooms;  // list of rooms user belongs to
    struct DMList *dms;      // list of direct message connections (usernames)
    struct User *next;       // next in global users list
} User;

typedef struct Room {
    char name[MAXNAME];
    struct UserList *users; // list of users in this room
    struct Room *next;
} Room;

/* linked-list wrappers for storing strings or pointers */
typedef struct UserList {
    User *user;
    struct UserList *next;
} UserList;

typedef struct RoomList {
    Room *room;
    struct RoomList *next;
} RoomList;

typedef struct DMList {
    char name[MAXNAME]; // username of DM target
    struct DMList *next;
} DMList;

/* Global lists: manipulated with synchronization externally (rwlock) */
extern User *users_head;
extern Room *rooms_head;

/* Functions you'll use from server_client.c */
User *create_user(const char *name, int sockfd);
User *find_user_by_name(const char *name);
User *find_user_by_sock(int sockfd);
void remove_user(User *u);

Room *create_room(const char *roomname);
Room *find_room(const char *roomname);
void add_user_to_room(User *u, Room *r);
void remove_user_from_room(User *u, Room *r);

/* list iterators for printing/listing */
char *list_all_users_str(); // returns malloc'd string; free by caller
char *list_all_rooms_str(); // returns malloc'd string; free by caller

/* DM helpers */
int connect_users_dm(User *a, const char *target_name); // returns 0 on success
int disconnect_users_dm(User *a, const char *target_name);

/* send helper: compute recipients based on rooms & dms */
int send_message_from_user(User *sender, const char *message);

void free_all_data(); // free users/rooms lists and their sublists

#endif // LIST_H

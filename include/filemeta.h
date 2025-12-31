#ifndef FILEMETA_H
#define FILEMETA_H

#include "basic.h"

// File metadata structure for tracking file information
typedef struct FileMeta {
    char filename[256];      // Full filename/path
    char owner[64];          // File owner username
    time_t created_at;       // Creation timestamp
    time_t last_modified;    // Last modification timestamp
    size_t word_count;       // Number of words in file
    size_t char_count;       // Number of characters in file
    size_t sentence_count;   // Number of sentences in file
    char server_id[64];      // Storage server hosting this file
    int is_locked;           // Lock status
    pthread_mutex_t lock;    // Mutex for thread-safe access
} FileMeta;

// Access Control List structure
typedef struct ACL {
    char **read_users;       // Array of usernames with read access
    size_t read_count;       // Number of read users
    size_t read_capacity;    // Capacity of read_users array
    
    char **write_users;      // Array of usernames with write access  
    size_t write_count;      // Number of write users
    size_t write_capacity;   // Capacity of write_users array

    char **owner_users;      // Array of usernames with ownership rights
    size_t owner_count;      // Number of owners
    size_t owner_capacity;   // Capacity of owner_users array
    
    pthread_mutex_t lock;    // Mutex for thread-safe access
} ACL;

// Extended file metadata with ACL
typedef struct FileMetaWithACL {
    FileMeta meta;           // Basic file metadata
    ACL acl;                // Access control list
} FileMetaWithACL;

// Function declarations for file metadata management
FileMeta* filemeta_create(const char *filename, const char *owner, const char *server_id);
void filemeta_destroy(FileMeta *meta);
int filemeta_update_stats(FileMeta *meta, size_t word_count, size_t char_count, size_t sentence_count);
int filemeta_set_server(FileMeta *meta, const char *server_id);

// ACL management functions
ACL* acl_create(void);
void acl_destroy(ACL *acl);
int acl_add_read_user(ACL *acl, const char *username);
int acl_add_write_user(ACL *acl, const char *username);
int acl_remove_user(ACL *acl, const char *username);
int acl_has_read_access(const ACL *acl, const char *username);
int acl_has_write_access(const ACL *acl, const char *username);
int acl_add_owner(ACL *acl, const char *username);
int acl_remove_owner(ACL *acl, const char *username);
int acl_has_owner(const ACL *acl, const char *username);
char **acl_list_owners(const ACL *acl, size_t *count);

// Combined metadata and ACL functions
FileMetaWithACL* filemeta_with_acl_create(const char *filename, const char *owner, const char *server_id);
void filemeta_with_acl_destroy(FileMetaWithACL *meta_acl);

// Persistence functions
int filemeta_save_to_file(const FileMeta *meta, const char *filepath);
FileMeta* filemeta_load_from_file(const char *filepath);
int acl_save_to_file(const ACL *acl, const char *filepath);
ACL* acl_load_from_file(const char *filepath);

#endif // FILEMETA_H
#ifndef ACCESS_H
#define ACCESS_H

#include "filemeta.h"

#define SUPERADMIN_USERNAME "jushua_sam"

// Utilities for access control management
// This file provides functions for listing all users and managing READ/WRITE access to files

// Access control manager structure
typedef struct AccessManager {
    void *file_acls;         // HashMap of filename -> FileMetaWithACL*
    pthread_rwlock_t lock;   // Read-write lock for concurrent access
} AccessManager;

// Initialize the access control system
int access_init(AccessManager **manager);

// Cleanup the access control system
void access_cleanup(AccessManager *manager);

// File access control functions
int access_create_file_acl(AccessManager *manager, const char *filename, const char *owner);
int access_delete_file_acl(AccessManager *manager, const char *filename);

// Permission checking functions
int access_has_read_permission(AccessManager *manager, const char *username, const char *filename);
int access_has_write_permission(AccessManager *manager, const char *username, const char *filename);
int access_is_owner(AccessManager *manager, const char *username, const char *filename);

// Permission management functions
int access_grant_read(AccessManager *manager, const char *filename, const char *username);
int access_grant_write(AccessManager *manager, const char *filename, const char *username);
int access_revoke_access(AccessManager *manager, const char *filename, const char *username);
int access_add_owner(AccessManager *manager, const char *filename, const char *username);
int access_remove_owner(AccessManager *manager, const char *filename, const char *username);

// User listing functions
char** access_list_read_users(AccessManager *manager, const char *filename, size_t *count);
char** access_list_write_users(AccessManager *manager, const char *filename, size_t *count);
char** access_list_all_users(AccessManager *manager, const char *filename, size_t *count);
char** access_list_owners(AccessManager *manager, const char *filename, size_t *count);

// File listing by user access
char** access_list_readable_files(AccessManager *manager, const char *username, size_t *count);
char** access_list_writable_files(AccessManager *manager, const char *username, size_t *count);
char** access_list_owned_files(AccessManager *manager, const char *username, size_t *count);

// Utility functions
void access_free_string_array(char **array, size_t count);
int access_validate_username(const char *username);
int access_validate_filename(const char *filename);

// Persistence functions
int access_save_state(AccessManager *manager, const char *state_dir);
int access_load_state(AccessManager *manager, const char *state_dir);

// Debug and information functions
void access_print_file_acl(AccessManager *manager, const char *filename);
void access_print_user_access(AccessManager *manager, const char *username);
size_t access_get_file_count(AccessManager *manager);
size_t access_get_user_count(AccessManager *manager);

#endif // ACCESS_H
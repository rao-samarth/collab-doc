#include "../../include/basic.h"
#include "../../include/filemeta.h"
#include "../../include/error.h"

// Implementation of file metadata and ACL management functions

FileMeta* filemeta_create(const char *filename, const char *owner, const char *server_id) {
    if (!filename || !owner) {
        return NULL;
    }
    
    FileMeta *meta = malloc(sizeof(FileMeta));
    if (!meta) {
        return NULL;
    }
    
    // Initialize metadata
    strncpy(meta->filename, filename, sizeof(meta->filename) - 1);
    meta->filename[sizeof(meta->filename) - 1] = '\0';
    
    // Normalize owner username to lowercase
    normalize_username(meta->owner, owner, sizeof(meta->owner));
    
    if (server_id) {
        strncpy(meta->server_id, server_id, sizeof(meta->server_id) - 1);
        meta->server_id[sizeof(meta->server_id) - 1] = '\0';
    } else {
        meta->server_id[0] = '\0';
    }
    
    meta->created_at = time(NULL);
    meta->last_modified = meta->created_at;
    meta->word_count = 0;
    meta->char_count = 0;
    meta->sentence_count = 0;
    meta->is_locked = 0;
    
    if (pthread_mutex_init(&meta->lock, NULL) != 0) {
        free(meta);
        return NULL;
    }
    
    return meta;
}

void filemeta_destroy(FileMeta *meta) {
    if (!meta) return;
    
    pthread_mutex_destroy(&meta->lock);
    free(meta);
}

int filemeta_update_stats(FileMeta *meta, size_t word_count, size_t char_count, size_t sentence_count) {
    if (!meta) {
        return ERR_INVALID_REQUEST;
    }
    
    pthread_mutex_lock(&meta->lock);
    
    meta->word_count = word_count;
    meta->char_count = char_count;
    meta->sentence_count = sentence_count;
    meta->last_modified = time(NULL);
    
    pthread_mutex_unlock(&meta->lock);
    
    return ERR_OK;
}

int filemeta_set_server(FileMeta *meta, const char *server_id) {
    if (!meta || !server_id) {
        return ERR_INVALID_REQUEST;
    }
    
    pthread_mutex_lock(&meta->lock);
    
    strncpy(meta->server_id, server_id, sizeof(meta->server_id) - 1);
    meta->server_id[sizeof(meta->server_id) - 1] = '\0';
    
    pthread_mutex_unlock(&meta->lock);
    
    return ERR_OK;
}

ACL* acl_create(void) {
    ACL *acl = malloc(sizeof(ACL));
    if (!acl) {
        return NULL;
    }
    
    acl->read_users = NULL;
    acl->read_count = 0;
    acl->read_capacity = 0;
    
    acl->write_users = NULL;
    acl->write_count = 0;
    acl->write_capacity = 0;

    acl->owner_users = NULL;
    acl->owner_count = 0;
    acl->owner_capacity = 0;
    
    if (pthread_mutex_init(&acl->lock, NULL) != 0) {
        free(acl);
        return NULL;
    }
    
    return acl;
}

void acl_destroy(ACL *acl) {
    if (!acl) return;
    
    pthread_mutex_lock(&acl->lock);
    
    // Free read users
    for (size_t i = 0; i < acl->read_count; i++) {
        free(acl->read_users[i]);
    }
    free(acl->read_users);
    
    // Free write users
    for (size_t i = 0; i < acl->write_count; i++) {
        free(acl->write_users[i]);
    }
    free(acl->write_users);

    // Free owner users
    for (size_t i = 0; i < acl->owner_count; i++) {
        free(acl->owner_users[i]);
    }
    free(acl->owner_users);
    
    pthread_mutex_unlock(&acl->lock);
    pthread_mutex_destroy(&acl->lock);
    
    free(acl);
}

int acl_add_read_user(ACL *acl, const char *username) {
    if (!acl || !username) {
        return ERR_INVALID_REQUEST;
    }
    
    // Normalize username to lowercase
    char normalized_username[64];
    normalize_username(normalized_username, username, sizeof(normalized_username));
    
    pthread_mutex_lock(&acl->lock);
    
    // Check if user already exists (case-insensitive)
    for (size_t i = 0; i < acl->read_count; i++) {
        if (strcmp(acl->read_users[i], normalized_username) == 0) {
            pthread_mutex_unlock(&acl->lock);
            return ERR_OK; // Already exists
        }
    }
    
    // Expand array if needed
    if (acl->read_count >= acl->read_capacity) {
        size_t new_capacity = acl->read_capacity == 0 ? 4 : acl->read_capacity * 2;
        char **new_users = realloc(acl->read_users, new_capacity * sizeof(char*));
        if (!new_users) {
            pthread_mutex_unlock(&acl->lock);
            return ERR_MEMORY_ERROR;
        }
        acl->read_users = new_users;
        acl->read_capacity = new_capacity;
    }
    
    // Add user (normalized to lowercase)
    acl->read_users[acl->read_count] = strdup(normalized_username);
    if (!acl->read_users[acl->read_count]) {
        pthread_mutex_unlock(&acl->lock);
        return ERR_MEMORY_ERROR;
    }
    acl->read_count++;
    
    pthread_mutex_unlock(&acl->lock);
    return ERR_OK;
}

int acl_add_write_user(ACL *acl, const char *username) {
    if (!acl || !username) {
        return ERR_INVALID_REQUEST;
    }
    
    // Normalize username to lowercase
    char normalized_username[64];
    normalize_username(normalized_username, username, sizeof(normalized_username));
    
    pthread_mutex_lock(&acl->lock);
    
    // Check if user already exists (case-insensitive)
    for (size_t i = 0; i < acl->write_count; i++) {
        if (strcmp(acl->write_users[i], normalized_username) == 0) {
            pthread_mutex_unlock(&acl->lock);
            return ERR_OK; // Already exists
        }
    }
    
    // Expand array if needed
    if (acl->write_count >= acl->write_capacity) {
        size_t new_capacity = acl->write_capacity == 0 ? 4 : acl->write_capacity * 2;
        char **new_users = realloc(acl->write_users, new_capacity * sizeof(char*));
        if (!new_users) {
            pthread_mutex_unlock(&acl->lock);
            return ERR_MEMORY_ERROR;
        }
        acl->write_users = new_users;
        acl->write_capacity = new_capacity;
    }
    
    // Add user (normalized to lowercase)
    acl->write_users[acl->write_count] = strdup(normalized_username);
    if (!acl->write_users[acl->write_count]) {
        pthread_mutex_unlock(&acl->lock);
        return ERR_MEMORY_ERROR;
    }
    acl->write_count++;
    
    pthread_mutex_unlock(&acl->lock);
    return ERR_OK;
}

int acl_remove_user(ACL *acl, const char *username) {
    if (!acl || !username) {
        return ERR_INVALID_REQUEST;
    }
    
    // Normalize username to lowercase
    char normalized_username[64];
    normalize_username(normalized_username, username, sizeof(normalized_username));
    
    pthread_mutex_lock(&acl->lock);
    
    int found = 0;
    
    // Remove from read users (case-insensitive)
    for (size_t i = 0; i < acl->read_count; i++) {
        if (strcmp(acl->read_users[i], normalized_username) == 0) {
            free(acl->read_users[i]);
            // Shift remaining elements
            for (size_t j = i; j < acl->read_count - 1; j++) {
                acl->read_users[j] = acl->read_users[j + 1];
            }
            acl->read_count--;
            found = 1;
            break;
        }
    }
    
    // Remove from write users (case-insensitive)
    for (size_t i = 0; i < acl->write_count; i++) {
        if (strcmp(acl->write_users[i], normalized_username) == 0) {
            free(acl->write_users[i]);
            // Shift remaining elements
            for (size_t j = i; j < acl->write_count - 1; j++) {
                acl->write_users[j] = acl->write_users[j + 1];
            }
            acl->write_count--;
            found = 1;
            break;
        }
    }
    
    pthread_mutex_unlock(&acl->lock);
    
    return found ? ERR_OK : ERR_INVALID_USER;
}

int acl_has_read_access(const ACL *acl, const char *username) {
    if (!acl || !username) {
        return 0;
    }
    
    // Normalize username to lowercase
    char normalized_username[64];
    normalize_username(normalized_username, username, sizeof(normalized_username));
    
    pthread_mutex_lock((pthread_mutex_t*)&acl->lock);
    
    for (size_t i = 0; i < acl->read_count; i++) {
        if (strcmp(acl->read_users[i], normalized_username) == 0) {
            pthread_mutex_unlock((pthread_mutex_t*)&acl->lock);
            return 1;
        }
    }
    
    pthread_mutex_unlock((pthread_mutex_t*)&acl->lock);
    return 0;
}

int acl_has_write_access(const ACL *acl, const char *username) {
    if (!acl || !username) {
        return 0;
    }
    
    // Normalize username to lowercase
    char normalized_username[64];
    normalize_username(normalized_username, username, sizeof(normalized_username));
    
    pthread_mutex_lock((pthread_mutex_t*)&acl->lock);
    
    for (size_t i = 0; i < acl->write_count; i++) {
        if (strcmp(acl->write_users[i], normalized_username) == 0) {
            pthread_mutex_unlock((pthread_mutex_t*)&acl->lock);
            return 1;
        }
    }
    
    pthread_mutex_unlock((pthread_mutex_t*)&acl->lock);
    return 0;
}

int acl_add_owner(ACL *acl, const char *username) {
    if (!acl || !username) {
        return ERR_INVALID_REQUEST;
    }

    char normalized_username[64];
    normalize_username(normalized_username, username, sizeof(normalized_username));

    pthread_mutex_lock(&acl->lock);

    for (size_t i = 0; i < acl->owner_count; i++) {
        if (strcmp(acl->owner_users[i], normalized_username) == 0) {
            pthread_mutex_unlock(&acl->lock);
            return ERR_OK;
        }
    }

    if (acl->owner_count >= acl->owner_capacity) {
        size_t new_capacity = acl->owner_capacity == 0 ? 2 : acl->owner_capacity * 2;
        char **new_users = realloc(acl->owner_users, new_capacity * sizeof(char*));
        if (!new_users) {
            pthread_mutex_unlock(&acl->lock);
            return ERR_MEMORY_ERROR;
        }
        acl->owner_users = new_users;
        acl->owner_capacity = new_capacity;
    }

    acl->owner_users[acl->owner_count] = strdup(normalized_username);
    if (!acl->owner_users[acl->owner_count]) {
        pthread_mutex_unlock(&acl->lock);
        return ERR_MEMORY_ERROR;
    }
    acl->owner_count++;

    pthread_mutex_unlock(&acl->lock);
    return ERR_OK;
}

int acl_remove_owner(ACL *acl, const char *username) {
    if (!acl || !username) {
        return ERR_INVALID_REQUEST;
    }

    char normalized_username[64];
    normalize_username(normalized_username, username, sizeof(normalized_username));

    pthread_mutex_lock(&acl->lock);

    for (size_t i = 0; i < acl->owner_count; i++) {
        if (strcmp(acl->owner_users[i], normalized_username) == 0) {
            free(acl->owner_users[i]);
            for (size_t j = i; j < acl->owner_count - 1; j++) {
                acl->owner_users[j] = acl->owner_users[j + 1];
            }
            acl->owner_count--;
            pthread_mutex_unlock(&acl->lock);
            return ERR_OK;
        }
    }

    pthread_mutex_unlock(&acl->lock);
    return ERR_INVALID_USER;
}

int acl_has_owner(const ACL *acl, const char *username) {
    if (!acl || !username) {
        return 0;
    }

    char normalized_username[64];
    normalize_username(normalized_username, username, sizeof(normalized_username));

    pthread_mutex_lock((pthread_mutex_t*)&acl->lock);
    for (size_t i = 0; i < acl->owner_count; i++) {
        if (strcmp(acl->owner_users[i], normalized_username) == 0) {
            pthread_mutex_unlock((pthread_mutex_t*)&acl->lock);
            return 1;
        }
    }
    pthread_mutex_unlock((pthread_mutex_t*)&acl->lock);
    return 0;
}

char **acl_list_owners(const ACL *acl, size_t *count) {
    if (!acl || !count) {
        return NULL;
    }

    pthread_mutex_lock((pthread_mutex_t*)&acl->lock);

    if (acl->owner_count == 0) {
        pthread_mutex_unlock((pthread_mutex_t*)&acl->lock);
        *count = 0;
        return NULL;
    }

    char **result = malloc(acl->owner_count * sizeof(char*));
    if (!result) {
        pthread_mutex_unlock((pthread_mutex_t*)&acl->lock);
        *count = 0;
        return NULL;
    }

    for (size_t i = 0; i < acl->owner_count; i++) {
        result[i] = strdup(acl->owner_users[i]);
        if (!result[i]) {
            for (size_t j = 0; j < i; j++) {
                free(result[j]);
            }
            free(result);
            pthread_mutex_unlock((pthread_mutex_t*)&acl->lock);
            *count = 0;
            return NULL;
        }
    }

    *count = acl->owner_count;
    pthread_mutex_unlock((pthread_mutex_t*)&acl->lock);
    return result;
}

FileMetaWithACL* filemeta_with_acl_create(const char *filename, const char *owner, const char *server_id) {
    if (!filename || !owner) {
        return NULL;
    }
    
    FileMetaWithACL *meta_acl = malloc(sizeof(FileMetaWithACL));
    if (!meta_acl) {
        return NULL;
    }
    
    // Initialize file metadata
    FileMeta *meta = filemeta_create(filename, owner, server_id);
    if (!meta) {
        free(meta_acl);
        return NULL;
    }
    
    // Initialize ACL
    ACL *acl = acl_create();
    if (!acl) {
        filemeta_destroy(meta);
        free(meta_acl);
        return NULL;
    }
    
    meta_acl->meta = *meta;
    meta_acl->acl = *acl;
    
    free(meta); // We copied the contents
    free(acl);  // We copied the contents
    
    return meta_acl;
}

void filemeta_with_acl_destroy(FileMetaWithACL *meta_acl) {
    if (!meta_acl) return;
    
    // Clean up ACL resources
    for (size_t i = 0; i < meta_acl->acl.read_count; i++) {
        free(meta_acl->acl.read_users[i]);
    }
    free(meta_acl->acl.read_users);
    
    for (size_t i = 0; i < meta_acl->acl.write_count; i++) {
        free(meta_acl->acl.write_users[i]);
    }
    free(meta_acl->acl.write_users);

    for (size_t i = 0; i < meta_acl->acl.owner_count; i++) {
        free(meta_acl->acl.owner_users[i]);
    }
    free(meta_acl->acl.owner_users);
    
    pthread_mutex_destroy(&meta_acl->meta.lock);
    pthread_mutex_destroy(&meta_acl->acl.lock);
    
    free(meta_acl);
}
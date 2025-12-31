// This entire file is responsible for implementing the access control system for the name server
// We define functions to initialize, cleanup, and manage access permissions for files stored in the system.

#include "../../include/basic.h"
#include "../../include/access.h"
#include "../../include/filemeta.h"
#include "../../include/hashmap.h"
#include "../../include/error.h"
#include "../../include/logger.h"
#include "../../include/persistence.h"
#include <ctype.h>

// Implementation of access control functions

static int is_superadmin(const char *username) {
    if (!username) {
        return 0;
    }
    char normalized[64];
    normalize_username(normalized, username, sizeof(normalized));
    return strcmp(normalized, SUPERADMIN_USERNAME) == 0;
}

static void refresh_primary_owner(FileMetaWithACL *meta_acl) {
    if (!meta_acl) {
        return;
    }

    const char *fallback = SUPERADMIN_USERNAME;
    if (meta_acl->acl.owner_count > 0 && meta_acl->acl.owner_users) {
        const char *preferred = NULL;
        for (size_t i = 0; i < meta_acl->acl.owner_count; i++) {
            const char *candidate = meta_acl->acl.owner_users[i];
            if (!candidate) {
                continue;
            }
            if (!is_superadmin(candidate)) {
                preferred = candidate;
                break;
            }
        }
        SAFE_STRNCPY(meta_acl->meta.owner, preferred ? preferred : fallback, sizeof(meta_acl->meta.owner));
    } else {
        SAFE_STRNCPY(meta_acl->meta.owner, fallback, sizeof(meta_acl->meta.owner));
    }
}


// Firstly, initialising the access control system
// We use a hashmap to store file access control lists (ACLs) 
// We use a read-write lock to manage concurrent access
int access_init(AccessManager **manager) {
    if (!manager) {
        return ERR_INVALID_REQUEST;
    }
    
    *manager = malloc(sizeof(AccessManager));
    if (!*manager) {
        return ERR_MEMORY_ERROR;
    }
    
    (*manager)->file_acls = hashmap_create(1000);
    if (!(*manager)->file_acls) {
        free(*manager);
        *manager = NULL;
        return ERR_MEMORY_ERROR;
    }
    
    if (pthread_rwlock_init(&(*manager)->lock, NULL) != 0) {
        hashmap_destroy((HashMap*)(*manager)->file_acls);
        free(*manager);
        *manager = NULL;
        return ERR_INTERNAL_ERROR;
    }
    
    logger_log(LOG_INFO, "Access control system initialized");
    return ERR_OK;
}

void access_cleanup(AccessManager *manager) {
    if (!manager) {
        return;
    }
    
    pthread_rwlock_wrlock(&manager->lock);
    
    if (manager->file_acls) {
        HashMap *acls = (HashMap*)manager->file_acls;
        HashMapIterator *iter = hashmap_iterator(acls);
        
        while (hashmap_iterator_has_next(iter)) {
            char *key = NULL;
            void *value = hashmap_iterator_next(iter, &key);
            if (value) {
                filemeta_with_acl_destroy((FileMetaWithACL*)value);
            }
        }
        
        hashmap_iterator_destroy(iter);
        hashmap_destroy(acls);
    }
    
    pthread_rwlock_unlock(&manager->lock);
    pthread_rwlock_destroy(&manager->lock);
    
    free(manager);
    
    logger_log(LOG_INFO, "Access control system cleaned up");
}

int access_create_file_acl(AccessManager *manager, const char *filename, const char *owner) {
    if (!manager || !filename || !owner) {
        return ERR_INVALID_REQUEST;
    }
    
    // Normalize owner username to lowercase
    char normalized_owner[64];
    normalize_username(normalized_owner, owner, sizeof(normalized_owner));
    
    pthread_rwlock_wrlock(&manager->lock);
    
    HashMap *acls = (HashMap*)manager->file_acls;
    
    // Check if ACL already exists
    if (hashmap_get(acls, filename)) {
        pthread_rwlock_unlock(&manager->lock);
        return ERR_FILE_EXISTS;
    }
    
    // Create new file metadata with ACL (using normalized owner)
    FileMetaWithACL *meta_acl = filemeta_with_acl_create(filename, normalized_owner, "");
    if (!meta_acl) {
        pthread_rwlock_unlock(&manager->lock);
        return ERR_MEMORY_ERROR;
    }
    
    // Owner gets read, write, and owner access by default
    if (acl_add_read_user(&meta_acl->acl, normalized_owner) != ERR_OK ||
        acl_add_write_user(&meta_acl->acl, normalized_owner) != ERR_OK ||
        acl_add_owner(&meta_acl->acl, normalized_owner) != ERR_OK) {
        filemeta_with_acl_destroy(meta_acl);
        pthread_rwlock_unlock(&manager->lock);
        return ERR_INTERNAL_ERROR;
    }

    // Superadmin always has full control
    acl_add_read_user(&meta_acl->acl, SUPERADMIN_USERNAME);
    acl_add_write_user(&meta_acl->acl, SUPERADMIN_USERNAME);
    acl_add_owner(&meta_acl->acl, SUPERADMIN_USERNAME);

    refresh_primary_owner(meta_acl);
    
    hashmap_put(acls, filename, meta_acl);
    
    pthread_rwlock_unlock(&manager->lock);
    
    logger_log(LOG_INFO, "Created ACL for file %s with owner %s", filename, normalized_owner);
    return ERR_OK;
}

int access_delete_file_acl(AccessManager *manager, const char *filename) {
    if (!manager || !filename) {
        return ERR_INVALID_REQUEST;
    }
    
    pthread_rwlock_wrlock(&manager->lock);
    
    HashMap *acls = (HashMap*)manager->file_acls;
    FileMetaWithACL *meta_acl = (FileMetaWithACL*)hashmap_get(acls, filename);
    
    if (!meta_acl) {
        pthread_rwlock_unlock(&manager->lock);
        return ERR_FILE_NOT_FOUND;
    }
    
    hashmap_remove(acls, filename);
    filemeta_with_acl_destroy(meta_acl);
    
    pthread_rwlock_unlock(&manager->lock);
    
    logger_log(LOG_INFO, "Deleted ACL for file %s", filename);
    return ERR_OK;
}

int access_has_read_permission(AccessManager *manager, const char *username, const char *filename) {
    if (!manager || !username || !filename) {
        return 0;
    }
    
    // Normalize username to lowercase
    char normalized_username[64];
    normalize_username(normalized_username, username, sizeof(normalized_username));
    
    // Universal admin has access to everything
    if (strcmp(normalized_username, SUPERADMIN_USERNAME) == 0) {
        return 1;
    }
    
    pthread_rwlock_rdlock(&manager->lock);
    
    HashMap *acls = (HashMap*)manager->file_acls;
    FileMetaWithACL *meta_acl = (FileMetaWithACL*)hashmap_get(acls, filename);
    
    if (!meta_acl) {
        pthread_rwlock_unlock(&manager->lock);
        return 0; // No ACL means no access
    }
    
    // Check if user is owner (already normalized in meta)
    if (strcmp(meta_acl->meta.owner, normalized_username) == 0 ||
        acl_has_owner(&meta_acl->acl, normalized_username)) {
        pthread_rwlock_unlock(&manager->lock);
        return 1;
    }
    
    // Check read access list (already case-insensitive in acl_has_read_access)
    int has_access = acl_has_read_access(&meta_acl->acl, normalized_username);
    
    pthread_rwlock_unlock(&manager->lock);
    
    return has_access;
}

int access_has_write_permission(AccessManager *manager, const char *username, const char *filename) {
    if (!manager || !username || !filename) {
        logger_log(LOG_WARN, "[DEBUG] access_has_write_permission: NULL parameter (manager=%p, username=%p, filename=%p)", 
                  (void*)manager, (void*)username, (void*)filename);
        return 0;
    }
    
    // Normalize username to lowercase
    char normalized_username[64];
    normalize_username(normalized_username, username, sizeof(normalized_username));
    
    logger_log(LOG_INFO, "[DEBUG] access_has_write_permission: user=%s (normalized=%s), file=%s", 
              username, normalized_username, filename);
    
    // Universal admin has access to everything
    if (strcmp(normalized_username, SUPERADMIN_USERNAME) == 0) {
        logger_log(LOG_INFO, "[DEBUG] User is universal admin");
        return 1;
    }
    
    pthread_rwlock_rdlock(&manager->lock);
    
    HashMap *acls = (HashMap*)manager->file_acls;
    FileMetaWithACL *meta_acl = (FileMetaWithACL*)hashmap_get(acls, filename);
    
    if (!meta_acl) {
        logger_log(LOG_WARN, "[DEBUG] No ACL found for file %s", filename);
        pthread_rwlock_unlock(&manager->lock);
        return 0; // No ACL means no access
    }
    
    logger_log(LOG_INFO, "[DEBUG] Found ACL for file %s, owner=%s", filename, meta_acl->meta.owner);
    
    // Check if user is owner (already normalized in meta)
    if (strcmp(meta_acl->meta.owner, normalized_username) == 0 ||
        acl_has_owner(&meta_acl->acl, normalized_username)) {
        logger_log(LOG_INFO, "[DEBUG] User is owner");
        pthread_rwlock_unlock(&manager->lock);
        return 1;
    }
    
    // Check write access list (already case-insensitive in acl_has_write_access)
    int has_access = acl_has_write_access(&meta_acl->acl, normalized_username);
    
    logger_log(LOG_INFO, "[DEBUG] acl_has_write_access returned: %d (write_count=%d)", 
              has_access, meta_acl->acl.write_count);
    
    pthread_rwlock_unlock(&manager->lock);
    
    return has_access;
}

int access_is_owner(AccessManager *manager, const char *username, const char *filename) {
    if (!manager || !username || !filename) {
        return 0;
    }
    
    // Normalize username to lowercase
    char normalized_username[64];
    normalize_username(normalized_username, username, sizeof(normalized_username));
    
    pthread_rwlock_rdlock(&manager->lock);
    
    HashMap *acls = (HashMap*)manager->file_acls;
    FileMetaWithACL *meta_acl = (FileMetaWithACL*)hashmap_get(acls, filename);
    
    if (!meta_acl) {
        pthread_rwlock_unlock(&manager->lock);
        return 0;
    }
    
    int is_owner = (strcmp(meta_acl->meta.owner, normalized_username) == 0) ||
                   acl_has_owner(&meta_acl->acl, normalized_username) ||
                   strcmp(normalized_username, SUPERADMIN_USERNAME) == 0;
    
    pthread_rwlock_unlock(&manager->lock);
    
    return is_owner;
}

int access_grant_read(AccessManager *manager, const char *filename, const char *username) {
    if (!manager || !filename || !username) {
        return ERR_INVALID_REQUEST;
    }
    
    pthread_rwlock_wrlock(&manager->lock);
    
    HashMap *acls = (HashMap*)manager->file_acls;
    FileMetaWithACL *meta_acl = (FileMetaWithACL*)hashmap_get(acls, filename);
    
    if (!meta_acl) {
        pthread_rwlock_unlock(&manager->lock);
        return ERR_FILE_NOT_FOUND;
    }
    
    int result = acl_add_read_user(&meta_acl->acl, username);
    
    pthread_rwlock_unlock(&manager->lock);
    
    if (result == ERR_OK) {
        logger_log(LOG_INFO, "Granted read access to %s for file %s", username, filename);
    }
    
    return result;
}

int access_grant_write(AccessManager *manager, const char *filename, const char *username) {
    if (!manager || !filename || !username) {
        return ERR_INVALID_REQUEST;
    }
    
    pthread_rwlock_wrlock(&manager->lock);
    
    HashMap *acls = (HashMap*)manager->file_acls;
    FileMetaWithACL *meta_acl = (FileMetaWithACL*)hashmap_get(acls, filename);
    
    if (!meta_acl) {
        pthread_rwlock_unlock(&manager->lock);
        return ERR_FILE_NOT_FOUND;
    }
    
    int result = acl_add_write_user(&meta_acl->acl, username);
    
    pthread_rwlock_unlock(&manager->lock);
    
    if (result == ERR_OK) {
        logger_log(LOG_INFO, "Granted write access to %s for file %s", username, filename);
    }
    
    return result;
}

int access_revoke_access(AccessManager *manager, const char *filename, const char *username) {
    if (!manager || !filename || !username) {
        return ERR_INVALID_REQUEST;
    }
    
    pthread_rwlock_wrlock(&manager->lock);
    
    char normalized_username[64];
    normalize_username(normalized_username, username, sizeof(normalized_username));

    if (strcmp(normalized_username, SUPERADMIN_USERNAME) == 0) {
        pthread_rwlock_unlock(&manager->lock);
        return ERR_PERMISSION_DENIED;
    }

    HashMap *acls = (HashMap*)manager->file_acls;
    FileMetaWithACL *meta_acl = (FileMetaWithACL*)hashmap_get(acls, filename);
    
    if (!meta_acl) {
        pthread_rwlock_unlock(&manager->lock);
        return ERR_FILE_NOT_FOUND;
    }
    
    int result = acl_remove_user(&meta_acl->acl, username);
    
    pthread_rwlock_unlock(&manager->lock);
    
    if (result == ERR_OK) {
        logger_log(LOG_INFO, "Revoked access from %s for file %s", username, filename);
    }
    
    return result;
}

char** access_list_read_users(AccessManager *manager, const char *filename, size_t *count) {
    if (!manager || !filename || !count) {
        return NULL;
    }
    
    *count = 0;
    
    pthread_rwlock_rdlock(&manager->lock);
    
    HashMap *acls = (HashMap*)manager->file_acls;
    FileMetaWithACL *meta_acl = (FileMetaWithACL*)hashmap_get(acls, filename);
    
    if (!meta_acl) {
        pthread_rwlock_unlock(&manager->lock);
        return NULL;
    }
    
    // Copy read users list
    char **result = NULL;
    if (meta_acl->acl.read_count > 0) {
        result = malloc(meta_acl->acl.read_count * sizeof(char*));
        if (result) {
            for (size_t i = 0; i < meta_acl->acl.read_count; i++) {
                result[i] = strdup(meta_acl->acl.read_users[i]);
            }
            *count = meta_acl->acl.read_count;
        }
    }
    
    pthread_rwlock_unlock(&manager->lock);
    
    return result;
}

char** access_list_write_users(AccessManager *manager, const char *filename, size_t *count) {
    if (!manager || !filename || !count) {
        return NULL;
    }
    
    *count = 0;
    
    pthread_rwlock_rdlock(&manager->lock);
    
    HashMap *acls = (HashMap*)manager->file_acls;
    FileMetaWithACL *meta_acl = (FileMetaWithACL*)hashmap_get(acls, filename);
    
    if (!meta_acl) {
        pthread_rwlock_unlock(&manager->lock);
        return NULL;
    }
    
    // Copy write users list
    char **result = NULL;
    if (meta_acl->acl.write_count > 0) {
        result = malloc(meta_acl->acl.write_count * sizeof(char*));
        if (result) {
            for (size_t i = 0; i < meta_acl->acl.write_count; i++) {
                result[i] = strdup(meta_acl->acl.write_users[i]);
            }
            *count = meta_acl->acl.write_count;
        }
    }
    
    pthread_rwlock_unlock(&manager->lock);
    
    return result;
}

int access_add_owner(AccessManager *manager, const char *filename, const char *username) {
    if (!manager || !filename || !username) {
        return ERR_INVALID_REQUEST;
    }

    pthread_rwlock_wrlock(&manager->lock);

    HashMap *acls = (HashMap*)manager->file_acls;
    FileMetaWithACL *meta_acl = (FileMetaWithACL*)hashmap_get(acls, filename);
    if (!meta_acl) {
        pthread_rwlock_unlock(&manager->lock);
        return ERR_FILE_NOT_FOUND;
    }

    int result = acl_add_owner(&meta_acl->acl, username);
    if (result == ERR_OK) {
        acl_add_read_user(&meta_acl->acl, username);
        acl_add_write_user(&meta_acl->acl, username);
        refresh_primary_owner(meta_acl);
        logger_log(LOG_INFO, "Added owner %s to file %s", username, filename);
    }

    pthread_rwlock_unlock(&manager->lock);
    return result;
}

int access_remove_owner(AccessManager *manager, const char *filename, const char *username) {
    if (!manager || !filename || !username) {
        return ERR_INVALID_REQUEST;
    }

    if (is_superadmin(username)) {
        return ERR_PERMISSION_DENIED;
    }

    pthread_rwlock_wrlock(&manager->lock);

    HashMap *acls = (HashMap*)manager->file_acls;
    FileMetaWithACL *meta_acl = (FileMetaWithACL*)hashmap_get(acls, filename);
    if (!meta_acl) {
        pthread_rwlock_unlock(&manager->lock);
        return ERR_FILE_NOT_FOUND;
    }

    if (meta_acl->acl.owner_count <= 1) {
        pthread_rwlock_unlock(&manager->lock);
        return ERR_PERMISSION_DENIED;
    }

    int result = acl_remove_owner(&meta_acl->acl, username);
    if (result == ERR_OK) {
        acl_remove_user(&meta_acl->acl, username);
        refresh_primary_owner(meta_acl);
        logger_log(LOG_INFO, "Removed owner %s from file %s", username, filename);
    }

    pthread_rwlock_unlock(&manager->lock);
    return result;
}

char** access_list_owners(AccessManager *manager, const char *filename, size_t *count) {
    if (!manager || !filename || !count) {
        return NULL;
    }

    pthread_rwlock_rdlock(&manager->lock);

    HashMap *acls = (HashMap*)manager->file_acls;
    FileMetaWithACL *meta_acl = (FileMetaWithACL*)hashmap_get(acls, filename);
    if (!meta_acl) {
        pthread_rwlock_unlock(&manager->lock);
        *count = 0;
        return NULL;
    }

    char **owners = acl_list_owners(&meta_acl->acl, count);
    pthread_rwlock_unlock(&manager->lock);
    return owners;
}

void access_free_string_array(char **array, size_t count) {
    if (!array) return;
    
    for (size_t i = 0; i < count; i++) {
        free(array[i]);
    }
    free(array);
}

int access_validate_username(const char *username) {
    if (!username || strlen(username) == 0 || strlen(username) >= 64) {
        return 0;
    }
    
    // Check for valid characters (alphanumeric and underscore)
    for (size_t i = 0; i < strlen(username); i++) {
        char c = username[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || 
              (c >= '0' && c <= '9') || c == '_')) {
            return 0;
        }
    }
    
    return 1;
}

int access_validate_filename(const char *filename) {
    if (!filename || strlen(filename) == 0 || strlen(filename) >= 256) {
        return 0;
    }
    
    // Basic filename validation - no null bytes or control characters
    for (size_t i = 0; i < strlen(filename); i++) {
        char c = filename[i];
        if (c < 32 || c == 127) { // Control characters
            return 0;
        }
    }
    
    return 1;
}

size_t access_get_file_count(AccessManager *manager) {
    if (!manager) {
        return 0;
    }
    
    pthread_rwlock_rdlock(&manager->lock);
    
    HashMap *acls = (HashMap*)manager->file_acls;
    size_t count = hashmap_size(acls);
    
    pthread_rwlock_unlock(&manager->lock);
    
    return count;
}

typedef struct {
    HashMap *map;
} AccessPersistContext;

typedef struct {
    int has_filename;
    char filename[MAX_FILENAME_LENGTH];
    char owner[MAX_USERNAME_LENGTH];
    char read_line[2048];
    char write_line[2048];
    char owner_line[2048];
} AccessDraftRecord;

static void access_reset_draft(AccessDraftRecord *draft) {
    if (draft) {
        memset(draft, 0, sizeof(*draft));
    }
}

static char* trim_inline(char *value) {
    if (!value) {
        return value;
    }
    while (isspace((unsigned char)*value)) {
        value++;
    }
    char *end = value + strlen(value);
    while (end > value && isspace((unsigned char)*(end - 1))) {
        *(--end) = '\0';
    }
    return value;
}

static void write_user_list(FILE *fp, const char *label, char **users, size_t count) {
    fprintf(fp, "%s ", label);
    for (size_t i = 0; i < count; i++) {
        if (!users || !users[i]) {
            continue;
        }
        fprintf(fp, "%s%s", users[i], (i + 1 < count) ? "," : "");
    }
    fputc('\n', fp);
}

static int access_write_state(FILE *fp, void *ctx) {
    AccessPersistContext *persist = ctx;
    if (!persist || !persist->map) {
        return ERR_OK;
    }

    HashMapIterator *iter = hashmap_iterator(persist->map);
    if (!iter) {
        return ERR_OK;
    }

    while (hashmap_iterator_has_next(iter)) {
        char *filename = NULL;
        FileMetaWithACL *meta_acl = (FileMetaWithACL*)hashmap_iterator_next(iter, &filename);
        if (!filename || !meta_acl) {
            continue;
        }

        fprintf(fp, "FILE %s\n", filename);
        fprintf(fp, "OWNER %s\n", meta_acl->meta.owner[0] ? meta_acl->meta.owner : "unknown");
        write_user_list(fp, "READ", meta_acl->acl.read_users, meta_acl->acl.read_count);
        write_user_list(fp, "WRITE", meta_acl->acl.write_users, meta_acl->acl.write_count);
        write_user_list(fp, "OWNERS", meta_acl->acl.owner_users, meta_acl->acl.owner_count);
        fputc('\n', fp);
        fprintf(fp, "END\n");
    }

    hashmap_iterator_destroy(iter);
    return ERR_OK;
}

static int load_csv_list(ACL *acl, const char *line, int (*adder)(ACL*, const char*)) {
    if (!acl || !line || !*line) {
        return ERR_OK;
    }

    char buffer[2048];
    SAFE_STRNCPY(buffer, line, sizeof(buffer));
    char *saveptr = NULL;
    char *token = strtok_r(buffer, ",", &saveptr);
    while (token) {
        char *trimmed = trim_inline(token);
        if (*trimmed) {
            adder(acl, trimmed);
        }
        token = strtok_r(NULL, ",", &saveptr);
    }
    return ERR_OK;
}

static void access_clear_locked(AccessManager *manager) {
    if (!manager || !manager->file_acls) {
        return;
    }

    HashMap *map = (HashMap*)manager->file_acls;
    size_t count = hashmap_size(map);
    if (count == 0) {
        return;
    }

    char **keys = calloc(count, sizeof(char*));
    size_t idx = 0;

    HashMapIterator *iter = hashmap_iterator(map);
    while (hashmap_iterator_has_next(iter)) {
        char *key = NULL;
        FileMetaWithACL *meta_acl = (FileMetaWithACL*)hashmap_iterator_next(iter, &key);
        if (key && idx < count) {
            keys[idx++] = strdup(key);
        }
        if (meta_acl) {
            filemeta_with_acl_destroy(meta_acl);
        }
    }
    hashmap_iterator_destroy(iter);

    for (size_t i = 0; i < idx; i++) {
        if (keys[i]) {
            hashmap_remove(map, keys[i]);
            free(keys[i]);
        }
    }
    free(keys);
}

static int apply_draft_record(AccessManager *manager, AccessDraftRecord *draft) {
    if (!manager || !draft || !draft->has_filename) {
        return ERR_OK;
    }

    const char *owner = draft->owner[0] ? draft->owner : SUPERADMIN_USERNAME;
    FileMetaWithACL *meta_acl = filemeta_with_acl_create(draft->filename, owner, "");
    if (!meta_acl) {
        return ERR_MEMORY_ERROR;
    }

    SAFE_STRNCPY(meta_acl->meta.owner, owner, sizeof(meta_acl->meta.owner));
    load_csv_list(&meta_acl->acl, draft->read_line, acl_add_read_user);
    load_csv_list(&meta_acl->acl, draft->write_line, acl_add_write_user);
    load_csv_list(&meta_acl->acl, draft->owner_line, acl_add_owner);
    acl_add_owner(&meta_acl->acl, owner);
    acl_add_owner(&meta_acl->acl, SUPERADMIN_USERNAME);
    acl_add_read_user(&meta_acl->acl, SUPERADMIN_USERNAME);
    acl_add_write_user(&meta_acl->acl, SUPERADMIN_USERNAME);

    HashMap *map = (HashMap*)manager->file_acls;
    hashmap_put(map, draft->filename, meta_acl);
    return ERR_OK;
}

int access_save_state(AccessManager *manager, const char *state_dir) {
    if (!manager || !state_dir || !*state_dir) {
        return ERR_INVALID_REQUEST;
    }

    char path[MAX_PATH_LENGTH];
    snprintf(path, sizeof(path), "%s/metadata/acls.db", state_dir);

    pthread_rwlock_rdlock(&manager->lock);
    AccessPersistContext ctx = { .map = (HashMap*)manager->file_acls };
    int rc = persistence_atomic_write(path, ".tmp", access_write_state, &ctx);
    pthread_rwlock_unlock(&manager->lock);

    if (rc == ERR_OK) {
        logger_log(LOG_INFO, "Persisted ACL state to %s", path);
    } else {
        logger_log(LOG_WARN, "Failed to persist ACL state to %s (err=%d)", path, rc);
    }
    return rc;
}

int access_load_state(AccessManager *manager, const char *state_dir) {
    if (!manager || !state_dir || !*state_dir) {
        return ERR_INVALID_REQUEST;
    }

    char path[MAX_PATH_LENGTH];
    snprintf(path, sizeof(path), "%s/metadata/acls.db", state_dir);

    FILE *fp = fopen(path, "r");
    if (!fp) {
        logger_log(LOG_INFO, "ACL state file not found at %s, starting clean", path);
        return ERR_OK;
    }

    pthread_rwlock_wrlock(&manager->lock);
    access_clear_locked(manager);

    AccessDraftRecord draft;
    access_reset_draft(&draft);
    char line[4096];
    while (fgets(line, sizeof(line), fp)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '\0') {
            continue;
        }

        if (strncmp(line, "FILE ", 5) == 0) {
            apply_draft_record(manager, &draft);
            access_reset_draft(&draft);
            SAFE_STRNCPY(draft.filename, line + 5, sizeof(draft.filename));
            draft.has_filename = 1;
        } else if (strncmp(line, "OWNER ", 6) == 0) {
            SAFE_STRNCPY(draft.owner, line + 6, sizeof(draft.owner));
        } else if (strncmp(line, "READ ", 5) == 0) {
            SAFE_STRNCPY(draft.read_line, line + 5, sizeof(draft.read_line));
        } else if (strncmp(line, "WRITE ", 6) == 0) {
            SAFE_STRNCPY(draft.write_line, line + 6, sizeof(draft.write_line));
        } else if (strncmp(line, "OWNERS ", 7) == 0) {
            SAFE_STRNCPY(draft.owner_line, line + 7, sizeof(draft.owner_line));
        } else if (strcmp(line, "END") == 0) {
            apply_draft_record(manager, &draft);
            access_reset_draft(&draft);
        }
    }
    apply_draft_record(manager, &draft);

    pthread_rwlock_unlock(&manager->lock);
    fclose(fp);

    logger_log(LOG_INFO, "Loaded ACL state from %s", path);
    return ERR_OK;
}

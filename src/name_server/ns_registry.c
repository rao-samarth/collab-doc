// This is ns_registry.c
// It implements the central registry system for the Name Server.
// It tracks all storage servers and clients which are connected to the name server.
// It does so by maintaining 3 hashmaps:
// 1. storage_servers: Maps server_id (ip:port) to StorageServer structs
// 2. clients: Maps username to ClientInfo structs
// 3. file_map: Maps filename to server_id

// The registry system provides functions to register storage servers by creating unique server IDs
// These IDs are in an (IP:port format). They store the server metadata including hearbeat timestamps, status, and hosted files.
// Heartbeat timestamps are basically periodic "I'm alive" messages sent by the storage servers to the name server.
// The status field indicates whether the server is currently considered "up" or "down" based on recent heartbeats.
// The file_map allows quick lookup of which storage server hosts a given file.

#include "../../include/basic.h"
#include "../../include/hashmap.h"
#include "../../include/error.h"
#include "../../include/logger.h"
#include "../../include/name_server.h"
#include "../../include/persistence.h"

// Global registry state
static HashMap *storage_servers = NULL;    // server_id -> StorageServer*
static HashMap *clients = NULL;            // username -> ClientInfo*
static HashMap *file_map = NULL;           // filename -> server_id
static HashMap *file_metadata_map = NULL;  // filename -> FileMetadataRecord*
static pthread_rwlock_t registry_lock = PTHREAD_RWLOCK_INITIALIZER;
static char registry_state_dir[MAX_PATH_LENGTH] = "./data/ns_data";
static time_t metadata_last_flush = 0;
static int metadata_dirty = 0;
static unsigned long long storage_server_rr_counter = 0;

// Internal function declarations
static char *generate_server_id(const char *ip, int nm_port);
static void storage_server_destroy(StorageServer *server);
static void client_info_destroy(ClientInfo *client);
static FileMetadataRecord* file_metadata_get(const char *filename);
static FileMetadataRecord* file_metadata_get_or_create(const char *filename, const char *owner);
static void file_metadata_destroy(FileMetadataRecord *record);
static void registry_mark_metadata_dirty(void);
static void registry_maybe_flush_metadata(int force_flush);
static const char* registry_effective_state_dir(const char *override_dir);
static void registry_clear_metadata_locked(void);
typedef struct {
    HashMap *map;
} RegistryPersistContext;

typedef struct {
    int has_filename;
    FileMetadataRecord record;
} MetadataDraft;

static void metadata_draft_reset(MetadataDraft *draft) {
    if (draft) {
        memset(draft, 0, sizeof(*draft));
    }
}

static int apply_metadata_draft_locked(MetadataDraft *draft) {
    if (!draft || !draft->has_filename) {
        return ERR_OK;
    }

    FileMetadataRecord *stored = calloc(1, sizeof(*stored));
    if (!stored) {
        return ERR_MEMORY_ERROR;
    }

    *stored = draft->record;
    hashmap_put(file_metadata_map, stored->filename, stored);
    return ERR_OK;
}

static int registry_write_metadata(FILE *fp, void *ctx) {
    RegistryPersistContext *persist = ctx;
    if (!persist || !persist->map) {
        return ERR_OK;
    }

    HashMapIterator *iter = hashmap_iterator(persist->map);
    if (!iter) {
        return ERR_OK;
    }

    while (hashmap_iterator_has_next(iter)) {
        char *filename = NULL;
        FileMetadataRecord *record = (FileMetadataRecord*)hashmap_iterator_next(iter, &filename);
        if (!filename || !record) {
            continue;
        }

        fprintf(fp, "FILE %s\n", filename);
        fprintf(fp, "OWNER %s\n", record->owner[0] ? record->owner : "unknown");
        fprintf(fp, "CREATED %lld\n", (long long)record->created_at);
        fprintf(fp, "MODIFIED %lld\n", (long long)record->last_modified);
        fprintf(fp, "ACCESSED %lld\n", (long long)record->last_accessed);
        fprintf(fp, "ACCESSED_BY %s\n", record->last_accessed_by[0] ? record->last_accessed_by : "-");
        fprintf(fp, "END\n");
    }

    hashmap_iterator_destroy(iter);
    return ERR_OK;
}

void registry_set_state_directory(const char *state_dir) {
    pthread_rwlock_wrlock(&registry_lock);
    if (state_dir && *state_dir) {
        SAFE_STRNCPY(registry_state_dir, state_dir, sizeof(registry_state_dir));
    }
    pthread_rwlock_unlock(&registry_lock);
}

int registry_save_metadata(const char *state_dir) {
    const char *root = registry_effective_state_dir(state_dir);
    if (!root || !*root) {
        return ERR_INVALID_REQUEST;
    }

    char path[MAX_PATH_LENGTH];
    snprintf(path, sizeof(path), "%s/metadata/filemeta.db", root);

    pthread_rwlock_rdlock(&registry_lock);
    RegistryPersistContext ctx = { .map = file_metadata_map };
    int rc = persistence_atomic_write(path, ".tmp", registry_write_metadata, &ctx);
    pthread_rwlock_unlock(&registry_lock);

    if (rc == ERR_OK) {
        metadata_dirty = 0;
        metadata_last_flush = time(NULL);
        logger_log(LOG_INFO, "Persisted registry metadata to %s", path);
    } else {
        logger_log(LOG_WARN, "Failed to persist registry metadata to %s (err=%d)", path, rc);
    }
    return rc;
}

int registry_load_metadata(const char *state_dir) {
    const char *root = registry_effective_state_dir(state_dir);
    if (!root || !*root) {
        return ERR_INVALID_REQUEST;
    }

    char path[MAX_PATH_LENGTH];
    snprintf(path, sizeof(path), "%s/metadata/filemeta.db", root);

    FILE *fp = fopen(path, "r");
    if (!fp) {
        logger_log(LOG_INFO, "Metadata file not found at %s, starting clean", path);
        return ERR_OK;
    }

    pthread_rwlock_wrlock(&registry_lock);
    registry_clear_metadata_locked();

    MetadataDraft draft;
    metadata_draft_reset(&draft);
    char line[1024];
    int loaded = 0;

    while (fgets(line, sizeof(line), fp)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '\0') {
            continue;
        }

        if (strncmp(line, "FILE ", 5) == 0) {
            if (draft.has_filename && apply_metadata_draft_locked(&draft) == ERR_OK) {
                loaded++;
            }
            metadata_draft_reset(&draft);
            SAFE_STRNCPY(draft.record.filename, line + 5, sizeof(draft.record.filename));
            draft.has_filename = 1;
        } else if (strncmp(line, "OWNER ", 6) == 0) {
            SAFE_STRNCPY(draft.record.owner, line + 6, sizeof(draft.record.owner));
        } else if (strncmp(line, "CREATED ", 8) == 0) {
            draft.record.created_at = (time_t)strtoll(line + 8, NULL, 10);
        } else if (strncmp(line, "MODIFIED ", 9) == 0) {
            draft.record.last_modified = (time_t)strtoll(line + 9, NULL, 10);
        } else if (strncmp(line, "ACCESSED ", 9) == 0) {
            draft.record.last_accessed = (time_t)strtoll(line + 9, NULL, 10);
        } else if (strncmp(line, "ACCESSED_BY ", 12) == 0) {
            if (strcmp(line + 12, "-") != 0) {
                SAFE_STRNCPY(draft.record.last_accessed_by, line + 12, sizeof(draft.record.last_accessed_by));
            }
        } else if (strcmp(line, "END") == 0) {
            if (draft.has_filename && apply_metadata_draft_locked(&draft) == ERR_OK) {
                loaded++;
            }
            metadata_draft_reset(&draft);
        }
    }

    if (draft.has_filename && apply_metadata_draft_locked(&draft) == ERR_OK) {
        loaded++;
    }

    metadata_dirty = 0;
    metadata_last_flush = time(NULL);
    pthread_rwlock_unlock(&registry_lock);
    fclose(fp);

    logger_log(LOG_INFO, "Loaded %d metadata records from %s", loaded, path);
    return ERR_OK;
}

int registry_init(void) {
    pthread_rwlock_wrlock(&registry_lock);
    
    // Initialize hashmaps
    storage_servers = hashmap_create(100);
    if (!storage_servers) {
        pthread_rwlock_unlock(&registry_lock);
        return ERR_MEMORY_ERROR;
    }
    
    clients = hashmap_create(1000);
    if (!clients) {
        hashmap_destroy(storage_servers);
        storage_servers = NULL;
        pthread_rwlock_unlock(&registry_lock);
        return ERR_MEMORY_ERROR;
    }
    
    file_map = hashmap_create(10000);
    if (!file_map) {
        hashmap_destroy(storage_servers);
        hashmap_destroy(clients);
        storage_servers = NULL;
        clients = NULL;
        pthread_rwlock_unlock(&registry_lock);
        return ERR_MEMORY_ERROR;
    }

    file_metadata_map = hashmap_create(10000);
    if (!file_metadata_map) {
        hashmap_destroy(storage_servers);
        hashmap_destroy(clients);
        hashmap_destroy(file_map);
        storage_servers = NULL;
        clients = NULL;
        file_map = NULL;
        pthread_rwlock_unlock(&registry_lock);
        return ERR_MEMORY_ERROR;
    }
    
    pthread_rwlock_unlock(&registry_lock);
    
    logger_log(LOG_INFO, "Registry system initialized");
    return ERR_OK;
}

void registry_cleanup(void) {
    pthread_rwlock_wrlock(&registry_lock);
    
    if (storage_servers) {
        // Cleanup storage servers
        HashMapIterator *iter = hashmap_iterator(storage_servers);
        while (hashmap_iterator_has_next(iter)) {
            char *key = NULL;
            void *value = hashmap_iterator_next(iter, &key);
            if (value) {
                storage_server_destroy((StorageServer*)value);
            }
        }
        hashmap_iterator_destroy(iter);
        hashmap_destroy(storage_servers);
        storage_servers = NULL;
    }
    
    if (clients) {
        // Cleanup clients
        HashMapIterator *iter = hashmap_iterator(clients);
        while (hashmap_iterator_has_next(iter)) {
            char *key = NULL;
            void *value = hashmap_iterator_next(iter, &key);
            if (value) {
                client_info_destroy((ClientInfo*)value);
            }
        }
        hashmap_iterator_destroy(iter);
        hashmap_destroy(clients);
        clients = NULL;
    }
    
    if (file_map) {
        hashmap_destroy(file_map);
        file_map = NULL;
    }

    if (file_metadata_map) {
        HashMapIterator *iter = hashmap_iterator(file_metadata_map);
        while (hashmap_iterator_has_next(iter)) {
            char *key = NULL;
            FileMetadataRecord *record = (FileMetadataRecord*)hashmap_iterator_next(iter, &key);
            if (record) {
                file_metadata_destroy(record);
            }
        }
        hashmap_iterator_destroy(iter);
        hashmap_destroy(file_metadata_map);
        file_metadata_map = NULL;
    }
    
    pthread_rwlock_unlock(&registry_lock);
    
    logger_log(LOG_INFO, "Registry system cleaned up");
}

int register_storage_server(const char *ip, int nm_port, int client_port, 
                           char **file_list, size_t n_files) {
    if (!ip || nm_port <= 0 || client_port <= 0) {
        return ERR_INVALID_REQUEST;
    }
    
    char *server_id = generate_server_id(ip, nm_port);
    if (!server_id) {
        return ERR_MEMORY_ERROR;
    }
    
    pthread_rwlock_wrlock(&registry_lock);
    
    // Check if server already exists
    StorageServer *existing = (StorageServer*)hashmap_get(storage_servers, server_id);
    if (existing) {
        // Update existing server
        pthread_mutex_lock(&existing->lock);
        existing->last_heartbeat = time(NULL);
        existing->status = 1; // Mark as up
        existing->client_port = client_port; // Update client port if changed
        
        // Clear old file mappings for this server
        HashMapIterator *iter = hashmap_iterator(file_map);
        while (hashmap_iterator_has_next(iter)) {
            char *filename = NULL;
            char *mapped_server_id = (char*)hashmap_iterator_next(iter, &filename);
            if (mapped_server_id && strcmp(mapped_server_id, server_id) == 0) {
                hashmap_remove(file_map, filename);
            }
        }
        hashmap_iterator_destroy(iter);
        
        // Clear old files hashmap
        hashmap_destroy(existing->files);
        existing->files = hashmap_create(n_files + 10);
        
        pthread_mutex_unlock(&existing->lock);
    } else {
        // Create new server
        StorageServer *server = malloc(sizeof(StorageServer));
        if (!server) {
            free(server_id);
            pthread_rwlock_unlock(&registry_lock);
            return ERR_MEMORY_ERROR;
        }
        
        strncpy(server->id, server_id, sizeof(server->id) - 1);
        server->id[sizeof(server->id) - 1] = '\0';
        strncpy(server->ip, ip, sizeof(server->ip) - 1);
        server->ip[sizeof(server->ip) - 1] = '\0';
        server->nm_port = nm_port;
        server->client_port = client_port;
        server->last_heartbeat = time(NULL);
        server->status = 1;
        server->files = hashmap_create(n_files + 10);
        pthread_mutex_init(&server->lock, NULL);
        
        if (!server->files) {
            free(server);
            free(server_id);
            pthread_rwlock_unlock(&registry_lock);
            return ERR_MEMORY_ERROR;
        }
        
        hashmap_put(storage_servers, server_id, server);
        existing = server; // For file registration below
    }
    
    // Register files
    for (size_t i = 0; i < n_files; i++) {
        if (file_list[i] && strlen(file_list[i]) > 0) {
            pthread_mutex_lock(&existing->lock);
            hashmap_put(existing->files, file_list[i], "1");
            pthread_mutex_unlock(&existing->lock);
            
            // Add to global file mapping
            hashmap_put(file_map, file_list[i], strdup(server_id));
        }
    }
    
    pthread_rwlock_unlock(&registry_lock);
    
    logger_log(LOG_INFO, "Storage server registered: %s (%s:%d, client_port=%d, files=%zu)", 
              server_id, ip, nm_port, client_port, n_files);
    
    free(server_id);
    return ERR_OK;
}

int unregister_storage_server(const char *server_id) {
    if (!server_id) {
        return ERR_INVALID_REQUEST;
    }
    
    pthread_rwlock_wrlock(&registry_lock);
    
    StorageServer *server = (StorageServer*)hashmap_get(storage_servers, server_id);
    if (!server) {
        pthread_rwlock_unlock(&registry_lock);
        return ERR_SERVER_NOT_FOUND;
    }
    
    // Remove file mappings for this server
    HashMapIterator *iter = hashmap_iterator(file_map);
    while (hashmap_iterator_has_next(iter)) {
        char *filename = NULL;
        char *mapped_server_id = (char*)hashmap_iterator_next(iter, &filename);
        if (mapped_server_id && strcmp(mapped_server_id, server_id) == 0) {
            hashmap_remove(file_map, filename);
            free(mapped_server_id);
        }
    }
    hashmap_iterator_destroy(iter);
    
    // Remove server from registry
    hashmap_remove(storage_servers, server_id);
    storage_server_destroy(server);
    
    pthread_rwlock_unlock(&registry_lock);
    
    logger_log(LOG_INFO, "Storage server unregistered: %s", server_id);
    return ERR_OK;
}

StorageServer *lookup_best_server_for_file(const char *filename) {
    if (!filename) {
        return NULL;
    }
    
    pthread_rwlock_rdlock(&registry_lock);
    
    char *server_id = (char*)hashmap_get(file_map, filename);
    if (!server_id) {
        pthread_rwlock_unlock(&registry_lock);
        return NULL;
    }
    
    StorageServer *server = (StorageServer*)hashmap_get(storage_servers, server_id);
    
    pthread_rwlock_unlock(&registry_lock);
    
    return server;
}

int register_client(const char *username, const char *ip, int port) {
    if (!username || !ip) {
        return ERR_INVALID_REQUEST;
    }
    
    pthread_rwlock_wrlock(&registry_lock);
    
    ClientInfo *existing = (ClientInfo*)hashmap_get(clients, username);
    if (existing) {
        // Update existing client
        pthread_mutex_lock(&existing->lock);
        strncpy(existing->ip, ip, sizeof(existing->ip) - 1);
        existing->ip[sizeof(existing->ip) - 1] = '\0';
        existing->port = port;
        existing->last_seen = time(NULL);
        pthread_mutex_unlock(&existing->lock);
    } else {
        // Create new client
        ClientInfo *client = malloc(sizeof(ClientInfo));
        if (!client) {
            pthread_rwlock_unlock(&registry_lock);
            return ERR_MEMORY_ERROR;
        }
        
        strncpy(client->username, username, sizeof(client->username) - 1);
        client->username[sizeof(client->username) - 1] = '\0';
        strncpy(client->ip, ip, sizeof(client->ip) - 1);
        client->ip[sizeof(client->ip) - 1] = '\0';
        client->port = port;
        client->last_seen = time(NULL);
        pthread_mutex_init(&client->lock, NULL);
        
        hashmap_put(clients, username, client);
    }
    
    pthread_rwlock_unlock(&registry_lock);
    
    logger_log(LOG_INFO, "Client registered: %s (%s:%d)", username, ip, port);
    return ERR_OK;
}

int unregister_client(const char *username) {
    if (!username) {
        return ERR_INVALID_REQUEST;
    }
    
    pthread_rwlock_wrlock(&registry_lock);
    
    ClientInfo *client = (ClientInfo*)hashmap_get(clients, username);
    if (!client) {
        pthread_rwlock_unlock(&registry_lock);
        return ERR_INVALID_USER;
    }
    
    hashmap_remove(clients, username);
    client_info_destroy(client);
    
    pthread_rwlock_unlock(&registry_lock);
    
    logger_log(LOG_INFO, "Client unregistered: %s", username);
    return ERR_OK;
}

// Internal helper functions
static char *generate_server_id(const char *ip, int nm_port) {
    char *server_id = malloc(128);
    if (!server_id) {
        return NULL;
    }
    snprintf(server_id, 128, "%s:%d", ip, nm_port);
    return server_id;
}

static void storage_server_destroy(StorageServer *server) {
    if (!server) return;
    
    pthread_mutex_destroy(&server->lock);
    if (server->files) {
        hashmap_destroy(server->files);
    }
    free(server);
}

static void client_info_destroy(ClientInfo *client) {
    if (!client) return;
    
    pthread_mutex_destroy(&client->lock);
    free(client);
}

static FileMetadataRecord* file_metadata_get(const char *filename) {
    if (!file_metadata_map || !filename) {
        return NULL;
    }
    return (FileMetadataRecord*)hashmap_get(file_metadata_map, filename);
}

static FileMetadataRecord* file_metadata_get_or_create(const char *filename, const char *owner) {
    if (!filename) {
        return NULL;
    }

    FileMetadataRecord *record = file_metadata_get(filename);
    if (record) {
        if (owner && owner[0] != '\0') {
            SAFE_STRNCPY(record->owner, owner, sizeof(record->owner));
        }
        return record;
    }

    record = calloc(1, sizeof(FileMetadataRecord));
    if (!record) {
        return NULL;
    }

    SAFE_STRNCPY(record->filename, filename, sizeof(record->filename));
    if (owner && owner[0] != '\0') {
        SAFE_STRNCPY(record->owner, owner, sizeof(record->owner));
    } else {
        SAFE_STRNCPY(record->owner, "unknown", sizeof(record->owner));
    }
    record->last_accessed_by[0] = '\0';
    record->created_at = 0;
    record->last_modified = 0;
    record->last_accessed = 0;

    if (hashmap_put(file_metadata_map, filename, record) != 0) {
        free(record);
        return NULL;
    }

    return record;
}

static void file_metadata_destroy(FileMetadataRecord *record) {
    if (record) {
        free(record);
    }
}

static const char* registry_effective_state_dir(const char *override_dir) {
    if (override_dir && *override_dir) {
        return override_dir;
    }
    if (registry_state_dir[0] != '\0') {
        return registry_state_dir;
    }
    return "./data/ns_data";
}

static void registry_mark_metadata_dirty(void) {
    metadata_dirty = 1;
}

static void registry_maybe_flush_metadata(int force_flush) {
    if (!metadata_dirty && !force_flush) {
        return;
    }

    time_t now = time(NULL);
    if (!force_flush && (now - metadata_last_flush) < 2) {
        return;
    }

    if (registry_save_metadata(NULL) == ERR_OK) {
        metadata_dirty = 0;
        metadata_last_flush = now;
    }
}

static void registry_clear_metadata_locked(void) {
    if (!file_metadata_map) {
        return;
    }

    size_t count = hashmap_size(file_metadata_map);
    if (count == 0) {
        return;
    }

    char **keys = calloc(count, sizeof(char*));
    size_t idx = 0;

    HashMapIterator *iter = hashmap_iterator(file_metadata_map);
    while (hashmap_iterator_has_next(iter)) {
        char *key = NULL;
        FileMetadataRecord *record = (FileMetadataRecord*)hashmap_iterator_next(iter, &key);
        if (key && idx < count) {
            keys[idx++] = strdup(key);
        }
        if (record) {
            file_metadata_destroy(record);
        }
    }
    hashmap_iterator_destroy(iter);

    for (size_t i = 0; i < idx; i++) {
        if (keys[i]) {
            hashmap_remove(file_metadata_map, keys[i]);
            free(keys[i]);
        }
    }
    free(keys);
}

// Get any available storage server (for file creation)
StorageServer *get_any_available_storage_server(void) {
    pthread_rwlock_wrlock(&registry_lock);

    StorageServer *selected = NULL;
    HashMapIterator *iter = hashmap_iterator(storage_servers);
    size_t active_count = 0;

    while (iter && hashmap_iterator_has_next(iter)) {
        char *key = NULL;
        StorageServer *server = (StorageServer*)hashmap_iterator_next(iter, &key);
        if (server && server->status == 1) {
            active_count++;
        }
    }

    hashmap_iterator_destroy(iter);

    if (active_count == 0) {
        pthread_rwlock_unlock(&registry_lock);
        return NULL;
    }

    size_t target_index = (size_t)(storage_server_rr_counter % active_count);
    storage_server_rr_counter++;

    iter = hashmap_iterator(storage_servers);
    size_t current_index = 0;

    while (iter && hashmap_iterator_has_next(iter)) {
        char *key = NULL;
        StorageServer *server = (StorageServer*)hashmap_iterator_next(iter, &key);
        if (server && server->status == 1) {
            if (current_index == target_index) {
                selected = server;
                break;
            }
            current_index++;
        }
    }

    hashmap_iterator_destroy(iter);
    pthread_rwlock_unlock(&registry_lock);

    return selected;
}

// Register a file with a specific storage server
int register_file_with_server(const char *filename, const char *server_id) {
    if (!filename || !server_id) {
        return ERR_INVALID_REQUEST;
    }
    
    pthread_rwlock_wrlock(&registry_lock);
    
    // Check if server exists
    StorageServer *server = (StorageServer*)hashmap_get(storage_servers, server_id);
    if (!server) {
        pthread_rwlock_unlock(&registry_lock);
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Add file to server's file list
    pthread_mutex_lock(&server->lock);
    hashmap_put(server->files, filename, "1");
    pthread_mutex_unlock(&server->lock);
    
    // Add to global file mapping
    hashmap_put(file_map, filename, strdup(server_id));
    
    pthread_rwlock_unlock(&registry_lock);
    
    logger_log(LOG_INFO, "File registered: %s on server %s", filename, server_id);
    return ERR_OK;
}

// Get all files in the system
int registry_get_all_files(char ***filenames, int *count) {
    if (!filenames || !count) {
        return ERR_INVALID_REQUEST;
    }
    
    pthread_rwlock_rdlock(&registry_lock);
    
    // Check if file_map is initialized
    if (!file_map) {
        pthread_rwlock_unlock(&registry_lock);
        *filenames = NULL;
        *count = 0;
        return ERR_OK;
    }
    
    // Count files
    int file_count = 0;
    HashMapIterator *iter = hashmap_iterator(file_map);
    while (hashmap_iterator_has_next(iter)) {
        char *key = NULL;
        hashmap_iterator_next(iter, &key);
        if (key) file_count++;
    }
    hashmap_iterator_destroy(iter);
    
    if (file_count == 0) {
        pthread_rwlock_unlock(&registry_lock);
        *filenames = NULL;
        *count = 0;
        return ERR_OK;
    }
    
    // Allocate array
    *filenames = malloc(file_count * sizeof(char*));
    if (!*filenames) {
        pthread_rwlock_unlock(&registry_lock);
        return ERR_MEMORY_ERROR;
    }
    
    // Fill array
    int idx = 0;
    iter = hashmap_iterator(file_map);
    while (hashmap_iterator_has_next(iter)) {
        char *key = NULL;
        hashmap_iterator_next(iter, &key);
        if (key && idx < file_count) {
            (*filenames)[idx] = strdup(key);
            idx++;
        }
    }
    hashmap_iterator_destroy(iter);
    
    pthread_rwlock_unlock(&registry_lock);
    
    *count = idx;
    return ERR_OK;
}

// Remove a file from the registry
int registry_remove_file(const char *filename) {
    if (!filename) {
        return ERR_INVALID_REQUEST;
    }
    
    pthread_rwlock_wrlock(&registry_lock);
    
    if (!file_map) {
        pthread_rwlock_unlock(&registry_lock);
        return ERR_FILE_NOT_FOUND;
    }
    
    // Remove from file_map
    char *server_id = (char*)hashmap_get(file_map, filename);
    if (server_id) {
        hashmap_remove(file_map, filename);
        
        // Also remove from the storage server's files list
        StorageServer *server = (StorageServer*)hashmap_get(storage_servers, server_id);
        if (server) {
            pthread_mutex_lock(&server->lock);
            if (server->files) {
                hashmap_remove(server->files, filename);
            }
            pthread_mutex_unlock(&server->lock);
        }
        
        // Remove metadata tracking as well
        FileMetadataRecord *record = file_metadata_get(filename);
        if (record) {
            hashmap_remove(file_metadata_map, filename);
            file_metadata_destroy(record);
        }

        pthread_rwlock_unlock(&registry_lock);
        logger_log(LOG_DEBUG, "Registry removed file: %s", filename);
        return ERR_OK;
    }
    
    pthread_rwlock_unlock(&registry_lock);
    return ERR_FILE_NOT_FOUND;
}

// Get all registered clients
int registry_get_all_clients(char ***usernames, int *count) {
    if (!usernames || !count) {
        return ERR_INVALID_REQUEST;
    }
    
    pthread_rwlock_rdlock(&registry_lock);
    
    // Count clients
    int client_count = 0;
    HashMapIterator *iter = hashmap_iterator(clients);
    while (hashmap_iterator_has_next(iter)) {
        char *key = NULL;
        hashmap_iterator_next(iter, &key);
        if (key) client_count++;
    }
    hashmap_iterator_destroy(iter);
    
    if (client_count == 0) {
        pthread_rwlock_unlock(&registry_lock);
        *usernames = NULL;
        *count = 0;
        return ERR_OK;
    }
    
    // Allocate array
    *usernames = malloc(client_count * sizeof(char*));
    if (!*usernames) {
        pthread_rwlock_unlock(&registry_lock);
        return ERR_MEMORY_ERROR;
    }
    
    // Fill array
    int idx = 0;
    iter = hashmap_iterator(clients);
    while (hashmap_iterator_has_next(iter)) {
        char *key = NULL;
        hashmap_iterator_next(iter, &key);
        if (key && idx < client_count) {
            (*usernames)[idx] = strdup(key);
            idx++;
        }
    }
    hashmap_iterator_destroy(iter);
    
    pthread_rwlock_unlock(&registry_lock);
    
    *count = idx;
    return ERR_OK;
}

int registry_init_file_metadata(const char *filename, const char *owner) {
    if (!filename || !owner) {
        return ERR_INVALID_REQUEST;
    }

    pthread_rwlock_wrlock(&registry_lock);
    FileMetadataRecord *record = file_metadata_get_or_create(filename, owner);
    if (!record) {
        pthread_rwlock_unlock(&registry_lock);
        return ERR_MEMORY_ERROR;
    }

    time_t now = time(NULL);
    SAFE_STRNCPY(record->owner, owner, sizeof(record->owner));
    SAFE_STRNCPY(record->last_accessed_by, owner, sizeof(record->last_accessed_by));
    record->created_at = now;
    record->last_modified = now;
    record->last_accessed = now;

    pthread_rwlock_unlock(&registry_lock);
    registry_mark_metadata_dirty();
    registry_maybe_flush_metadata(0);
    return ERR_OK;
}

int registry_touch_file_access(const char *filename, const char *username) {
    if (!filename || !username) {
        return ERR_INVALID_REQUEST;
    }

    pthread_rwlock_wrlock(&registry_lock);
    FileMetadataRecord *record = file_metadata_get_or_create(filename, NULL);
    if (!record) {
        pthread_rwlock_unlock(&registry_lock);
        return ERR_MEMORY_ERROR;
    }

    record->last_accessed = time(NULL);
    SAFE_STRNCPY(record->last_accessed_by, username, sizeof(record->last_accessed_by));

    pthread_rwlock_unlock(&registry_lock);
    registry_mark_metadata_dirty();
    registry_maybe_flush_metadata(0);
    return ERR_OK;
}

int registry_touch_file_modified(const char *filename, const char *username) {
    if (!filename || !username) {
        return ERR_INVALID_REQUEST;
    }

    pthread_rwlock_wrlock(&registry_lock);
    FileMetadataRecord *record = file_metadata_get_or_create(filename, NULL);
    if (!record) {
        pthread_rwlock_unlock(&registry_lock);
        return ERR_MEMORY_ERROR;
    }

    time_t now = time(NULL);
    record->last_modified = now;
    record->last_accessed = now;
    SAFE_STRNCPY(record->last_accessed_by, username, sizeof(record->last_accessed_by));

    pthread_rwlock_unlock(&registry_lock);
    registry_mark_metadata_dirty();
    registry_maybe_flush_metadata(0);
    return ERR_OK;
}

int registry_get_file_metadata(const char *filename, FileMetadataRecord *out_meta) {
    if (!filename || !out_meta) {
        return ERR_INVALID_REQUEST;
    }

    pthread_rwlock_rdlock(&registry_lock);
    FileMetadataRecord *record = file_metadata_get(filename);
    if (!record) {
        pthread_rwlock_unlock(&registry_lock);
        return ERR_FILE_NOT_FOUND;
    }

    memcpy(out_meta, record, sizeof(FileMetadataRecord));
    pthread_rwlock_unlock(&registry_lock);
    return ERR_OK;
}

int registry_remove_file_metadata(const char *filename) {
    if (!filename) {
        return ERR_INVALID_REQUEST;
    }

    pthread_rwlock_wrlock(&registry_lock);
    FileMetadataRecord *record = file_metadata_get(filename);
    if (!record) {
        pthread_rwlock_unlock(&registry_lock);
        return ERR_FILE_NOT_FOUND;
    }

    hashmap_remove(file_metadata_map, filename);
    file_metadata_destroy(record);
    pthread_rwlock_unlock(&registry_lock);
    registry_mark_metadata_dirty();
    registry_maybe_flush_metadata(0);
    return ERR_OK;
}

// Get file owner from metadata
const char* registry_get_file_owner(const char *filename) {
    static __thread char owner_buffer[MAX_USERNAME_LENGTH];
    owner_buffer[0] = '\0';

    pthread_rwlock_rdlock(&registry_lock);
    FileMetadataRecord *record = file_metadata_get(filename);
    if (record) {
        SAFE_STRNCPY(owner_buffer, record->owner, sizeof(owner_buffer));
    } else {
        SAFE_STRNCPY(owner_buffer, "unknown", sizeof(owner_buffer));
    }
    pthread_rwlock_unlock(&registry_lock);

    return owner_buffer;
}

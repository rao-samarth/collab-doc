// Keeps a cache
// of filename to storage server mappings for quick lookup.
// Most used at head
// Least used at tail
// Kick out from tail when size exceeded, move most recently used to head

#include "../../include/basic.h"
#include "../../include/hashmap.h"
#include "../../include/error.h"
#include "../../include/logger.h"

// Cache entry structure
typedef struct CacheEntry {
    char *filename;           // Filename key
    char *server_id;         // Server ID value
    time_t last_accessed;    // LRU timestamp
    struct CacheEntry *prev; // LRU linked list
    struct CacheEntry *next;
} CacheEntry;

// Cache manager structure
typedef struct CacheManager {
    HashMap *entries;        // filename -> CacheEntry*
    CacheEntry *lru_head;   // Most recently used
    CacheEntry *lru_tail;   // Least recently used
    size_t capacity;        // Maximum number of entries
    size_t size;           // Current number of entries
    pthread_rwlock_t lock;  // Read-write lock for concurrent access
} CacheManager;

// Global cache instance
static CacheManager *cache_manager = NULL;

// Internal function declarations
static void cache_entry_destroy(CacheEntry *entry);
static void cache_lru_move_to_head(CacheEntry *entry);
static void cache_lru_remove(CacheEntry *entry);
static void cache_lru_add_to_head(CacheEntry *entry);
static void cache_evict_lru(void);

int cache_init(size_t capacity) {
    if (capacity == 0) {
        return ERR_INVALID_REQUEST;
    }
    
    cache_manager = malloc(sizeof(CacheManager));
    if (!cache_manager) {
        return ERR_MEMORY_ERROR;
    }
    
    cache_manager->entries = hashmap_create(capacity);
    if (!cache_manager->entries) {
        free(cache_manager);
        cache_manager = NULL;
        return ERR_MEMORY_ERROR;
    }
    
    cache_manager->lru_head = NULL;
    cache_manager->lru_tail = NULL;
    cache_manager->capacity = capacity;
    cache_manager->size = 0;
    
    if (pthread_rwlock_init(&cache_manager->lock, NULL) != 0) {
        hashmap_destroy(cache_manager->entries);
        free(cache_manager);
        cache_manager = NULL;
        return ERR_INTERNAL_ERROR;
    }
    
    logger_log(LOG_INFO, "Cache system initialized with capacity %zu", capacity);
    return ERR_OK;
}

void cache_cleanup(void) {
    if (!cache_manager) {
        return;
    }
    
    pthread_rwlock_wrlock(&cache_manager->lock);
    
    // Clear all entries
    CacheEntry *current = cache_manager->lru_head;
    while (current) {
        CacheEntry *next = current->next;
        cache_entry_destroy(current);
        current = next;
    }
    
    hashmap_destroy(cache_manager->entries);
    
    pthread_rwlock_unlock(&cache_manager->lock);
    pthread_rwlock_destroy(&cache_manager->lock);
    
    free(cache_manager);
    cache_manager = NULL;
    
    logger_log(LOG_INFO, "Cache system cleaned up");
}

char *file_map_get(const char *filename) {
    if (!filename || !cache_manager) {
        return NULL;
    }
    
    pthread_rwlock_wrlock(&cache_manager->lock);
    
    CacheEntry *entry = (CacheEntry*)hashmap_get(cache_manager->entries, filename);
    if (!entry) {
        pthread_rwlock_unlock(&cache_manager->lock);
        return NULL;
    }
    
    // Update LRU position
    cache_lru_move_to_head(entry);
    entry->last_accessed = time(NULL);
    
    // Return a copy of the server ID
    char *result = strdup(entry->server_id);
    
    pthread_rwlock_unlock(&cache_manager->lock);
    
    logger_log(LOG_DEBUG, "Cache hit for file: %s -> %s", filename, entry->server_id);
    return result;
}

int file_map_put(const char *filename, const char *server_id) {
    if (!filename || !server_id || !cache_manager) {
        return ERR_INVALID_REQUEST;
    }
    
    pthread_rwlock_wrlock(&cache_manager->lock);
    
    // Check if entry already exists
    CacheEntry *existing = (CacheEntry*)hashmap_get(cache_manager->entries, filename);
    if (existing) {
        // Update existing entry
        free(existing->server_id);
        existing->server_id = strdup(server_id);
        existing->last_accessed = time(NULL);
        cache_lru_move_to_head(existing);
        
        pthread_rwlock_unlock(&cache_manager->lock);
        logger_log(LOG_DEBUG, "Cache updated: %s -> %s", filename, server_id);
        return ERR_OK;
    }
    
    // Create new entry
    CacheEntry *entry = malloc(sizeof(CacheEntry));
    if (!entry) {
        pthread_rwlock_unlock(&cache_manager->lock);
        return ERR_MEMORY_ERROR;
    }
    
    entry->filename = strdup(filename);
    entry->server_id = strdup(server_id);
    entry->last_accessed = time(NULL);
    entry->prev = NULL;
    entry->next = NULL;
    
    if (!entry->filename || !entry->server_id) {
        cache_entry_destroy(entry);
        pthread_rwlock_unlock(&cache_manager->lock);
        return ERR_MEMORY_ERROR;
    }
    
    // Check if we need to evict
    if (cache_manager->size >= cache_manager->capacity) {
        cache_evict_lru();
    }
    
    // Add to cache
    hashmap_put(cache_manager->entries, filename, entry);
    cache_lru_add_to_head(entry);
    cache_manager->size++;
    
    pthread_rwlock_unlock(&cache_manager->lock);
    
    logger_log(LOG_DEBUG, "Cache added: %s -> %s", filename, server_id);
    return ERR_OK;
}

int file_map_remove(const char *filename) {
    if (!filename || !cache_manager) {
        return ERR_INVALID_REQUEST;
    }
    
    pthread_rwlock_wrlock(&cache_manager->lock);
    
    CacheEntry *entry = (CacheEntry*)hashmap_get(cache_manager->entries, filename);
    if (!entry) {
        pthread_rwlock_unlock(&cache_manager->lock);
        return ERR_FILE_NOT_FOUND;
    }
    
    // Remove from hashmap and LRU list
    hashmap_remove(cache_manager->entries, filename);
    cache_lru_remove(entry);
    cache_manager->size--;
    
    cache_entry_destroy(entry);
    
    pthread_rwlock_unlock(&cache_manager->lock);
    
    logger_log(LOG_DEBUG, "Cache removed: %s", filename);
    return ERR_OK;
}

void cache_persist(const char *path) {
    if (!path || !cache_manager) {
        return;
    }
    
    pthread_rwlock_rdlock(&cache_manager->lock);
    
    FILE *file = fopen(path, "w");
    if (!file) {
        pthread_rwlock_unlock(&cache_manager->lock);
        logger_log(LOG_ERROR, "Failed to open cache file for writing: %s", path);
        return;
    }
    
    CacheEntry *current = cache_manager->lru_head;
    while (current) {
        fprintf(file, "%s|%s|%ld\n", current->filename, current->server_id, current->last_accessed);
        current = current->next;
    }
    
    fclose(file);
    pthread_rwlock_unlock(&cache_manager->lock);
    
    logger_log(LOG_INFO, "Cache persisted to %s (%zu entries)", path, cache_manager->size);
}

int cache_load(const char *path) {
    if (!path || !cache_manager) {
        return ERR_INVALID_REQUEST;
    }
    
    FILE *file = fopen(path, "r");
    if (!file) {
        logger_log(LOG_INFO, "Cache file not found, starting with empty cache: %s", path);
        return ERR_OK; // Not an error, just empty cache
    }
    
    char line[512];
    int loaded_count = 0;
    
    while (fgets(line, sizeof(line), file)) {
        // Remove newline
        line[strcspn(line, "\n")] = '\0';
        
        char *filename = strtok(line, "|");
        char *server_id = strtok(NULL, "|");
        char *timestamp_str = strtok(NULL, "|");
        
        if (filename && server_id && timestamp_str) {
            if (file_map_put(filename, server_id) == ERR_OK) {
                loaded_count++;
            }
        }
    }
    
    fclose(file);
    
    logger_log(LOG_INFO, "Cache loaded from %s (%d entries)", path, loaded_count);
    return ERR_OK;
}

// Internal helper functions
static void cache_entry_destroy(CacheEntry *entry) {
    if (!entry) return;
    
    free(entry->filename);
    free(entry->server_id);
    free(entry);
}

static void cache_lru_move_to_head(CacheEntry *entry) {
    if (!entry || entry == cache_manager->lru_head) {
        return;
    }
    
    // Remove from current position
    cache_lru_remove(entry);
    
    // Add to head
    cache_lru_add_to_head(entry);
}

static void cache_lru_remove(CacheEntry *entry) {
    if (!entry) return;
    
    if (entry->prev) {
        entry->prev->next = entry->next;
    } else {
        cache_manager->lru_head = entry->next;
    }
    
    if (entry->next) {
        entry->next->prev = entry->prev;
    } else {
        cache_manager->lru_tail = entry->prev;
    }
    
    entry->prev = NULL;
    entry->next = NULL;
}

static void cache_lru_add_to_head(CacheEntry *entry) {
    if (!entry) return;
    
    entry->next = cache_manager->lru_head;
    entry->prev = NULL;
    
    if (cache_manager->lru_head) {
        cache_manager->lru_head->prev = entry;
    } else {
        cache_manager->lru_tail = entry;
    }
    
    cache_manager->lru_head = entry;
}

static void cache_evict_lru(void) {
    if (!cache_manager->lru_tail) {
        return;
    }
    
    CacheEntry *lru = cache_manager->lru_tail;
    
    // Remove from hashmap
    hashmap_remove(cache_manager->entries, lru->filename);
    
    // Remove from LRU list
    cache_lru_remove(lru);
    
    cache_manager->size--;
    
    logger_log(LOG_DEBUG, "Evicted LRU entry: %s", lru->filename);
    cache_entry_destroy(lru);
}

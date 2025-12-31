// general utility functions for string operations and timestamp formatting

#include "../include/basic.h"
#include "../include/logger.h"
#include "../include/hashmap.h"
#include "../include/access.h"
#include <ctype.h>

// Global logger state
static FILE *global_log_file = NULL;
static pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;

// Global access manager
AccessManager *access_manager = NULL;

// Simple logger implementation
int logger_init(const char *logfile) {
    pthread_mutex_lock(&log_mutex);
    if (global_log_file && global_log_file != stderr) {
        fclose(global_log_file);
    }
    global_log_file = fopen(logfile, "a");
    if (!global_log_file) {
        global_log_file = stderr;
        pthread_mutex_unlock(&log_mutex);
        return -1;
    }
    pthread_mutex_unlock(&log_mutex);
    return 0;
}

void logger_log(LogLevel level, const char *fmt, ...) {
    (void)level; // Suppress unused parameter warning
    va_list args;
    va_start(args, fmt);
    
    pthread_mutex_lock(&log_mutex);
    if (global_log_file) {
        time_t now = time(NULL);
        char timestamp[64];
        strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", localtime(&now));
        fprintf(global_log_file, "[%s] ", timestamp);
        vfprintf(global_log_file, fmt, args);
        fprintf(global_log_file, "\n");
        fflush(global_log_file);
    }
    pthread_mutex_unlock(&log_mutex);
    
    va_end(args);
}

void logger_cleanup(void) {
    pthread_mutex_lock(&log_mutex);
    if (global_log_file && global_log_file != stderr) {
        fclose(global_log_file);
        global_log_file = NULL;
    }
    pthread_mutex_unlock(&log_mutex);
}

// Simple hashmap implementation (hash table)
#define HASHMAP_DEFAULT_SIZE 256
#define HASHMAP_LOAD_FACTOR 0.75

typedef struct HashMapNode {
    char *key;
    void *value;
    struct HashMapNode *next;
} HashMapNode;

struct HashMap {
    HashMapNode **buckets;
    size_t size;
    size_t capacity;
    pthread_mutex_t mutex;
};

struct HashMapIterator {
    HashMap *map;
    size_t bucket_index;
    HashMapNode *current_node;
};

static unsigned int hash_function(const char *key) {
    unsigned int hash = 5381;
    int c;
    while ((c = *key++)) {
        hash = ((hash << 5) + hash) + c;
    }
    return hash;
}

HashMap *hashmap_create(size_t initial_capacity) {
    HashMap *map = malloc(sizeof(HashMap));
    if (!map) return NULL;
    
    if (initial_capacity == 0) initial_capacity = HASHMAP_DEFAULT_SIZE;
    
    map->buckets = calloc(initial_capacity, sizeof(HashMapNode*));
    if (!map->buckets) {
        free(map);
        return NULL;
    }
    
    map->size = 0;
    map->capacity = initial_capacity;
    pthread_mutex_init(&map->mutex, NULL);
    
    return map;
}

void hashmap_destroy(HashMap *map) {
    if (!map) return;
    
    pthread_mutex_lock(&map->mutex);
    for (size_t i = 0; i < map->capacity; i++) {
        HashMapNode *node = map->buckets[i];
        while (node) {
            HashMapNode *next = node->next;
            free(node->key);
            free(node);
            node = next;
        }
    }
    free(map->buckets);
    pthread_mutex_unlock(&map->mutex);
    pthread_mutex_destroy(&map->mutex);
    free(map);
}

int hashmap_put(HashMap *map, const char *key, void *value) {
    if (!map || !key) return -1;
    
    pthread_mutex_lock(&map->mutex);
    
    unsigned int hash = hash_function(key);
    size_t index = hash % map->capacity;
    
    HashMapNode *node = map->buckets[index];
    while (node) {
        if (strcmp(node->key, key) == 0) {
            node->value = value;
            pthread_mutex_unlock(&map->mutex);
            return 0;
        }
        node = node->next;
    }
    
    HashMapNode *new_node = malloc(sizeof(HashMapNode));
    if (!new_node) {
        pthread_mutex_unlock(&map->mutex);
        return -1;
    }
    
    new_node->key = strdup(key);
    if (!new_node->key) {
        free(new_node);
        pthread_mutex_unlock(&map->mutex);
        return -1;
    }
    
    new_node->value = value;
    new_node->next = map->buckets[index];
    map->buckets[index] = new_node;
    map->size++;
    
    pthread_mutex_unlock(&map->mutex);
    return 0;
}

void *hashmap_get(HashMap *map, const char *key) {
    if (!map || !key) return NULL;
    
    pthread_mutex_lock(&map->mutex);
    
    unsigned int hash = hash_function(key);
    size_t index = hash % map->capacity;
    
    HashMapNode *node = map->buckets[index];
    while (node) {
        if (strcmp(node->key, key) == 0) {
            void *value = node->value;
            pthread_mutex_unlock(&map->mutex);
            return value;
        }
        node = node->next;
    }
    
    pthread_mutex_unlock(&map->mutex);
    return NULL;
}

int hashmap_remove(HashMap *map, const char *key) {
    if (!map || !key) return -1;
    
    pthread_mutex_lock(&map->mutex);
    
    unsigned int hash = hash_function(key);
    size_t index = hash % map->capacity;
    
    HashMapNode *node = map->buckets[index];
    HashMapNode *prev = NULL;
    
    while (node) {
        if (strcmp(node->key, key) == 0) {
            if (prev) {
                prev->next = node->next;
            } else {
                map->buckets[index] = node->next;
            }
            free(node->key);
            free(node);
            map->size--;
            pthread_mutex_unlock(&map->mutex);
            return 0;
        }
        prev = node;
        node = node->next;
    }
    
    pthread_mutex_unlock(&map->mutex);
    return -1;
}

size_t hashmap_size(HashMap *map) {
    if (!map) return 0;
    
    pthread_mutex_lock(&map->mutex);
    size_t size = map->size;
    pthread_mutex_unlock(&map->mutex);
    
    return size;
}

HashMapIterator *hashmap_iterator(HashMap *map) {
    if (!map) return NULL;
    
    HashMapIterator *iter = malloc(sizeof(HashMapIterator));
    if (!iter) return NULL;
    
    iter->map = map;
    iter->bucket_index = 0;
    iter->current_node = NULL;
    
    // Find first non-empty bucket
    for (size_t i = 0; i < map->capacity; i++) {
        if (map->buckets[i]) {
            iter->bucket_index = i;
            iter->current_node = map->buckets[i];
            break;
        }
    }
    
    return iter;
}

int hashmap_iterator_has_next(HashMapIterator *iter) {
    return iter && iter->current_node != NULL;
}

void *hashmap_iterator_next(HashMapIterator *iter, char **key_out) {
    if (!iter || !iter->current_node) return NULL;
    
    HashMapNode *node = iter->current_node;
    if (key_out) {
        *key_out = node->key;
    }
    void *value = node->value;
    
    // Move to next node
    if (node->next) {
        iter->current_node = node->next;
    } else {
        // Find next non-empty bucket
        iter->current_node = NULL;
        for (size_t i = iter->bucket_index + 1; i < iter->map->capacity; i++) {
            if (iter->map->buckets[i]) {
                iter->bucket_index = i;
                iter->current_node = iter->map->buckets[i];
                break;
            }
        }
    }
    
    return value;
}

void hashmap_iterator_destroy(HashMapIterator *iter) {
    if (iter) {
        free(iter);
    }
}

// Username normalization functions for case-insensitive comparison
void normalize_username(char *dest, const char *src, size_t dest_size) {
    if (!dest || !src || dest_size == 0) {
        return;
    }
    
    size_t i = 0;
    while (src[i] && i < dest_size - 1) {
        dest[i] = tolower((unsigned char)src[i]);
        i++;
    }
    dest[i] = '\0';
}

int username_equals(const char *user1, const char *user2) {
    if (!user1 || !user2) {
        return 0;
    }
    
    char normalized1[MAX_USERNAME_LENGTH];
    char normalized2[MAX_USERNAME_LENGTH];
    
    normalize_username(normalized1, user1, sizeof(normalized1));
    normalize_username(normalized2, user2, sizeof(normalized2));
    
    return strcmp(normalized1, normalized2) == 0;
}
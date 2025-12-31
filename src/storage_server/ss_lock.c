// implements per-sentence locking using mutexes for concurrent write operations

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>
#include <errno.h>
#include "ss_logger.h"
#include "../../include/error.h"

#define MAX_LOCKED_FILES 1024
#define MAX_SENTENCES_PER_FILE 10000
#define LOCK_TIMEOUT_SECONDS 30

// Structure to track locked sentences in a file
typedef struct {
    char filename[256];
    pthread_mutex_t **sentence_locks;  // Array of pointers to mutexes, one per sentence
    int *lock_owners;                  // Array tracking which client owns each lock (-1 = free)
    time_t *lock_times;                // Array tracking when each lock was acquired
    int capacity;                      // Allocated slots in arrays
    int num_sentences;                 // Logical sentence count for bookkeeping
    pthread_mutex_t file_mutex;        // Mutex to protect this structure
    int in_use;
} FileLockInfo;

// Global lock registry
static FileLockInfo g_file_locks[MAX_LOCKED_FILES];
static pthread_mutex_t g_registry_mutex = PTHREAD_MUTEX_INITIALIZER;
static int g_initialized = 0;

// Initialize the locking system
void ss_lock_init(void) {
    pthread_mutex_lock(&g_registry_mutex);
    if (!g_initialized) {
        for (int i = 0; i < MAX_LOCKED_FILES; i++) {
            g_file_locks[i].in_use = 0;
            g_file_locks[i].sentence_locks = NULL;
            g_file_locks[i].lock_owners = NULL;
            g_file_locks[i].lock_times = NULL;
            pthread_mutex_init(&g_file_locks[i].file_mutex, NULL);
        }
        g_initialized = 1;
        ss_log_info("Sentence locking system initialized");
    }
    pthread_mutex_unlock(&g_registry_mutex);
}

// Get or create lock info for a file
static int ensure_sentence_capacity(FileLockInfo *info, int required) {
    if (!info) {
        return -1;
    }

    if (required <= info->capacity) {
        if (required > info->num_sentences) {
            info->num_sentences = required;
        }
        return 0;
    }

    int new_capacity = info->capacity;
    while (new_capacity < required) {
        new_capacity = (new_capacity > 0) ? new_capacity * 2 : 16;
        if (new_capacity > MAX_SENTENCES_PER_FILE) {
            new_capacity = MAX_SENTENCES_PER_FILE;
            break;
        }
    }

    if (new_capacity > MAX_SENTENCES_PER_FILE) {
        new_capacity = MAX_SENTENCES_PER_FILE;
    }

    if (required > MAX_SENTENCES_PER_FILE) {
        ss_log_error("Lock registry", "Requested sentence capacity exceeds maximum");
        return -1;
    }

    pthread_mutex_lock(&info->file_mutex);

    pthread_mutex_t **new_locks = realloc(info->sentence_locks, new_capacity * sizeof(pthread_mutex_t *));
    if (!new_locks) {
        pthread_mutex_unlock(&info->file_mutex);
        ss_log_error("Lock registry", "Failed to expand lock pointers array");
        return -1;
    }
    info->sentence_locks = new_locks;

    int *new_owners = realloc(info->lock_owners, new_capacity * sizeof(int));
    if (!new_owners) {
        pthread_mutex_unlock(&info->file_mutex);
        ss_log_error("Lock registry", "Failed to expand lock owners array");
        return -1;
    }
    info->lock_owners = new_owners;

    time_t *new_times = realloc(info->lock_times, new_capacity * sizeof(time_t));
    if (!new_times) {
        pthread_mutex_unlock(&info->file_mutex);
        ss_log_error("Lock registry", "Failed to expand lock timestamps array");
        return -1;
    }
    info->lock_times = new_times;

    for (int i = info->capacity; i < new_capacity; i++) {
        info->sentence_locks[i] = malloc(sizeof(pthread_mutex_t));
        if (!info->sentence_locks[i]) {
            pthread_mutex_unlock(&info->file_mutex);
            ss_log_error("Lock registry", "Failed to allocate mutex pointer");
            return -1;
        }
        pthread_mutex_init(info->sentence_locks[i], NULL);
        info->lock_owners[i] = -1;
        info->lock_times[i] = 0;
    }

    info->capacity = new_capacity;
    if (required > info->num_sentences) {
        info->num_sentences = required;
    }

    pthread_mutex_unlock(&info->file_mutex);
    return 0;
}

static FileLockInfo* get_file_lock_info(const char *filename, int num_sentences) {
    pthread_mutex_lock(&g_registry_mutex);
    
    // Look for existing entry
    for (int i = 0; i < MAX_LOCKED_FILES; i++) {
        if (g_file_locks[i].in_use && strcmp(g_file_locks[i].filename, filename) == 0) {
            FileLockInfo *info = &g_file_locks[i];
            pthread_mutex_unlock(&g_registry_mutex);
            if (ensure_sentence_capacity(info, num_sentences) != 0) {
                ss_log_error("Lock registry", "Failed to ensure sentence capacity for existing file");
                return NULL;
            }
            return info;
        }
    }
    
    // Find free slot
    for (int i = 0; i < MAX_LOCKED_FILES; i++) {
        if (!g_file_locks[i].in_use) {
            strncpy(g_file_locks[i].filename, filename, sizeof(g_file_locks[i].filename) - 1);
            g_file_locks[i].filename[sizeof(g_file_locks[i].filename) - 1] = '\0';
            
            FileLockInfo *info = &g_file_locks[i];
            info->capacity = 0;
            info->num_sentences = 0;
            info->sentence_locks = NULL;
            info->lock_owners = NULL;
            info->lock_times = NULL;
            info->in_use = 1;
            pthread_mutex_unlock(&g_registry_mutex);
            if (ensure_sentence_capacity(info, num_sentences > 0 ? num_sentences : 1) != 0) {
                ss_log_error("Lock registry", "Failed to initialize lock arrays for file");
                return NULL;
            }
            ss_log_info("Created lock registry for file: %s with %d sentences", filename, num_sentences);
            return info;
        }
    }
    
    pthread_mutex_unlock(&g_registry_mutex);
    ss_log_error("Lock registry full", "Cannot create lock info for file");
    return NULL;
}

// Acquire a sentence lock
int ss_lock_acquire(const char *filename, int sentence_index, int client_id, int num_sentences) {
    if (!g_initialized) {
        ss_lock_init();
    }
    
    if (sentence_index < 0 || sentence_index >= MAX_SENTENCES_PER_FILE) {
        ss_log_error("Lock acquire", "Invalid sentence index");
        return ERR_LOCK_FAILED;
    }
    
    FileLockInfo *info = get_file_lock_info(filename, num_sentences > sentence_index + 1 ? num_sentences : sentence_index + 1);
    if (!info) {
        return ERR_LOCK_FAILED;
    }
    
    if (sentence_index >= info->num_sentences) {
        ss_log_error("Lock acquire", "Sentence index out of range");
        return ERR_LOCK_FAILED;
    }
    
    pthread_mutex_lock(&info->file_mutex);
    int current_owner = info->lock_owners[sentence_index];
    time_t acquired_at = info->lock_times[sentence_index];
    pthread_mutex_unlock(&info->file_mutex);

    if (current_owner >= 0 && current_owner != client_id) {
        time_t now = time(NULL);
        if (acquired_at > 0 && now - acquired_at > LOCK_TIMEOUT_SECONDS) {
            ss_log_warning("Lock timeout for sentence %d in file %s, attempting takeover",
                          sentence_index, filename);
            if (pthread_mutex_trylock(info->sentence_locks[sentence_index]) == 0) {
                pthread_mutex_lock(&info->file_mutex);
                info->lock_owners[sentence_index] = client_id;
                info->lock_times[sentence_index] = now;
                pthread_mutex_unlock(&info->file_mutex);
                ss_log_info("Lock acquired on file %s, sentence %d by client %d after timeout",
                            filename, sentence_index, client_id);
                return ERR_OK;
            }
            ss_log_warning("Mutex still held after timeout for file %s sentence %d", filename, sentence_index);
            return ERR_ALREADY_LOCKED;
        }
        return ERR_ALREADY_LOCKED;
    }

    int rc = pthread_mutex_trylock(info->sentence_locks[sentence_index]);
    if (rc != 0) {
        if (rc == EBUSY) {
            return ERR_ALREADY_LOCKED;
        }
        ss_log_error("Lock acquire", "pthread_mutex_trylock failed");
        return ERR_LOCK_FAILED;
    }

    pthread_mutex_lock(&info->file_mutex);
    info->lock_owners[sentence_index] = client_id;
    info->lock_times[sentence_index] = time(NULL);
    pthread_mutex_unlock(&info->file_mutex);

    ss_log_info("Lock acquired on file %s, sentence %d by client %d",
                filename, sentence_index, client_id);
    return ERR_OK;
}

// Release a sentence lock
int ss_lock_release(const char *filename, int sentence_index, int client_id) {
    if (!g_initialized) {
        return ERR_LOCK_FAILED;
    }
    
    pthread_mutex_lock(&g_registry_mutex);
    
    FileLockInfo *info = NULL;
    for (int i = 0; i < MAX_LOCKED_FILES; i++) {
        if (g_file_locks[i].in_use && strcmp(g_file_locks[i].filename, filename) == 0) {
            info = &g_file_locks[i];
            break;
        }
    }
    
    pthread_mutex_unlock(&g_registry_mutex);
    
    if (!info || sentence_index < 0 || sentence_index >= info->num_sentences) {
        ss_log_error("Lock release", "Invalid file or sentence index");
        return ERR_LOCK_FAILED;
    }
    
    pthread_mutex_lock(&info->file_mutex);
    
    if (info->lock_owners[sentence_index] != client_id) {
        ss_log_warning("Lock release attempted by non-owner (client %d, actual owner %d)", 
                      client_id, info->lock_owners[sentence_index]);
        pthread_mutex_unlock(&info->file_mutex);
        return ERR_NOT_LOCKED;
    }
    
    info->lock_owners[sentence_index] = -1;
    info->lock_times[sentence_index] = 0;
    pthread_mutex_unlock(&info->file_mutex);
    
    pthread_mutex_unlock(info->sentence_locks[sentence_index]);
    
    ss_log_info("Lock released on file %s, sentence %d by client %d", 
                filename, sentence_index, client_id);
    return ERR_OK;
}

// Ensure registry tracks the latest sentence count for a file
void ss_lock_update_sentence_count(const char *filename, int num_sentences) {
    if (!filename || num_sentences < 0) {
        return;
    }

    if (!g_initialized) {
        ss_lock_init();
    }

    int target_sentences = (num_sentences > 0) ? num_sentences : 1;
    get_file_lock_info(filename, target_sentences);
}

// Check if a sentence is locked
int ss_lock_is_locked(const char *filename, int sentence_index) {
    if (!g_initialized) {
        return 0;
    }
    
    pthread_mutex_lock(&g_registry_mutex);
    
    FileLockInfo *info = NULL;
    for (int i = 0; i < MAX_LOCKED_FILES; i++) {
        if (g_file_locks[i].in_use && strcmp(g_file_locks[i].filename, filename) == 0) {
            info = &g_file_locks[i];
            break;
        }
    }
    
    pthread_mutex_unlock(&g_registry_mutex);
    
    if (!info || sentence_index >= info->num_sentences) {
        return 0;
    }
    
    pthread_mutex_lock(&info->file_mutex);
    int is_locked = (info->lock_owners[sentence_index] >= 0);
    pthread_mutex_unlock(&info->file_mutex);
    
    return is_locked;
}

// Cleanup locks for a file
void ss_lock_cleanup_file(const char *filename) {
    pthread_mutex_lock(&g_registry_mutex);
    
    for (int i = 0; i < MAX_LOCKED_FILES; i++) {
        if (g_file_locks[i].in_use && strcmp(g_file_locks[i].filename, filename) == 0) {
            pthread_mutex_lock(&g_file_locks[i].file_mutex);
            
            if (g_file_locks[i].sentence_locks) {
                for (int j = 0; j < g_file_locks[i].capacity; j++) {
                    if (g_file_locks[i].sentence_locks[j]) {
                        pthread_mutex_destroy(g_file_locks[i].sentence_locks[j]);
                        free(g_file_locks[i].sentence_locks[j]);
                    }
                }
                free(g_file_locks[i].sentence_locks);
            }
            
            free(g_file_locks[i].lock_owners);
            free(g_file_locks[i].lock_times);
            g_file_locks[i].sentence_locks = NULL;
            g_file_locks[i].lock_owners = NULL;
            g_file_locks[i].lock_times = NULL;
            g_file_locks[i].capacity = 0;
            g_file_locks[i].num_sentences = 0;
            
            pthread_mutex_unlock(&g_file_locks[i].file_mutex);
            g_file_locks[i].in_use = 0;
            
            ss_log_info("Cleaned up locks for file: %s", filename);
            break;
        }
    }
    
    pthread_mutex_unlock(&g_registry_mutex);
}
// maintains undo history stack per file and implements the UNDO command

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include "ss_logger.h"

#define MAX_UNDO_FILES 1024
#define MAX_UNDO_CONTENT_SIZE (10 * 1024 * 1024)  // 10MB per undo entry

// Structure to store undo information for a single file
typedef struct {
    char filename[256];
    char *previous_content;    // Full content snapshot before last change
    size_t content_size;
    pthread_mutex_t mutex;
    int in_use;
} UndoInfo;

// Global undo registry
static UndoInfo g_undo_registry[MAX_UNDO_FILES];
static pthread_mutex_t g_registry_mutex = PTHREAD_MUTEX_INITIALIZER;
static int g_initialized = 0;

// Initialize the undo system
void ss_undo_init(void) {
    pthread_mutex_lock(&g_registry_mutex);
    if (!g_initialized) {
        for (int i = 0; i < MAX_UNDO_FILES; i++) {
            g_undo_registry[i].in_use = 0;
            g_undo_registry[i].previous_content = NULL;
            g_undo_registry[i].content_size = 0;
            pthread_mutex_init(&g_undo_registry[i].mutex, NULL);
        }
        g_initialized = 1;
        ss_log_info("Undo system initialized");
    }
    pthread_mutex_unlock(&g_registry_mutex);
}

// Save the current state of a file before modification
int ss_undo_save_state(const char *filename, const char *content, size_t content_size) {
    if (!g_initialized) {
        ss_undo_init();
    }
    
    if (!filename || !content || content_size > MAX_UNDO_CONTENT_SIZE) {
        ss_log_error("Undo save", "Invalid parameters");
        return -1;
    }
    
    pthread_mutex_lock(&g_registry_mutex);
    
    // Look for existing entry
    UndoInfo *info = NULL;
    for (int i = 0; i < MAX_UNDO_FILES; i++) {
        if (g_undo_registry[i].in_use && strcmp(g_undo_registry[i].filename, filename) == 0) {
            info = &g_undo_registry[i];
            break;
        }
    }
    
    // If not found, find free slot
    if (!info) {
        for (int i = 0; i < MAX_UNDO_FILES; i++) {
            if (!g_undo_registry[i].in_use) {
                info = &g_undo_registry[i];
                strncpy(info->filename, filename, sizeof(info->filename) - 1);
                info->filename[sizeof(info->filename) - 1] = '\0';
                info->in_use = 1;
                break;
            }
        }
    }
    
    pthread_mutex_unlock(&g_registry_mutex);
    
    if (!info) {
        ss_log_error("Undo save", "Registry full");
        return -1;
    }
    
    pthread_mutex_lock(&info->mutex);
    
    // Free old content if exists
    if (info->previous_content) {
        free(info->previous_content);
    }
    
    size_t alloc_size = (content_size > 0) ? content_size : 1;
    info->previous_content = malloc(alloc_size);
    if (!info->previous_content) {
        ss_log_error("Undo save", "Memory allocation failed");
        pthread_mutex_unlock(&info->mutex);
        return -1;
    }
    
    if (content_size > 0) {
        memcpy(info->previous_content, content, content_size);
    } else {
        info->previous_content[0] = '\0';
    }
    info->content_size = content_size;
    
    pthread_mutex_unlock(&info->mutex);
    
    ss_log_info("Saved undo state for file: %s (%zu bytes)", filename, content_size);
    return 0;
}

// Restore the previous state of a file (undo)
int ss_undo_restore_state(const char *filename, char **content, size_t *content_size) {
    if (!g_initialized) {
        ss_log_error("Undo restore", "System not initialized");
        return -1;
    }
    
    if (!filename || !content || !content_size) {
        ss_log_error("Undo restore", "Invalid parameters");
        return -1;
    }
    
    pthread_mutex_lock(&g_registry_mutex);
    
    // Find entry
    UndoInfo *info = NULL;
    for (int i = 0; i < MAX_UNDO_FILES; i++) {
        if (g_undo_registry[i].in_use && strcmp(g_undo_registry[i].filename, filename) == 0) {
            info = &g_undo_registry[i];
            break;
        }
    }
    
    pthread_mutex_unlock(&g_registry_mutex);
    
    if (!info) {
        ss_log_error("Undo restore", "No undo information found");
        return -1;
    }
    
    pthread_mutex_lock(&info->mutex);
    
    if (!info->previous_content) {
        ss_log_error("Undo restore", "No previous state saved");
        pthread_mutex_unlock(&info->mutex);
        return -1;
    }
    
    size_t alloc_size = (info->content_size > 0) ? info->content_size : 1;
    *content = malloc(alloc_size);
    if (!*content) {
        ss_log_error("Undo restore", "Memory allocation failed");
        pthread_mutex_unlock(&info->mutex);
        return -1;
    }
    
    if (info->content_size > 0) {
        memcpy(*content, info->previous_content, info->content_size);
    } else {
        (*content)[0] = '\0';
    }
    *content_size = info->content_size;
    
    // Clear undo state (single-level undo as per spec)
    free(info->previous_content);
    info->previous_content = NULL;
    info->content_size = 0;
    
    pthread_mutex_unlock(&info->mutex);
    
    ss_log_info("Restored previous state for file: %s (%zu bytes)", filename, *content_size);
    return 0;
}

// Check if undo is available for a file
int ss_undo_has_state(const char *filename) {
    if (!g_initialized) {
        return 0;
    }
    
    pthread_mutex_lock(&g_registry_mutex);
    
    for (int i = 0; i < MAX_UNDO_FILES; i++) {
        if (g_undo_registry[i].in_use && strcmp(g_undo_registry[i].filename, filename) == 0) {
            pthread_mutex_lock(&g_undo_registry[i].mutex);
            int has_state = (g_undo_registry[i].previous_content != NULL);
            pthread_mutex_unlock(&g_undo_registry[i].mutex);
            pthread_mutex_unlock(&g_registry_mutex);
            return has_state;
        }
    }
    
    pthread_mutex_unlock(&g_registry_mutex);
    return 0;
}

// Cleanup undo info for a file
void ss_undo_cleanup_file(const char *filename) {
    pthread_mutex_lock(&g_registry_mutex);
    
    for (int i = 0; i < MAX_UNDO_FILES; i++) {
        if (g_undo_registry[i].in_use && strcmp(g_undo_registry[i].filename, filename) == 0) {
            pthread_mutex_lock(&g_undo_registry[i].mutex);
            
            if (g_undo_registry[i].previous_content) {
                free(g_undo_registry[i].previous_content);
                g_undo_registry[i].previous_content = NULL;
            }
            
            g_undo_registry[i].content_size = 0;
            g_undo_registry[i].in_use = 0;
            
            pthread_mutex_unlock(&g_undo_registry[i].mutex);
            
            ss_log_info("Cleaned up undo info for file: %s", filename);
            break;
        }
    }
    
    pthread_mutex_unlock(&g_registry_mutex);
}
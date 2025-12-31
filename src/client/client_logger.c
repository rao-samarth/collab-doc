/**
 * OSN Course Project - Distributed File System
 * Client Logger Implementation
 * 
 * Handles client-side logging of commands, errors, and timing information.
 */

#include "../../include/basic.h"
#include "../../include/protocol.h"
#include "../../include/error.h"
#include "../../include/client.h"

static FILE *g_log_file = NULL;
static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;

/**
 * Get current timestamp string
 */
static void get_timestamp(char *buffer, size_t size) {
    time_t now = time(NULL);
    struct tm *tm_info = localtime(&now);
    strftime(buffer, size, "%Y-%m-%d %H:%M:%S", tm_info);
}

/**
 * Write log entry to file
 */
static void write_log(const char *level, const char *format, va_list args) {
    if (!g_log_file) {
        return;
    }
    
    pthread_mutex_lock(&g_log_mutex);
    
    // Get timestamp
    char timestamp[64];
    get_timestamp(timestamp, sizeof(timestamp));
    
    // Write timestamp and level
    fprintf(g_log_file, "[%s] [%s] ", timestamp, level);
    
    // Write formatted message
    vfprintf(g_log_file, format, args);
    fprintf(g_log_file, "\n");
    
    // Flush to ensure immediate write
    fflush(g_log_file);
    
    pthread_mutex_unlock(&g_log_mutex);
}

/**
 * Initialize client logger
 */
int client_logger_init(const char *log_file) {
    if (!log_file) {
        return ERR_INVALID_REQUEST;
    }
    
    // Create logs directory if it doesn't exist
    struct stat st = {0};
    if (stat("logs", &st) == -1) {
        if (mkdir("logs", 0755) != 0 && errno != EEXIST) {
            fprintf(stderr, "Warning: Failed to create logs directory\n");
        }
    }
    
    // Open log file in append mode
    g_log_file = fopen(log_file, "a");
    if (!g_log_file) {
        fprintf(stderr, "Warning: Failed to open log file: %s\n", log_file);
        return ERR_INTERNAL_ERROR;
    }
    
    // Log initialization
    pthread_mutex_lock(&g_log_mutex);
    
    char timestamp[64];
    get_timestamp(timestamp, sizeof(timestamp));
    
    fprintf(g_log_file, "\n");
    fprintf(g_log_file, "========================================\n");
    fprintf(g_log_file, "Client started at %s\n", timestamp);
    fprintf(g_log_file, "========================================\n");
    fflush(g_log_file);
    
    pthread_mutex_unlock(&g_log_mutex);
    
    return ERR_OK;
}

/**
 * Log a client operation
 */
void client_log_operation(const char *username, const char *command, 
                         const char *status, const char *details) {
    if (!g_log_file) {
        return;
    }
    
    pthread_mutex_lock(&g_log_mutex);
    
    char timestamp[64];
    get_timestamp(timestamp, sizeof(timestamp));
    
    fprintf(g_log_file, "[%s] [OPERATION] User=%s | Command=\"%s\" | Status=%s", 
            timestamp, username ? username : "unknown", 
            command ? command : "", status ? status : "");
    
    if (details && strlen(details) > 0) {
        fprintf(g_log_file, " | Details: %s", details);
    }
    
    fprintf(g_log_file, "\n");
    fflush(g_log_file);
    
    pthread_mutex_unlock(&g_log_mutex);
}

/**
 * Log a network event
 */
void client_log_network(const char *event_type, const char *remote_ip, 
                       int remote_port, const char *details) {
    if (!g_log_file) {
        return;
    }
    
    pthread_mutex_lock(&g_log_mutex);
    
    char timestamp[64];
    get_timestamp(timestamp, sizeof(timestamp));
    
    fprintf(g_log_file, "[%s] [NETWORK] Event=%s | Remote=%s:%d", 
            timestamp, event_type ? event_type : "UNKNOWN",
            remote_ip ? remote_ip : "0.0.0.0", remote_port);
    
    if (details && strlen(details) > 0) {
        fprintf(g_log_file, " | %s", details);
    }
    
    fprintf(g_log_file, "\n");
    fflush(g_log_file);
    
    pthread_mutex_unlock(&g_log_mutex);
}

/**
 * Log an error
 */
void client_log_error(int error_code, const char *message) {
    if (!g_log_file) {
        return;
    }
    
    pthread_mutex_lock(&g_log_mutex);
    
    char timestamp[64];
    get_timestamp(timestamp, sizeof(timestamp));
    
    fprintf(g_log_file, "[%s] [ERROR] Code=%d | Message=\"%s\" | Description: %s\n", 
            timestamp, error_code, message ? message : "",
            error_string(error_code));
    fflush(g_log_file);
    
    pthread_mutex_unlock(&g_log_mutex);
}

/**
 * Close client logger
 */
void client_logger_close(void) {
    if (g_log_file) {
        pthread_mutex_lock(&g_log_mutex);
        
        char timestamp[64];
        get_timestamp(timestamp, sizeof(timestamp));
        
        fprintf(g_log_file, "========================================\n");
        fprintf(g_log_file, "Client stopped at %s\n", timestamp);
        fprintf(g_log_file, "========================================\n\n");
        fflush(g_log_file);
        
        fclose(g_log_file);
        g_log_file = NULL;
        
        pthread_mutex_unlock(&g_log_mutex);
    }
}

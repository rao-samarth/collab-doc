#include "../../include/basic.h"
#include "../../include/logger.h"
#include "../../include/error.h"

// Name Server specific logging wrapper

// Forward declarations
void nm_log_info(const char *fmt, ...);
void nm_log_warn(const char *fmt, ...);
void nm_log_error(const char *fmt, ...);
void nm_log_debug(const char *fmt, ...);

// Global logging state
static FILE *nm_log_file = NULL;
static pthread_mutex_t nm_log_mutex = PTHREAD_MUTEX_INITIALIZER;
static char nm_log_buffer[2048];

void nm_log_init(const char *logfile) {
    pthread_mutex_lock(&nm_log_mutex);
    
    if (nm_log_file) {
        fclose(nm_log_file);
    }
    
    nm_log_file = fopen(logfile, "a");
    if (!nm_log_file) {
        fprintf(stderr, "Warning: Failed to open Name Server log file: %s\n", logfile);
        nm_log_file = stderr; // Fallback to stderr
    }
    
    pthread_mutex_unlock(&nm_log_mutex);
    
    nm_log_info("Name Server logging initialized: %s", logfile);
}

void nm_log_cleanup(void) {
    pthread_mutex_lock(&nm_log_mutex);
    
    if (nm_log_file && nm_log_file != stderr && nm_log_file != stdout) {
        fclose(nm_log_file);
    }
    nm_log_file = NULL;
    
    pthread_mutex_unlock(&nm_log_mutex);
}

static void nm_log_write(const char *level, const char *fmt, va_list args) {
    pthread_mutex_lock(&nm_log_mutex);
    
    if (!nm_log_file) {
        nm_log_file = stderr;
    }
    
    // Get current timestamp
    struct timeval tv;
    gettimeofday(&tv, NULL);
    
    struct tm *tm_info = localtime(&tv.tv_sec);
    char timestamp[32];
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", tm_info);
    
    // Format the message
    vsnprintf(nm_log_buffer, sizeof(nm_log_buffer), fmt, args);
    
    // Write log entry with timestamp, level, PID, and message
    fprintf(nm_log_file, "%s.%03d [%s] [NM:%d] %s\n", 
            timestamp, (int)(tv.tv_usec / 1000), level, getpid(), nm_log_buffer);
    
    fflush(nm_log_file);
    
    pthread_mutex_unlock(&nm_log_mutex);
}

void nm_log_info(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    nm_log_write("INFO", fmt, args);
    va_end(args);
}

void nm_log_warn(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    nm_log_write("WARN", fmt, args);
    va_end(args);
}

void nm_log_error(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    nm_log_write("ERROR", fmt, args);
    va_end(args);
}

void nm_log_debug(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    nm_log_write("DEBUG", fmt, args);
    va_end(args);
}

void nm_log_request(const char *client_ip, int client_port, const char *username, 
                   const char *operation, int status) {
    if (!client_ip || !operation) {
        return;
    }
    
    const char *username_str = username ? username : "anonymous";
    const char *status_str = (status == ERR_OK) ? "SUCCESS" : "FAILED";
    
    nm_log_info("REQUEST %s:%d user=%s op=%s status=%s (%d)", 
               client_ip, client_port, username_str, operation, status_str, status);
}

void nm_log_server_event(const char *server_id, const char *event, const char *details) {
    if (!server_id || !event) {
        return;
    }
    
    const char *details_str = details ? details : "";
    nm_log_info("SERVER %s event=%s %s", server_id, event, details_str);
}

void nm_log_access_event(const char *username, const char *filename, const char *action, 
                        int granted) {
    if (!username || !filename || !action) {
        return;
    }
    
    const char *result = granted ? "GRANTED" : "DENIED";
    nm_log_info("ACCESS user=%s file=%s action=%s result=%s", 
               username, filename, action, result);
}

void nm_log_file_operation(const char *username, const char *filename, const char *operation, 
                          const char *server_id, int status) {
    if (!username || !filename || !operation) {
        return;
    }
    
    const char *server_str = server_id ? server_id : "unknown";
    const char *status_str = (status == ERR_OK) ? "SUCCESS" : "FAILED";
    
    nm_log_info("FILE_OP user=%s file=%s op=%s server=%s status=%s (%d)", 
               username, filename, operation, server_str, status_str, status);
}

void nm_log_cache_event(const char *filename, const char *event, const char *server_id) {
    if (!filename || !event) {
        return;
    }
    
    const char *server_str = server_id ? server_id : "none";
    nm_log_debug("CACHE file=%s event=%s server=%s", filename, event, server_str);
}

void nm_log_execution(const char *username, const char *filename, int success, 
                     size_t output_size) {
    if (!username || !filename) {
        return;
    }
    
    const char *result = success ? "SUCCESS" : "FAILED";
    nm_log_info("EXEC user=%s file=%s result=%s output_size=%zu", 
               username, filename, result, output_size);
}

void nm_log_statistics(size_t active_servers, size_t registered_clients, 
                      size_t cached_files, size_t total_requests) {
    nm_log_info("STATS servers=%zu clients=%zu cached_files=%zu total_requests=%zu",
               active_servers, registered_clients, cached_files, total_requests);
}
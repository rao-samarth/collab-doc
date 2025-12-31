// logs all Storage Server events including connections, file operations, and errors

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <errno.h>
#include <unistd.h>

#include "../../include/basic.h"

#define DEFAULT_LOG_DIR "data/ss_data/logs"
#define DEFAULT_LOG_FILE DEFAULT_LOG_DIR "/ss_log.txt"
#define MAX_LOG_ENTRY 2048

static char log_dir_path[MAX_PATH_LENGTH] = DEFAULT_LOG_DIR;
static char log_file_path[MAX_PATH_LENGTH] = DEFAULT_LOG_FILE;

// Log levels
typedef enum {
    LOG_INFO,
    LOG_SUCCESS,
    LOG_WARNING,
    LOG_ERROR,
    LOG_DEBUG,
    LOG_REQUEST,
    LOG_RESPONSE,
    LOG_ACK
} LogLevel;

// Get current timestamp
static void get_timestamp(char *buffer, size_t size) {
    time_t now = time(NULL);
    struct tm *tm_info = localtime(&now);
    strftime(buffer, size, "%Y-%m-%d %H:%M:%S", tm_info);
}

// Get log level string
static const char* get_log_level_string(LogLevel level) {
    switch(level) {
        case LOG_INFO: return "INFO";
        case LOG_SUCCESS: return "SUCCESS";
        case LOG_WARNING: return "WARNING";
        case LOG_ERROR: return "ERROR";
        case LOG_DEBUG: return "DEBUG";
        case LOG_REQUEST: return "REQUEST";
        case LOG_RESPONSE: return "RESPONSE";
        case LOG_ACK: return "ACK";
        default: return "UNKNOWN";
    }
}

// Initialize logging system
int ss_logger_init(const char *log_dir) {
    if (log_dir && *log_dir) {
        SAFE_STRNCPY(log_dir_path, log_dir, sizeof(log_dir_path));
        if (snprintf(log_file_path, sizeof(log_file_path), "%s/ss_log.txt", log_dir_path) >= (int)sizeof(log_file_path)) {
            fprintf(stderr, "Log file path too long for %s\n", log_dir);
            return -1;
        }
    } else {
        SAFE_STRNCPY(log_dir_path, DEFAULT_LOG_DIR, sizeof(log_dir_path));
        SAFE_STRNCPY(log_file_path, DEFAULT_LOG_FILE, sizeof(log_file_path));
    }

    // Create log directory if it doesn't exist
    struct stat st = {0};
    if (stat(log_dir_path, &st) == -1) {
        if (mkdir(log_dir_path, 0755) != 0 && errno != EEXIST) {
            perror("Failed to create log directory");
            return -1;
        }
    } else if (!S_ISDIR(st.st_mode)) {
        fprintf(stderr, "Log path %s exists but is not a directory\n", log_dir_path);
        return -1;
    }
    
    // Create or append to log file
    FILE *log_file = fopen(log_file_path, "a");
    if (log_file == NULL) {
        perror("Failed to open log file");
        return -1;
    }
    
    char timestamp[64];
    get_timestamp(timestamp, sizeof(timestamp));
    fprintf(log_file, "\n========== Storage Server Started [%s] ==========\n", timestamp);
    fclose(log_file);
    
    printf("[%s] Logging system initialized\n", timestamp);
    return 0;
}

// Generic logging function
void ss_log(LogLevel level, const char *format, ...) {
    char timestamp[64];
    char log_entry[MAX_LOG_ENTRY];
    char formatted_message[MAX_LOG_ENTRY];
    
    get_timestamp(timestamp, sizeof(timestamp));
    
    // Format the message with variable arguments
    va_list args;
    va_start(args, format);
    vsnprintf(formatted_message, sizeof(formatted_message), format, args);
    va_end(args);
    
    // Create log entry
    snprintf(log_entry, sizeof(log_entry), "[%s] [%s] %s\n", 
             timestamp, get_log_level_string(level), formatted_message);
    
    // Write to file
    FILE *log_file = fopen(log_file_path, "a");
    if (log_file != NULL) {
        fprintf(log_file, "%s", log_entry);
        fclose(log_file);
    }
    
    // Also print to terminal
    printf("%s", log_entry);
}

// Log connection event
void ss_log_connection(const char *remote_ip, int remote_port, const char *connection_type) {
    ss_log(LOG_INFO, "Connection established - Type: %s, Remote: %s:%d", 
           connection_type, remote_ip, remote_port);
}

// Log disconnection event
void ss_log_disconnection(const char *remote_ip, int remote_port, const char *reason) {
    ss_log(LOG_INFO, "Connection closed - Remote: %s:%d, Reason: %s", 
           remote_ip, remote_port, reason);
}

// Log registration with Name Server
void ss_log_registration(const char *nm_ip, int nm_port, const char *ss_ip, 
                         int ss_nm_port, int ss_client_port, int file_count) {
    ss_log(LOG_REQUEST, "Registering with Name Server - NM: %s:%d, SS_IP: %s, NM_Port: %d, Client_Port: %d, Files: %d",
           nm_ip, nm_port, ss_ip, ss_nm_port, ss_client_port, file_count);
}

// Log registration response
void ss_log_registration_response(const char *response, int success) {
    if (success) {
        ss_log(LOG_SUCCESS, "Registration successful - Response: %s", response);
    } else {
        ss_log(LOG_ERROR, "Registration failed - Response: %s", response);
    }
}

// Log file operation request
void ss_log_file_operation(const char *operation, const char *file_path, 
                           const char *client_ip, int client_port) {
    ss_log(LOG_REQUEST, "File operation - Operation: %s, File: %s, Client: %s:%d",
           operation, file_path, client_ip, client_port);
}

// Log file operation result
void ss_log_file_operation_result(const char *operation, const char *file_path, 
                                  int success, const char *message) {
    if (success) {
        ss_log(LOG_SUCCESS, "File operation completed - Operation: %s, File: %s, Result: %s",
               operation, file_path, message);
    } else {
        ss_log(LOG_ERROR, "File operation failed - Operation: %s, File: %s, Error: %s",
               operation, file_path, message);
    }
}

// Log request received
void ss_log_request(const char *request_type, const char *details, 
                   const char *source_ip, int source_port) {
    ss_log(LOG_REQUEST, "Request received - Type: %s, Details: %s, Source: %s:%d",
           request_type, details, source_ip, source_port);
}

// Log response sent
void ss_log_response(const char *request_type, const char *response, 
                    const char *dest_ip, int dest_port) {
    ss_log(LOG_RESPONSE, "Response sent - Type: %s, Response: %s, Destination: %s:%d",
           request_type, response, dest_ip, dest_port);
}

// Log acknowledgment
void ss_log_ack(const char *ack_type, const char *details) {
    ss_log(LOG_ACK, "Acknowledgment - Type: %s, Details: %s", ack_type, details);
}

// Log error
void ss_log_error(const char *error_context, const char *error_message) {
    ss_log(LOG_ERROR, "Error - Context: %s, Message: %s", error_context, error_message);
}

// Log warning
void ss_log_warning(const char *format, ...) {
    char formatted_message[MAX_LOG_ENTRY];
    
    va_list args;
    va_start(args, format);
    vsnprintf(formatted_message, sizeof(formatted_message), format, args);
    va_end(args);
    
    ss_log(LOG_WARNING, "%s", formatted_message);
}

// Log info
void ss_log_info(const char *format, ...) {
    char formatted_message[MAX_LOG_ENTRY];
    
    va_list args;
    va_start(args, format);
    vsnprintf(formatted_message, sizeof(formatted_message), format, args);
    va_end(args);
    
    ss_log(LOG_INFO, "%s", formatted_message);
}

// Log debug information
void ss_log_debug(const char *format, ...) {
    char formatted_message[MAX_LOG_ENTRY];
    
    va_list args;
    va_start(args, format);
    vsnprintf(formatted_message, sizeof(formatted_message), format, args);
    va_end(args);
    
    ss_log(LOG_DEBUG, "%s", formatted_message);
}

// Log server initialization
void ss_log_init(const char *ss_ip, int nm_port, int client_port, const char *storage_path) {
    ss_log(LOG_INFO, "Storage Server initialized - IP: %s, NM_Port: %d, Client_Port: %d, Storage: %s",
           ss_ip, nm_port, client_port, storage_path);
}

// Log server shutdown
void ss_log_shutdown(const char *reason) {
    char timestamp[64];
    get_timestamp(timestamp, sizeof(timestamp));
    
    ss_log(LOG_INFO, "Storage Server shutting down - Reason: %s", reason);
    
    FILE *log_file = fopen(log_file_path, "a");
    if (log_file != NULL) {
        fprintf(log_file, "========== Storage Server Stopped [%s] ==========\n\n", timestamp);
        fclose(log_file);
    }
}

// Log heartbeat
void ss_log_heartbeat(const char *nm_ip, int nm_port, int success) {
    if (success) {
        ss_log(LOG_DEBUG, "Heartbeat sent to Name Server - NM: %s:%d", nm_ip, nm_port);
    } else {
        ss_log(LOG_WARNING, "Heartbeat failed - NM: %s:%d", nm_ip, nm_port);
    }
}

// Log data statistics
void ss_log_statistics(int total_requests, int successful_ops, int failed_ops, 
                       int active_connections) {
    ss_log(LOG_INFO, "Statistics - Total Requests: %d, Success: %d, Failed: %d, Active Connections: %d",
           total_requests, successful_ops, failed_ops, active_connections);
}
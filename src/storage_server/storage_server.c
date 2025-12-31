/**
 * Storage Server Implementation - Refactored
 * 
 * This storage server has two main listeners:
 * 1. NM Command Listener (nm_port): Handles commands from Name Server (CREATE, DELETE, etc.)
 * 2. Client Listener (client_port): Handles direct client connections (READ, WRITE, STREAM)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <pthread.h>
#include <ctype.h>
#include "ss_logger.h"
#include "ss_persistence.h"
#include "../../include/protocol.h"
#include "../../include/error.h"

#define BUFFER_SIZE 4096
#define MAX_PENDING_CONNECTIONS 10

// Global variable for graceful shutdown
volatile sig_atomic_t keep_running = 1;

// Storage server configuration
typedef struct {
    char ip_address[INET_ADDRSTRLEN];
    int nm_port;           // Port for Name Server commands
    int client_port;       // Port for Client connections
    char storage_path[MAX_PATH_LENGTH];
    char data_root[MAX_PATH_LENGTH];
    char log_dir[MAX_PATH_LENGTH];
    char metadata_dir[MAX_PATH_LENGTH];
    int nm_listener_socket;
    int client_listener_socket;
} StorageServerConfig;

StorageServerConfig g_config;  // Global config (non-static to allow external access)

static void trim_trailing_slashes(char *path) {
    if (!path) {
        return;
    }
    size_t len = strlen(path);
    while (len > 1 && path[len - 1] == '/') {
        path[len - 1] = '\0';
        len--;
    }
}

static int configure_paths_from_name(const char *name) {
    const char *effective = (name && *name) ? name : "ss_data";

    if (snprintf(g_config.data_root, sizeof(g_config.data_root), "./data/%s", effective) >= (int)sizeof(g_config.data_root)) {
        fprintf(stderr, "Data root path too long for %s\n", effective);
        return -1;
    }
    if (snprintf(g_config.storage_path, sizeof(g_config.storage_path), "%s/files", g_config.data_root) >= (int)sizeof(g_config.storage_path)) {
        fprintf(stderr, "Storage path too long for %s\n", effective);
        return -1;
    }
    if (snprintf(g_config.log_dir, sizeof(g_config.log_dir), "%s/logs", g_config.data_root) >= (int)sizeof(g_config.log_dir)) {
        fprintf(stderr, "Log directory path too long for %s\n", effective);
        return -1;
    }
    if (snprintf(g_config.metadata_dir, sizeof(g_config.metadata_dir), "%s/metadata", g_config.data_root) >= (int)sizeof(g_config.metadata_dir)) {
        fprintf(stderr, "Metadata directory path too long for %s\n", effective);
        return -1;
    }
    return 0;
}

static int configure_paths_from_storage_path(const char *path) {
    if (!path || !*path) {
        return configure_paths_from_name(NULL);
    }

    char trimmed[MAX_PATH_LENGTH];
    if (snprintf(trimmed, sizeof(trimmed), "%s", path) >= (int)sizeof(trimmed)) {
        fprintf(stderr, "Provided storage path too long: %s\n", path);
        return -1;
    }
    trim_trailing_slashes(trimmed);

    if (snprintf(g_config.storage_path, sizeof(g_config.storage_path), "%s", trimmed) >= (int)sizeof(g_config.storage_path)) {
        fprintf(stderr, "Failed to store storage path %s\n", trimmed);
        return -1;
    }

    char root_copy[MAX_PATH_LENGTH];
    if (snprintf(root_copy, sizeof(root_copy), "%s", trimmed) >= (int)sizeof(root_copy)) {
        fprintf(stderr, "Failed to cache root path for %s\n", trimmed);
        return -1;
    }
    trim_trailing_slashes(root_copy);

    char *slash = strrchr(root_copy, '/');
    if (!slash) {
        fprintf(stderr, "Storage path must include a parent directory: %s\n", path);
        return -1;
    }
    *slash = '\0';
    if (root_copy[0] == '\0') {
        snprintf(root_copy, sizeof(root_copy), "/");
    }

    if (snprintf(g_config.data_root, sizeof(g_config.data_root), "%s", root_copy) >= (int)sizeof(g_config.data_root)) {
        fprintf(stderr, "Data root too long: %s\n", root_copy);
        return -1;
    }
    if (snprintf(g_config.log_dir, sizeof(g_config.log_dir), "%s/logs", g_config.data_root) >= (int)sizeof(g_config.log_dir)) {
        fprintf(stderr, "Log directory too long for %s\n", g_config.data_root);
        return -1;
    }
    if (snprintf(g_config.metadata_dir, sizeof(g_config.metadata_dir), "%s/metadata", g_config.data_root) >= (int)sizeof(g_config.metadata_dir)) {
        fprintf(stderr, "Metadata directory too long for %s\n", g_config.data_root);
        return -1;
    }
    return 0;
}

static int configure_storage_paths(const char *arg) {
    if (arg && strchr(arg, '/')) {
        return configure_paths_from_storage_path(arg);
    }
    return configure_paths_from_name(arg);
}

static int ensure_directory_exists(const char *path) {
    struct stat st;
    if (stat(path, &st) == 0) {
        if (!S_ISDIR(st.st_mode)) {
            fprintf(stderr, "%s exists but is not a directory\n", path);
            return -1;
        }
        return 0;
    }

    if (mkdir(path, 0755) != 0) {
        if (errno == EEXIST) {
            return 0;
        }
        perror("Failed to create directory");
        fprintf(stderr, "Path: %s\n", path);
        return -1;
    }
    return 0;
}

static int ensure_storage_directories(void) {
    if (strncmp(g_config.data_root, "./data", 6) == 0 || strncmp(g_config.data_root, "data/", 5) == 0) {
        if (ensure_directory_exists("./data") != 0) {
            return -1;
        }
    }

    if (ensure_directory_exists(g_config.data_root) != 0) {
        return -1;
    }
    if (ensure_directory_exists(g_config.storage_path) != 0) {
        return -1;
    }
    if (ensure_directory_exists(g_config.log_dir) != 0) {
        return -1;
    }
    if (ensure_directory_exists(g_config.metadata_dir) != 0) {
        return -1;
    }

    char backups_dir[MAX_PATH_LENGTH];
    if (snprintf(backups_dir, sizeof(backups_dir), "%s/backups", g_config.metadata_dir) >= (int)sizeof(backups_dir)) {
        fprintf(stderr, "Metadata backup path too long under %s\n", g_config.metadata_dir);
        return -1;
    }
    if (ensure_directory_exists(backups_dir) != 0) {
        return -1;
    }

    return 0;
}

// Forward declarations
void signal_handler(int signum);
int scan_files(const char *base_path, char files[][MAX_PATH_LENGTH], long file_sizes[], int max_files);
int register_with_name_server(const char *nm_ip, int nm_port);
void* nm_command_listener_thread(void* arg);
void* client_listener_thread(void* arg);
void* handle_nm_command(void* arg);
void* handle_client_request(void* arg);

static int compute_file_stats(const char *filepath, FileStatResponse *out) {
    if (!filepath || !out) {
        return ERR_INVALID_REQUEST;
    }

    struct stat file_stat;
    if (stat(filepath, &file_stat) != 0 || !S_ISREG(file_stat.st_mode)) {
        return ERR_FILE_NOT_FOUND;
    }

    FILE *fp = fopen(filepath, "r");
    if (!fp) {
        out->size_bytes = (uint64_t)file_stat.st_size;
        out->char_count = (uint64_t)file_stat.st_size;
        out->word_count = 0;
        return ERR_OK;
    }

    uint64_t word_count = 0;
    uint64_t char_count = 0;
    int in_word = 0;
    int ch;
    while ((ch = fgetc(fp)) != EOF) {
        char_count++;
        if (isspace(ch)) {
            if (in_word) {
                word_count++;
                in_word = 0;
            }
        } else {
            in_word = 1;
        }
    }
    if (in_word) {
        word_count++;
    }
    fclose(fp);

    out->size_bytes = (uint64_t)file_stat.st_size;
    out->word_count = word_count;
    out->char_count = char_count;
    return ERR_OK;
}

// External function declarations
extern int ss_handle_read_operation(int client_socket, const char* filename);
extern int ss_handle_create_operation(int client_socket, const char* filename);
extern int ss_handle_write_operation(int client_socket, const char* filename);
extern int ss_handle_undo_operation(int client_socket, const char* filename);
extern int ss_handle_delete_operation(int client_socket, const char* filename);
extern int ss_handle_stream_operation(int client_socket, const char* filename);
extern void ss_lock_init(void);
extern void ss_undo_init(void);

/**
 * Signal handler for graceful shutdown
 */
void signal_handler(int signum) {
    (void)signum;
    keep_running = 0;
    ss_log_info("Received shutdown signal");
}

/**
 * Get local IP address
 */
void get_local_ip(char *ip_buffer) {
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        strcpy(ip_buffer, "127.0.0.1");
        return;
    }

    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = inet_addr("8.8.8.8");
    server_addr.sin_port = htons(80);

    connect(sock, (struct sockaddr *)&server_addr, sizeof(server_addr));

    struct sockaddr_in local_addr;
    socklen_t addr_len = sizeof(local_addr);
    getsockname(sock, (struct sockaddr *)&local_addr, &addr_len);

    inet_ntop(AF_INET, &local_addr.sin_addr, ip_buffer, INET_ADDRSTRLEN);
    close(sock);

    ss_log_debug("Local IP address detected: %s", ip_buffer);
}

/**
 * Scan directory and get list of files
 */
int scan_files(const char *base_path, char files[][MAX_PATH_LENGTH], long file_sizes[], int max_files) {
    DIR *dir;
    struct dirent *entry;
    struct stat file_stat;
    char full_path[MAX_PATH_LENGTH * 2];
    int count = 0;

    ss_log_debug("Starting directory scan");

    dir = opendir(base_path);
    if (dir == NULL) {
        ss_log_error("Directory scan", strerror(errno));
        return -1;
    }

    while ((entry = readdir(dir)) != NULL && count < max_files) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }

        snprintf(full_path, sizeof(full_path), "%s/%s", base_path, entry->d_name);

        if (stat(full_path, &file_stat) == 0 && S_ISREG(file_stat.st_mode)) {
            snprintf(files[count], MAX_PATH_LENGTH, "%s", entry->d_name);
            file_sizes[count] = file_stat.st_size;
            ss_log_debug("Found file: %s (size: %ld bytes)", entry->d_name, file_stat.st_size);
            count++;
        }
    }

    closedir(dir);
    ss_log_info("Directory scan complete - Found %d files", count);

    return count;
}

/**
 * Register with Name Server
 */
int register_with_name_server(const char *nm_ip, int nm_port) {
    int sock;
    struct sockaddr_in server_addr;

    ss_log_info("Attempting to connect to Name Server at %s:%d", nm_ip, nm_port);

    // Create socket
    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        ss_log_error("Socket creation", strerror(errno));
        return -1;
    }

    // Setup server address
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(nm_port);

    if (inet_pton(AF_INET, nm_ip, &server_addr.sin_addr) <= 0) {
        ss_log_error("IP address conversion", "Invalid address format");
        close(sock);
        return -1;
    }

    // Connect to Name Server
    if (connect(sock, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        ss_log_error("Name Server connection", strerror(errno));
        close(sock);
        return -1;
    }

    ss_log_connection(nm_ip, nm_port, "Name Server");

    // Scan files - allocate on heap to avoid stack overflow
    char (*files)[MAX_PATH_LENGTH] = malloc(MAX_FILES * sizeof(*files));
    long *file_sizes = malloc(MAX_FILES * sizeof(long));
    if (!files || !file_sizes) {
        ss_log_error("Registration", "Memory allocation failed");
        free(files);
        free(file_sizes);
        close(sock);
        return -1;
    }

    int file_count = scan_files(g_config.storage_path, files, file_sizes, MAX_FILES);
    if (file_count < 0) {
        ss_log_error("Registration", "Failed to scan files");
        free(files);
        free(file_sizes);
        close(sock);
        return -1;
    }

    // Build registration message - allocate on heap
    RegistrationMessage *reg_msg = malloc(sizeof(RegistrationMessage));
    if (!reg_msg) {
        ss_log_error("Registration", "Memory allocation failed for registration message");
        free(files);
        free(file_sizes);
        close(sock);
        return -1;
    }
    memset(reg_msg, 0, sizeof(*reg_msg));
    strncpy(reg_msg->ip_address, g_config.ip_address, INET_ADDRSTRLEN - 1);
    reg_msg->nm_port = g_config.nm_port;
    reg_msg->client_port = g_config.client_port;
    reg_msg->file_count = file_count;

    for (int i = 0; i < file_count; i++) {
        strncpy(reg_msg->files[i], files[i], MAX_PATH_LENGTH - 1);
        reg_msg->file_sizes[i] = file_sizes[i];
    }

    // Send registration via protocol
    if (protocol_send_message(sock, OP_REGISTER_SS, reg_msg, sizeof(*reg_msg)) != ERR_OK) {
        ss_log_error("Registration", "Failed to send registration message");
        free(reg_msg);
        free(files);
        free(file_sizes);
        close(sock);
        return -1;
    }

    // Clean up heap allocations
    free(reg_msg);
    free(files);
    free(file_sizes);

    // Wait for acknowledgment
    MessageHeader header;
    char response[4096];
    if (protocol_recv_message(sock, &header, response, sizeof(response)) != ERR_OK) {
        ss_log_error("Registration", "Failed to receive response");
        close(sock);
        return -1;
    }

    if (header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)response;
        ss_log_error("Registration", error->message);
        close(sock);
        return -1;
    }

    ss_log_info("Successfully registered with Name Server");
    close(sock);
    return 0;
}

/**
 * Thread to handle NM commands
 */
void* nm_command_listener_thread(void* arg) {
    (void)arg;
    int listener_socket, client_socket;
    struct sockaddr_in server_addr, client_addr;
    socklen_t client_len = sizeof(client_addr);

    ss_log_info("Starting NM command listener on port %d", g_config.nm_port);

    // Create socket
    listener_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (listener_socket < 0) {
        ss_log_error("NM listener", "Failed to create socket");
        pthread_exit(NULL);
    }

    // Set socket options
    int opt = 1;
    setsockopt(listener_socket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    // Bind
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(g_config.nm_port);

    if (bind(listener_socket, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        ss_log_error("NM listener", "Failed to bind");
        close(listener_socket);
        pthread_exit(NULL);
    }

    // Listen
    if (listen(listener_socket, MAX_PENDING_CONNECTIONS) < 0) {
        ss_log_error("NM listener", "Failed to listen");
        close(listener_socket);
        pthread_exit(NULL);
    }

    g_config.nm_listener_socket = listener_socket;
    ss_log_info("NM command listener ready");

    // Accept loop
    while (keep_running) {
        client_socket = accept(listener_socket, (struct sockaddr*)&client_addr, &client_len);
        if (client_socket < 0) {
            if (!keep_running) break;
            ss_log_error("NM listener", "Accept failed");
            continue;
        }

        // Create thread to handle this command
        pthread_t handler_thread;
        int *sock_ptr = malloc(sizeof(int));
        *sock_ptr = client_socket;

        if (pthread_create(&handler_thread, NULL, handle_nm_command, sock_ptr) != 0) {
            ss_log_error("NM listener", "Failed to create handler thread");
            free(sock_ptr);
            close(client_socket);
            continue;
        }

        pthread_detach(handler_thread);
    }

    close(listener_socket);
    ss_log_info("NM command listener stopped");
    pthread_exit(NULL);
}

/**
 * Handle a single NM command
 */
void* handle_nm_command(void* arg) {
    int client_socket = *(int*)arg;
    free(arg);

    char buffer[MAX_MESSAGE_SIZE];
    MessageHeader header;

    // Read header
    ssize_t bytes = recv(client_socket, buffer, sizeof(MessageHeader), MSG_WAITALL);
    if (bytes != sizeof(MessageHeader)) {
        ss_log_error("NM command", "Failed to receive header");
        close(client_socket);
        pthread_exit(NULL);
    }

    if (protocol_parse_header(buffer, &header) != ERR_OK) {
        ss_log_error("NM command", "Invalid header");
        close(client_socket);
        pthread_exit(NULL);
    }

    // Read payload
    char *payload = NULL;
    if (header.payload_len > 0) {
        payload = malloc(header.payload_len + 1);
        if (!payload) {
            ss_log_error("NM command", "Memory allocation failed");
            close(client_socket);
            pthread_exit(NULL);
        }

        bytes = recv(client_socket, payload, header.payload_len, MSG_WAITALL);
        if (bytes != (ssize_t)header.payload_len) {
            ss_log_error("NM command", "Failed to receive payload");
            free(payload);
            close(client_socket);
            pthread_exit(NULL);
        }
        payload[header.payload_len] = '\0';
    }

    // Handle command based on opcode
    int result = ERR_OK;
    int response_sent = 0;
    switch (header.opcode) {
        case OP_CREATE: {
            FileOpPayload *op = (FileOpPayload *)payload;
            ss_log_info("NM command: CREATE file '%s'", op->filename);
            result = ss_handle_create_operation(-1, op->filename);  // -1 indicates NS command, not client
            break;
        }
        case OP_DELETE: {
            FileOpPayload *op = (FileOpPayload *)payload;
            ss_log_info("NM command: DELETE file '%s'", op->filename);
            result = ss_handle_delete_operation(-1, op->filename);
            break;
        }
        case OP_FILE_STAT: {
            FileOpPayload *op = (FileOpPayload *)payload;
            ss_log_info("NM command: FILE_STAT '%s'", op ? op->filename : "(null)");

            if (!op || strlen(op->filename) == 0) {
                ErrorResponse error = { .error_code = ERR_INVALID_PAYLOAD };
                snprintf(error.message, sizeof(error.message), "Invalid FILE_STAT payload");
                protocol_send_message(client_socket, OP_ERROR, &error, sizeof(error));
                response_sent = 1;
                break;
            }

            char filepath[MAX_PATH_LENGTH];
            snprintf(filepath, sizeof(filepath), "%s/%s", g_config.storage_path, op->filename);

            FileStatResponse stats = {0};
            if (compute_file_stats(filepath, &stats) != ERR_OK) {
                ErrorResponse error = { .error_code = ERR_FILE_NOT_FOUND };
                snprintf(error.message, sizeof(error.message), "File not found");
                protocol_send_message(client_socket, OP_ERROR, &error, sizeof(error));
                response_sent = 1;
                break;
            }

            protocol_send_message(client_socket, OP_FILE_STAT, &stats, sizeof(stats));
            response_sent = 1;
            break;
        }
        case OP_READ: {
            FileOpPayload *op = (FileOpPayload *)payload;
            ss_log_info("NM command: READ file '%s'", op ? op->filename : "(null)");

            if (!op || strlen(op->filename) == 0) {
                ErrorResponse error = { .error_code = ERR_INVALID_PAYLOAD };
                snprintf(error.message, sizeof(error.message), "Invalid READ payload");
                protocol_send_message(client_socket, OP_ERROR, &error, sizeof(error));
                response_sent = 1;
                break;
            }

            char filepath[MAX_PATH_LENGTH];
            snprintf(filepath, sizeof(filepath), "%s/%s", g_config.storage_path, op->filename);

            struct stat file_stat;
            if (stat(filepath, &file_stat) != 0 || !S_ISREG(file_stat.st_mode)) {
                ErrorResponse error = { .error_code = ERR_FILE_NOT_FOUND };
                snprintf(error.message, sizeof(error.message), "File not found");
                protocol_send_message(client_socket, OP_ERROR, &error, sizeof(error));
                response_sent = 1;
                break;
            }

            FILE *file = fopen(filepath, "rb");
            if (!file) {
                ErrorResponse error = { .error_code = ERR_INTERNAL_ERROR };
                snprintf(error.message, sizeof(error.message), "Failed to open file");
                protocol_send_message(client_socket, OP_ERROR, &error, sizeof(error));
                response_sent = 1;
                break;
            }

            size_t file_size = (size_t)file_stat.st_size;
            char *content = malloc(file_size + 1);
            if (!content) {
                fclose(file);
                ErrorResponse error = { .error_code = ERR_MEMORY_ERROR };
                snprintf(error.message, sizeof(error.message), "Out of memory");
                protocol_send_message(client_socket, OP_ERROR, &error, sizeof(error));
                response_sent = 1;
                break;
            }

            size_t bytes_read_total = fread(content, 1, file_size, file);
            fclose(file);
            if (bytes_read_total != file_size) {
                free(content);
                ErrorResponse error = { .error_code = ERR_INTERNAL_ERROR };
                snprintf(error.message, sizeof(error.message), "Failed to read file");
                protocol_send_message(client_socket, OP_ERROR, &error, sizeof(error));
                response_sent = 1;
                break;
            }

            content[file_size] = '\0';
            protocol_send_message(client_socket, OP_ACK, content, (uint32_t)file_size);
            free(content);
            response_sent = 1;
            break;
        }
        default:
            ss_log_warning("Unknown NM command opcode: %d", header.opcode);
            result = ERR_INVALID_OPCODE;
            break;
    }

    // Send response if not already sent within handler
    if (!response_sent) {
        if (result == ERR_OK) {
            protocol_send_message(client_socket, OP_ACK, "Success", 7);
        } else {
            ErrorResponse error;
            error.error_code = result;
            snprintf(error.message, sizeof(error.message), "Operation failed");
            protocol_send_message(client_socket, OP_ERROR, &error, sizeof(error));
        }
    }

    if (payload) free(payload);
    close(client_socket);
    pthread_exit(NULL);
}

/**
 * Thread to handle client connections
 */
void* client_listener_thread(void* arg) {
    (void)arg;
    int listener_socket, client_socket;
    struct sockaddr_in server_addr, client_addr;
    socklen_t client_len = sizeof(client_addr);

    ss_log_info("Starting client listener on port %d", g_config.client_port);

    // Create socket
    listener_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (listener_socket < 0) {
        ss_log_error("Client listener", "Failed to create socket");
        pthread_exit(NULL);
    }

    // Set socket options
    int opt = 1;
    setsockopt(listener_socket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    // Bind
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(g_config.client_port);

    if (bind(listener_socket, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        ss_log_error("Client listener", "Failed to bind");
        close(listener_socket);
        pthread_exit(NULL);
    }

    // Listen
    if (listen(listener_socket, MAX_PENDING_CONNECTIONS) < 0) {
        ss_log_error("Client listener", "Failed to listen");
        close(listener_socket);
        pthread_exit(NULL);
    }

    g_config.client_listener_socket = listener_socket;
    ss_log_info("Client listener ready");

    // Accept loop
    while (keep_running) {
        client_socket = accept(listener_socket, (struct sockaddr*)&client_addr, &client_len);
        if (client_socket < 0) {
            if (!keep_running) break;
            ss_log_error("Client listener", "Accept failed");
            continue;
        }

        char client_ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &client_addr.sin_addr, client_ip, INET_ADDRSTRLEN);
        int client_port = ntohs(client_addr.sin_port);
        ss_log_connection(client_ip, client_port, "Client");

        // Create thread to handle this client
        pthread_t handler_thread;
        int *sock_ptr = malloc(sizeof(int));
        *sock_ptr = client_socket;

        if (pthread_create(&handler_thread, NULL, handle_client_request, sock_ptr) != 0) {
            ss_log_error("Client listener", "Failed to create handler thread");
            free(sock_ptr);
            close(client_socket);
            continue;
        }

        pthread_detach(handler_thread);
    }

    close(listener_socket);
    ss_log_info("Client listener stopped");
    pthread_exit(NULL);
}

/**
 * Handle a single client request
 * Client sends a simple command: "READ filename" or "WRITE filename", etc.
 */
void* handle_client_request(void* arg) {
    int client_socket = *(int*)arg;
    free(arg);

    char buffer[1024];
    ssize_t bytes = recv(client_socket, buffer, sizeof(buffer) - 1, 0);
    if (bytes <= 0) {
        ss_log_error("Client request", "Failed to receive command");
        close(client_socket);
        pthread_exit(NULL);
    }
    buffer[bytes] = '\0';

    // Parse command: "OPERATION filename"
    char operation[32], filename[MAX_PATH_LENGTH];
    if (sscanf(buffer, "%31s %4095s", operation, filename) != 2) {
        ss_log_error("Client request", "Invalid command format");
        const char *error_msg = "ERROR:INVALID_COMMAND";
        send(client_socket, error_msg, strlen(error_msg), 0);
        close(client_socket);
        pthread_exit(NULL);
    }

    ss_log_info("Client request: %s '%s'", operation, filename);

    // Handle operation
    int result = -1;
    if (strcmp(operation, "READ") == 0) {
        result = ss_handle_read_operation(client_socket, filename);
    } else if (strcmp(operation, "WRITE") == 0) {
        result = ss_handle_write_operation(client_socket, filename);
    } else if (strcmp(operation, "STREAM") == 0) {
        result = ss_handle_stream_operation(client_socket, filename);
    } else if (strcmp(operation, "UNDO") == 0) {
        result = ss_handle_undo_operation(client_socket, filename);
    } else {
        ss_log_error("Client request", "Unknown operation");
        const char *error_msg = "ERROR:UNKNOWN_OPERATION";
        send(client_socket, error_msg, strlen(error_msg), 0);
    }

    if (result != 0) {
        ss_log_warning("Operation %s on '%s' failed", operation, filename);
    }

    close(client_socket);
    pthread_exit(NULL);
}

/**
 * Main function
 */
int main(int argc, char *argv[]) {
    // Default values
    char nm_ip[INET_ADDRSTRLEN] = "127.0.0.1";
    int nm_port = 8080;
    const char *storage_arg = NULL;

    // Setup signal handlers
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    signal(SIGPIPE, SIG_IGN);

    // Parse command line arguments
    if (argc >= 3) {
        strncpy(nm_ip, argv[1], INET_ADDRSTRLEN - 1);
        nm_port = atoi(argv[2]);
    }
    if (argc >= 5) {
        g_config.nm_port = atoi(argv[3]);
        g_config.client_port = atoi(argv[4]);
    } else {
        g_config.nm_port = 9000;
        g_config.client_port = 9001;
    }
    if (argc >= 6) {
        storage_arg = argv[5];
    }

    if (configure_storage_paths(storage_arg) != 0) {
        return EXIT_FAILURE;
    }

    if (ensure_storage_directories() != 0) {
        fprintf(stderr, "Failed to prepare storage directories under %s\n", g_config.data_root);
        return EXIT_FAILURE;
    }

    // Initialize logging now that directories exist
    if (ss_logger_init(g_config.log_dir) < 0) {
        fprintf(stderr, "Failed to initialize logging system\n");
        return EXIT_FAILURE;
    }

    // Get local IP
    get_local_ip(g_config.ip_address);
    ss_log_init(g_config.ip_address, g_config.nm_port, g_config.client_port, g_config.storage_path);

    // Initialize locking and undo systems
    ss_lock_init();
    ss_undo_init();

    if (ss_persistence_init(g_config.storage_path) != ERR_OK) {
        ss_log_warning("Startup", "Storage persistence init failed; proceeding without backups");
    }

    // Register with Name Server
    if (register_with_name_server(nm_ip, nm_port) < 0) {
        ss_log_error("Startup", "Failed to register with Name Server");
        return EXIT_FAILURE;
    }

    // Start listener threads
    pthread_t nm_listener, client_listener;

    if (pthread_create(&nm_listener, NULL, nm_command_listener_thread, NULL) != 0) {
        ss_log_error("Startup", "Failed to create NM listener thread");
        return EXIT_FAILURE;
    }

    if (pthread_create(&client_listener, NULL, client_listener_thread, NULL) != 0) {
        ss_log_error("Startup", "Failed to create client listener thread");
        keep_running = 0;
        pthread_join(nm_listener, NULL);
        return EXIT_FAILURE;
    }

    ss_log_info("Storage Server running (NM port: %d, Client port: %d)", 
                g_config.nm_port, g_config.client_port);

    // Wait for threads
    pthread_join(nm_listener, NULL);
    pthread_join(client_listener, NULL);

    ss_log_shutdown("Clean shutdown");
    return EXIT_SUCCESS;
}

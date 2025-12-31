#include "../../include/basic.h"
#include "../../include/protocol.h"
#include "../../include/error.h"
#include "../../include/logger.h"
#include "../../include/filemeta.h"
#include "../../include/access.h"
#include "../../include/name_server.h"

// Global access manager (declared in name_server.c)
extern AccessManager *access_manager;

// Internal function declarations
static int send_error_response(int fd, int error_code, const char *message);
static int send_ack_response(int fd, const char *message);
static int send_ss_info_response(int fd, const char *ip, int port, const char *server_id);
static int parse_file_list(const char *payload, char ***file_list, size_t *count);
static void free_file_list(char **file_list, size_t count);
static void format_timestamp_or_unknown(time_t ts, char *buffer, size_t len);
static void format_access_summary(const char *filename, char *buffer, size_t len);
static void format_owner_summary(const char *filename, char *buffer, size_t len);
static int fetch_file_stats_from_server(StorageServer *server, const char *filename, FileStatResponse *stats_out);
static int user_in_list(const char *user, char **list, size_t count);
static int handle_undo(int client_fd, const char *payload, size_t payload_len);
static void persist_acl_state(void);
static void persist_metadata_state(void);

int handle_connection(int client_fd, struct sockaddr_in *client_addr) {
    char buffer[MAX_MESSAGE_SIZE];
    MessageHeader header;
    int is_storage_server = 0;  // Track if this is a storage server connection
    
    // Read message header
    ssize_t bytes_received = recv(client_fd, buffer, sizeof(MessageHeader), MSG_WAITALL);
    if (bytes_received != sizeof(MessageHeader)) {
        logger_log(LOG_ERROR, "Failed to receive complete header from %s:%d", 
                  inet_ntoa(client_addr->sin_addr), ntohs(client_addr->sin_port));
        return 0;
    }
    
    if (protocol_parse_header(buffer, &header) != ERR_OK) {
        logger_log(LOG_ERROR, "Failed to parse message header from %s:%d", 
                  inet_ntoa(client_addr->sin_addr), ntohs(client_addr->sin_port));
        send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid message header");
        return 0;
    }
    
    // Read payload if present
    char *payload = NULL;
    if (header.payload_len > 0) {
        if (header.payload_len > MAX_MESSAGE_SIZE - sizeof(MessageHeader)) {
            logger_log(LOG_ERROR, "Payload too large: %u bytes from %s:%d", 
                      header.payload_len, inet_ntoa(client_addr->sin_addr), ntohs(client_addr->sin_port));
            send_error_response(client_fd, ERR_MESSAGE_TOO_LARGE, "Payload too large");
            return 0;
        }
        
        payload = malloc(header.payload_len + 1);
        if (!payload) {
            send_error_response(client_fd, ERR_MEMORY_ERROR, "Memory allocation failed");
            return 0;
        }
        
        bytes_received = recv(client_fd, payload, header.payload_len, MSG_WAITALL);
        if (bytes_received != header.payload_len) {
            logger_log(LOG_ERROR, "Failed to receive complete payload from %s:%d", 
                      inet_ntoa(client_addr->sin_addr), ntohs(client_addr->sin_port));
            free(payload);
            return 0;
        }
        payload[header.payload_len] = '\0'; // Null terminate for string operations
    }
    
    // Route to appropriate handler based on opcode
    int result = ERR_OK;
    switch (header.opcode) {
        case OP_REGISTER_SS:
            result = handle_register_ss(client_fd, client_addr, payload, header.payload_len);
            is_storage_server = 1;  // Mark as storage server connection
            break;
        case OP_REGISTER_CLIENT:
            result = handle_register_client(client_fd, client_addr, payload, header.payload_len);
            break;
        case OP_VIEW:
            result = handle_view(client_fd, payload, header.payload_len);
            break;
        case OP_READ:
            result = handle_read_request(client_fd, payload, header.payload_len);
            break;
        case OP_CREATE:
            result = handle_create(client_fd, payload, header.payload_len);
            break;
        case OP_WRITE:
            result = handle_write_request(client_fd, payload, header.payload_len);
            break;
        case OP_DELETE:
            result = handle_delete(client_fd, payload, header.payload_len);
            break;
        case OP_UNDO:
            result = handle_undo(client_fd, payload, header.payload_len);
            break;
        case OP_INFO:
            result = handle_info(client_fd, payload, header.payload_len);
            break;
        case OP_STREAM:
            result = handle_stream_request(client_fd, payload, header.payload_len);
            break;
        case OP_LIST:
            result = handle_list(client_fd, payload, header.payload_len);
            break;
        case OP_ADDACCESS_R:
            result = handle_add_access_read(client_fd, payload, header.payload_len);
            break;
        case OP_ADDACCESS_W:
            result = handle_add_access_write(client_fd, payload, header.payload_len);
            break;
        case OP_REMACCESS:
            result = handle_remove_access(client_fd, payload, header.payload_len);
            break;
        case OP_ADDOWNER:
            result = handle_add_owner(client_fd, payload, header.payload_len);
            break;
        case OP_REMOWNER:
            result = handle_remove_owner(client_fd, payload, header.payload_len);
            break;
        case OP_EXEC:
            result = handle_exec(client_fd, payload, header.payload_len);
            break;
        default:
            logger_log(LOG_ERROR, "Unknown opcode %d from %s:%d", 
                      header.opcode, inet_ntoa(client_addr->sin_addr), ntohs(client_addr->sin_port));
            result = ERR_INVALID_OPCODE;
            send_error_response(client_fd, ERR_INVALID_OPCODE, "Unknown operation");
            break;
    }
    
    if (payload) {
        free(payload);
    }
    
    logger_log(LOG_DEBUG, "Handled opcode %d from %s:%d with result %d", 
              header.opcode, inet_ntoa(client_addr->sin_addr), ntohs(client_addr->sin_port), result);
    
    return is_storage_server;  // Return 1 for storage server, 0 for regular client
}

int handle_register_ss(int client_fd, struct sockaddr_in *client_addr, const char *payload, size_t payload_len) {
    if (!payload || payload_len < sizeof(RegistrationMessage)) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid SS registration payload");
    }
    
    RegistrationMessage *reg_msg = (RegistrationMessage *)payload;
    
    // Validate file count
    if (reg_msg->file_count < 0 || reg_msg->file_count > MAX_FILES) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid file count");
    }
    
    // Create file list from the embedded array
    char **file_list = NULL;
    if (reg_msg->file_count > 0) {
        file_list = malloc(reg_msg->file_count * sizeof(char *));
        if (!file_list) {
            return send_error_response(client_fd, ERR_MEMORY_ERROR, "Memory allocation failed");
        }
        
        for (int i = 0; i < reg_msg->file_count; i++) {
            file_list[i] = strdup(reg_msg->files[i]);
            if (!file_list[i]) {
                // Cleanup on failure
                for (int j = 0; j < i; j++) {
                    free(file_list[j]);
                }
                free(file_list);
                return send_error_response(client_fd, ERR_MEMORY_ERROR, "Memory allocation failed");
            }
        }
    }
    
    // Register the storage server
    int result = register_storage_server(reg_msg->ip_address, reg_msg->nm_port, 
                                       reg_msg->client_port, file_list, reg_msg->file_count);
    
    // Cleanup file list
    if (file_list) {
        for (int i = 0; i < reg_msg->file_count; i++) {
            free(file_list[i]);
        }
        free(file_list);
    }
    
    if (result == ERR_OK) {
        logger_log(LOG_INFO, "Storage server registered: %s:%d (client_port=%d, files=%d)", 
                  reg_msg->ip_address, reg_msg->nm_port, reg_msg->client_port, reg_msg->file_count);
        return send_ack_response(client_fd, "Storage server registered successfully");
    } else {
        return send_error_response(client_fd, result, "Failed to register storage server");
    }
}

int handle_register_client(int client_fd, struct sockaddr_in *client_addr, const char *payload, size_t payload_len) {
    if (!payload || payload_len < sizeof(ClientRegistrationPayload)) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid client registration payload");
    }
    
    ClientRegistrationPayload *reg_payload = (ClientRegistrationPayload *)payload;
    
    int result = register_client(reg_payload->username, reg_payload->ip, reg_payload->port);
    
    if (result == ERR_OK) {
        logger_log(LOG_INFO, "Client registered: %s (%s:%d)", 
                  reg_payload->username, reg_payload->ip, reg_payload->port);
        return send_ack_response(client_fd, "Client registered successfully");
    } else {
        return send_error_response(client_fd, result, "Failed to register client");
    }
}

int handle_read_request(int client_fd, const char *payload, size_t payload_len) {
    if (!payload || payload_len < sizeof(FileOpPayload)) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid read request payload");
    }
    
    FileOpPayload *op_payload = (FileOpPayload *)payload;
    
    // Check read access
    if (!access_has_read_permission(access_manager, op_payload->username, op_payload->filename)) {
        logger_log(LOG_WARN, "Read access denied for user %s on file %s", 
                  op_payload->username, op_payload->filename);
        return send_error_response(client_fd, ERR_ACCESS_DENIED, "Read access denied");
    }
    
    // Find storage server
    StorageServer *server = lookup_best_server_for_file(op_payload->filename);
    if (!server) {
        logger_log(LOG_WARN, "File not found: %s", op_payload->filename);
        return send_error_response(client_fd, ERR_FILE_NOT_FOUND, "File not found");
    }
    
    if (registry_touch_file_access(op_payload->filename, op_payload->username) != ERR_OK) {
        logger_log(LOG_DEBUG, "Failed to update access metadata for %s", op_payload->filename);
    }

    logger_log(LOG_INFO, "Read request for %s by %s -> server %s:%d", 
              op_payload->filename, op_payload->username, server->ip, server->client_port);
    
    return send_ss_info_response(client_fd, server->ip, server->client_port, server->id);
}

int handle_write_request(int client_fd, const char *payload, size_t payload_len) {
    if (!payload || payload_len < sizeof(FileOpPayload)) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid write request payload");
    }
    
    FileOpPayload *op_payload = (FileOpPayload *)payload;
    
    // DEBUG: Log the write request
    logger_log(LOG_INFO, "[DEBUG] WRITE REQUEST: user=%s, file=%s, access_manager=%p", 
              op_payload->username, op_payload->filename, (void*)access_manager);
    
    // Check write access
    int has_permission = access_has_write_permission(access_manager, op_payload->username, op_payload->filename);
    logger_log(LOG_INFO, "[DEBUG] access_has_write_permission returned: %d", has_permission);
    
    if (!has_permission) {
        logger_log(LOG_WARN, "Write access denied for user %s on file %s", 
                  op_payload->username, op_payload->filename);
        return send_error_response(client_fd, ERR_ACCESS_DENIED, "Write access denied");
    }
    
    // Find storage server
    StorageServer *server = lookup_best_server_for_file(op_payload->filename);
    if (!server) {
        logger_log(LOG_WARN, "File not found: %s", op_payload->filename);
        return send_error_response(client_fd, ERR_FILE_NOT_FOUND, "File not found");
    }
    
    if (registry_touch_file_modified(op_payload->filename, op_payload->username) != ERR_OK) {
        logger_log(LOG_DEBUG, "Failed to update modification metadata for %s", op_payload->filename);
    }

    logger_log(LOG_INFO, "Write request for %s by %s -> server %s:%d", 
              op_payload->filename, op_payload->username, server->ip, server->client_port);
    
    return send_ss_info_response(client_fd, server->ip, server->client_port, server->id);
}

int handle_stream_request(int client_fd, const char *payload, size_t payload_len) {
    if (!payload || payload_len < sizeof(FileOpPayload)) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid stream request payload");
    }
    
    FileOpPayload *op_payload = (FileOpPayload *)payload;
    
    // Check read access (streaming requires read permission)
    if (!access_has_read_permission(access_manager, op_payload->username, op_payload->filename)) {
        logger_log(LOG_WARN, "Stream access denied for user %s on file %s", 
                  op_payload->username, op_payload->filename);
        return send_error_response(client_fd, ERR_ACCESS_DENIED, "Stream access denied");
    }
    
    // Find storage server
    StorageServer *server = lookup_best_server_for_file(op_payload->filename);
    if (!server) {
        logger_log(LOG_WARN, "File not found: %s", op_payload->filename);
        return send_error_response(client_fd, ERR_FILE_NOT_FOUND, "File not found");
    }
    
    if (registry_touch_file_access(op_payload->filename, op_payload->username) != ERR_OK) {
        logger_log(LOG_DEBUG, "Failed to update stream metadata for %s", op_payload->filename);
    }

    logger_log(LOG_INFO, "Stream request for %s by %s -> server %s:%d", 
              op_payload->filename, op_payload->username, server->ip, server->client_port);
    
    return send_ss_info_response(client_fd, server->ip, server->client_port, server->id);
}

int handle_exec(int client_fd, const char *payload, size_t payload_len) {
    if (!payload || payload_len < sizeof(FileOpPayload)) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid exec request payload");
    }
    
    FileOpPayload *op_payload = (FileOpPayload *)payload;
    
    logger_log(LOG_INFO, "Exec request for %s by %s", op_payload->filename, op_payload->username);
    
    return ns_exec_handle(client_fd, op_payload->username, op_payload->filename);
}

// Additional handler stubs (implement as needed)
int handle_view(int client_fd, const char *payload, size_t payload_len) {
    if (!payload || payload_len < sizeof(FileOpPayload)) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid VIEW request");
    }
    
    FileOpPayload *op_payload = (FileOpPayload *)payload;
    
    // Parse flags: 0=user files, 1=all files (-a), 2=detailed (-l), 3=both (-al)
    int show_all = (op_payload->flags & 1);
    int show_details = (op_payload->flags & 2);
    
    // Get all files
    char **filenames = NULL;
    int file_count = 0;
    extern int registry_get_all_files(char ***filenames, int *count);
    
    int result = registry_get_all_files(&filenames, &file_count);
    if (result != ERR_OK) {
        logger_log(LOG_ERROR, "Failed to get file list: error %d", result);
        return send_error_response(client_fd, ERR_INTERNAL_ERROR, "Failed to get file list");
    }
    
    size_t buffer_size = 4096;
    char *response = calloc(1, buffer_size);
    if (!response) {
        if (filenames) {
            for (int i = 0; i < file_count; i++) {
                free(filenames[i]);
            }
            free(filenames);
        }
        return send_error_response(client_fd, ERR_MEMORY_ERROR, "Memory allocation failed");
    }

    size_t offset = 0;
    int listed_files = 0;

    if (show_details) {
        const char *header = "Filename|Words|Characters|SizeBytes|LastAccess|Owners\n";
        size_t header_len = strlen(header);
        if (offset + header_len >= buffer_size) {
            size_t new_size = buffer_size;
            while (offset + header_len >= new_size) {
                new_size *= 2;
            }
            char *tmp = realloc(response, new_size);
            if (!tmp) {
                free(response);
                for (int i = 0; i < file_count; i++) {
                    free(filenames[i]);
                }
                free(filenames);
                return send_error_response(client_fd, ERR_MEMORY_ERROR, "Memory allocation failed");
            }
            response = tmp;
            buffer_size = new_size;
        }
        memcpy(response + offset, header, header_len);
        offset += header_len;
    }

    if (filenames != NULL) {
        for (int i = 0; i < file_count; i++) {
            if (!filenames[i]) {
                continue;
            }

            if (!show_all && access_manager) {
                if (!access_has_read_permission(access_manager, op_payload->username, filenames[i])) {
                    continue;
                }
            }

            if (show_details) {
                FileMetadataRecord metadata;
                int has_metadata = (registry_get_file_metadata(filenames[i], &metadata) == ERR_OK);
                char last_access_str[128];

                if (has_metadata && metadata.last_accessed > 0) {
                    char ts_buffer[64];
                    format_timestamp_or_unknown(metadata.last_accessed, ts_buffer, sizeof(ts_buffer));
                    if (metadata.last_accessed_by[0] != '\0') {
                        snprintf(last_access_str, sizeof(last_access_str), "%s by %s", ts_buffer, metadata.last_accessed_by);
                    } else {
                        SAFE_STRNCPY(last_access_str, ts_buffer, sizeof(last_access_str));
                    }
                } else {
                    SAFE_STRNCPY(last_access_str, "unknown", sizeof(last_access_str));
                }

                char owner_summary[256];
                format_owner_summary(filenames[i], owner_summary, sizeof(owner_summary));

                char word_buf[64] = "STORAGE SERVER NOT AVAILABLE";
                char char_buf[64] = "STORAGE SERVER NOT AVAILABLE";
                char size_buf[64] = "STORAGE SERVER NOT AVAILABLE";

                StorageServer *server = lookup_best_server_for_file(filenames[i]);
                FileStatResponse stats = {0};
                if (server && fetch_file_stats_from_server(server, filenames[i], &stats) == ERR_OK) {
                    snprintf(word_buf, sizeof(word_buf), "%llu", (unsigned long long)stats.word_count);
                    snprintf(char_buf, sizeof(char_buf), "%llu", (unsigned long long)stats.char_count);
                    snprintf(size_buf, sizeof(size_buf), "%llu", (unsigned long long)stats.size_bytes);
                }

                char line[768];
                snprintf(line, sizeof(line), "%s|%s|%s|%s|%s|%s\n",
                         filenames[i], word_buf, char_buf, size_buf, last_access_str, owner_summary);

                size_t line_len = strlen(line);
                if (offset + line_len >= buffer_size) {
                    size_t new_size = buffer_size;
                    while (offset + line_len >= new_size) {
                        new_size *= 2;
                    }
                    char *tmp = realloc(response, new_size);
                    if (!tmp) {
                        free(response);
                        for (int j = 0; j < file_count; j++) {
                            free(filenames[j]);
                        }
                        free(filenames);
                        return send_error_response(client_fd, ERR_MEMORY_ERROR, "Memory allocation failed");
                    }
                    response = tmp;
                    buffer_size = new_size;
                }
                memcpy(response + offset, line, line_len);
                offset += line_len;
            } else {
                size_t name_len = strlen(filenames[i]) + 2;
                if (offset + name_len >= buffer_size) {
                    size_t new_size = buffer_size;
                    while (offset + name_len >= new_size) {
                        new_size *= 2;
                    }
                    char *tmp = realloc(response, new_size);
                    if (!tmp) {
                        free(response);
                        for (int j = 0; j < file_count; j++) {
                            free(filenames[j]);
                        }
                        free(filenames);
                        return send_error_response(client_fd, ERR_MEMORY_ERROR, "Memory allocation failed");
                    }
                    response = tmp;
                    buffer_size = new_size;
                }
                offset += snprintf(response + offset, buffer_size - offset, "%s\n", filenames[i]);
            }

            listed_files++;
        }

        for (int i = 0; i < file_count; i++) {
            if (filenames[i]) {
                free(filenames[i]);
            }
        }
        free(filenames);
    }

    if (offset == 0) {
        SAFE_STRNCPY(response, "(no files)\n", buffer_size);
        offset = strlen(response);
    }

    logger_log(LOG_INFO, "VIEW request by %s (all=%d, details=%d, results=%d)",
              op_payload->username, show_all, show_details, listed_files);

    result = protocol_send_message(client_fd, OP_ACK, response, (uint32_t)offset);
    free(response);
    return result;
}

int handle_create(int client_fd, const char *payload, size_t payload_len) {
    if (!payload || payload_len < sizeof(FileOpPayload)) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid create request payload");
    }
    
    FileOpPayload *op_payload = (FileOpPayload *)payload;
    
    // Check if file already exists
    StorageServer *existing_server = lookup_best_server_for_file(op_payload->filename);
    if (existing_server) {
        logger_log(LOG_WARN, "File already exists: %s", op_payload->filename);
        return send_error_response(client_fd, ERR_FILE_EXISTS, "File already exists");
    }
    
    // Find an available storage server (pick any active one)
    StorageServer *target_server = get_any_available_storage_server();
    if (!target_server) {
        logger_log(LOG_ERROR, "No storage servers available for file creation");
        return send_error_response(client_fd, ERR_SERVER_UNREACHABLE, "No storage servers available");
    }
    
    // Forward the create request to the storage server
    int ss_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (ss_socket < 0) {
        logger_log(LOG_ERROR, "Failed to create socket for storage server communication: %s", strerror(errno));
        return send_error_response(client_fd, ERR_INTERNAL_ERROR, "Failed to contact storage server");
    }
    
    struct sockaddr_in ss_addr;
    memset(&ss_addr, 0, sizeof(ss_addr));
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(target_server->nm_port);
    
    if (inet_pton(AF_INET, target_server->ip, &ss_addr.sin_addr) <= 0) {
        close(ss_socket);
        logger_log(LOG_ERROR, "Invalid storage server IP address: %s", target_server->ip);
        return send_error_response(client_fd, ERR_INTERNAL_ERROR, "Invalid storage server address");
    }
    
    // Connect to storage server
    if (connect(ss_socket, (struct sockaddr *)&ss_addr, sizeof(ss_addr)) < 0) {
        close(ss_socket);
        logger_log(LOG_ERROR, "Failed to connect to storage server %s:%d: %s", 
                  target_server->ip, target_server->nm_port, strerror(errno));
        return send_error_response(client_fd, ERR_SERVER_UNREACHABLE, "Storage server unreachable");
    }
    
    // Send create request to storage server
    if (protocol_send_message(ss_socket, OP_CREATE, op_payload, sizeof(FileOpPayload)) != ERR_OK) {
        close(ss_socket);
        logger_log(LOG_ERROR, "Failed to send create request to storage server");
        return send_error_response(client_fd, ERR_INTERNAL_ERROR, "Failed to send create request");
    }
    
    // Wait for acknowledgment from storage server
    MessageHeader ss_response_header;
    char ss_response_buffer[4096];
    if (protocol_recv_message(ss_socket, &ss_response_header, ss_response_buffer, sizeof(ss_response_buffer)) != ERR_OK) {
        close(ss_socket);
        logger_log(LOG_ERROR, "Failed to receive response from storage server");
        return send_error_response(client_fd, ERR_INTERNAL_ERROR, "Storage server did not respond");
    }
    
    close(ss_socket);
    
    // Check if storage server returned an error
    if (ss_response_header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)ss_response_buffer;
        logger_log(LOG_WARN, "Storage server returned error for create: %s", error->message);
        return send_error_response(client_fd, error->error_code, error->message);
    }
    
    // Register the file in the registry
    if (register_file_with_server(op_payload->filename, target_server->id) != ERR_OK) {
        logger_log(LOG_ERROR, "Failed to register file in registry: %s", op_payload->filename);
        return send_error_response(client_fd, ERR_INTERNAL_ERROR, "Failed to register file");
    }
    
    // Grant owner permissions
    if (access_create_file_acl(access_manager, op_payload->filename, op_payload->username) != ERR_OK) {
        logger_log(LOG_WARN, "Failed to create ACL for file %s (file created but no permissions set)", 
                  op_payload->filename);
    }
    
    if (registry_init_file_metadata(op_payload->filename, op_payload->username) != ERR_OK) {
        logger_log(LOG_WARN, "Failed to initialize metadata for %s", op_payload->filename);
    }

    persist_acl_state();
    persist_metadata_state();

    logger_log(LOG_INFO, "File created successfully: %s by %s on server %s", 
              op_payload->filename, op_payload->username, target_server->id);
    
    return send_ack_response(client_fd, "File created successfully");
}

int handle_delete(int client_fd, const char *payload, size_t payload_len) {
    if (!payload || payload_len < sizeof(FileOpPayload)) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid DELETE request");
    }
    
    FileOpPayload *op_payload = (FileOpPayload *)payload;
    
    // Check if user is owner (or superadmin)
    if (!access_is_owner(access_manager, op_payload->username, op_payload->filename)) {
        logger_log(LOG_WARN, "DELETE denied for %s by %s - not owner", 
                  op_payload->filename, op_payload->username);
        return send_error_response(client_fd, ERR_PERMISSION_DENIED, "Only owners can delete files");
    }
    
    // Find the storage server
    StorageServer *server = lookup_best_server_for_file(op_payload->filename);
    if (!server) {
        logger_log(LOG_WARN, "DELETE failed - file not found: %s", op_payload->filename);
        return send_error_response(client_fd, ERR_FILE_NOT_FOUND, "File not found");
    }
    
    // Forward delete request to storage server
    int ss_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (ss_socket < 0) {
        return send_error_response(client_fd, ERR_INTERNAL_ERROR, "Failed to contact storage server");
    }
    
    struct sockaddr_in ss_addr;
    memset(&ss_addr, 0, sizeof(ss_addr));
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(server->nm_port);
    inet_pton(AF_INET, server->ip, &ss_addr.sin_addr);
    
    if (connect(ss_socket, (struct sockaddr *)&ss_addr, sizeof(ss_addr)) < 0) {
        close(ss_socket);
        return send_error_response(client_fd, ERR_SERVER_UNREACHABLE, "Storage server unreachable");
    }
    
    // Send delete command
    protocol_send_message(ss_socket, OP_DELETE, op_payload, sizeof(FileOpPayload));
    
    // Wait for response
    MessageHeader ss_response_header;
    char ss_response_buffer[4096];
    protocol_recv_message(ss_socket, &ss_response_header, ss_response_buffer, sizeof(ss_response_buffer));
    close(ss_socket);
    
    // Remove from cache
    extern int file_map_remove(const char *filename);
    file_map_remove(op_payload->filename);
    
    // Remove from registry file_map
    extern int registry_remove_file(const char *filename);
    registry_remove_file(op_payload->filename);
    
    // Remove from ACL
    if (access_manager) {
        access_delete_file_acl(access_manager, op_payload->filename);
    }

    persist_acl_state();
    persist_metadata_state();
    
    logger_log(LOG_INFO, "File deleted: %s by %s", op_payload->filename, op_payload->username);
    return send_ack_response(client_fd, "File deleted successfully");
}

int handle_undo(int client_fd, const char *payload, size_t payload_len) {
    if (!payload || payload_len < sizeof(FileOpPayload)) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid UNDO request");
    }

    FileOpPayload *op_payload = (FileOpPayload *)payload;

    // Require write permissions to modify file history
    if (!access_has_write_permission(access_manager, op_payload->username, op_payload->filename)) {
        logger_log(LOG_WARN, "UNDO denied for user %s on file %s", 
                  op_payload->username, op_payload->filename);
        return send_error_response(client_fd, ERR_PERMISSION_DENIED, "Undo permission denied");
    }

    StorageServer *server = lookup_best_server_for_file(op_payload->filename);
    if (!server) {
        logger_log(LOG_WARN, "UNDO failed - file not found: %s", op_payload->filename);
        return send_error_response(client_fd, ERR_FILE_NOT_FOUND, "File not found");
    }

    if (registry_touch_file_modified(op_payload->filename, op_payload->username) != ERR_OK) {
        logger_log(LOG_DEBUG, "Failed to update metadata for UNDO on %s", op_payload->filename);
    }

    logger_log(LOG_INFO, "UNDO request for %s by %s -> server %s:%d",
              op_payload->filename, op_payload->username, server->ip, server->client_port);

    return send_ss_info_response(client_fd, server->ip, server->client_port, server->id);
}

int handle_info(int client_fd, const char *payload, size_t payload_len) {
    if (!payload || payload_len < sizeof(FileOpPayload)) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid INFO request");
    }
    
    FileOpPayload *op_payload = (FileOpPayload *)payload;
    
    // Check if user has read permission
    if (!access_has_read_permission(access_manager, op_payload->username, op_payload->filename)) {
        return send_error_response(client_fd, ERR_PERMISSION_DENIED, "Permission denied");
    }
    
    StorageServer *server = lookup_best_server_for_file(op_payload->filename);
    if (!server) {
        return send_error_response(client_fd, ERR_FILE_NOT_FOUND, "File not found");
    }

    FileMetadataRecord metadata;
    memset(&metadata, 0, sizeof(metadata));
    int has_metadata = (registry_get_file_metadata(op_payload->filename, &metadata) == ERR_OK);

    char owner_buffer[256];
    format_owner_summary(op_payload->filename, owner_buffer, sizeof(owner_buffer));

    char created_str[64];
    char modified_str[64];
    format_timestamp_or_unknown(has_metadata ? metadata.created_at : 0, created_str, sizeof(created_str));
    format_timestamp_or_unknown(has_metadata ? metadata.last_modified : 0, modified_str, sizeof(modified_str));

    char last_access_str[128];
    if (has_metadata && metadata.last_accessed > 0) {
        char ts_buffer[64];
        format_timestamp_or_unknown(metadata.last_accessed, ts_buffer, sizeof(ts_buffer));
        if (metadata.last_accessed_by[0] != '\0') {
            snprintf(last_access_str, sizeof(last_access_str), "%s by %s", ts_buffer, metadata.last_accessed_by);
        } else {
            SAFE_STRNCPY(last_access_str, ts_buffer, sizeof(last_access_str));
        }
    } else {
        snprintf(last_access_str, sizeof(last_access_str), "unknown");
    }

    char access_summary[512];
    format_access_summary(op_payload->filename, access_summary, sizeof(access_summary));

    FileStatResponse stats = {0};
    char size_str[64];
    char word_str[64];
    char char_str[64];
    if (fetch_file_stats_from_server(server, op_payload->filename, &stats) == ERR_OK) {
        snprintf(size_str, sizeof(size_str), "%0.2f MB (%llu bytes)",
                 (double)stats.size_bytes / (1024.0 * 1024.0),
                 (unsigned long long)stats.size_bytes);
        snprintf(word_str, sizeof(word_str), "%llu",
                 (unsigned long long)stats.word_count);
        snprintf(char_str, sizeof(char_str), "%llu",
                 (unsigned long long)stats.char_count);
    } else {
        snprintf(size_str, sizeof(size_str), "STORAGE SERVER NOT AVAILABLE");
        snprintf(word_str, sizeof(word_str), "STORAGE SERVER NOT AVAILABLE");
        snprintf(char_str, sizeof(char_str), "STORAGE SERVER NOT AVAILABLE");
    }

    char response[1024];
    snprintf(response, sizeof(response),
             "File: %s\nOwners: %s\nCreated: %s\nLast Modified: %s\n"
             "Size: %s\nWords: %s\nCharacters: %s\nAccess: %s\nLast Accessed: %s\n",
             op_payload->filename,
             owner_buffer,
             created_str,
             modified_str,
             size_str,
             word_str,
             char_str,
             access_summary,
             last_access_str);

    logger_log(LOG_INFO, "INFO request for %s by %s", op_payload->filename, op_payload->username);
    return protocol_send_message(client_fd, OP_ACK, response, strlen(response));
}

int handle_list(int client_fd, const char *payload, size_t payload_len) {
    (void)payload;
    (void)payload_len;
    
    // Get all registered clients
    char **usernames = NULL;
    int user_count = 0;
    extern int registry_get_all_clients(char ***usernames, int *count);
    
    if (registry_get_all_clients(&usernames, &user_count) != ERR_OK) {
        return send_error_response(client_fd, ERR_INTERNAL_ERROR, "Failed to get user list");
    }
    
    size_t buffer_size = 1024;
    char *response = calloc(1, buffer_size);
    if (!response) {
        if (usernames) {
            for (int i = 0; i < user_count; i++) {
                free(usernames[i]);
            }
            free(usernames);
        }
        return send_error_response(client_fd, ERR_MEMORY_ERROR, "Memory allocation failed");
    }
    
    size_t offset = 0;
    for (int i = 0; i < user_count; i++) {
        if (!usernames[i]) {
            continue;
        }
        size_t needed = strlen(usernames[i]) + 2;
        if (offset + needed >= buffer_size) {
            size_t new_size = buffer_size;
            while (offset + needed >= new_size) {
                new_size *= 2;
            }
            char *tmp = realloc(response, new_size);
            if (!tmp) {
                free(response);
                for (int j = 0; j < user_count; j++) {
                    free(usernames[j]);
                }
                free(usernames);
                return send_error_response(client_fd, ERR_MEMORY_ERROR, "Memory allocation failed");
            }
            response = tmp;
            buffer_size = new_size;
        }
        offset += snprintf(response + offset, buffer_size - offset, "%s\n", usernames[i]);
    }
    
    if (offset == 0) {
        snprintf(response, buffer_size, "(no registered users)\n");
        offset = strlen(response);
    }
    
    for (int i = 0; i < user_count; i++) {
        free(usernames[i]);
    }
    free(usernames);
    
    logger_log(LOG_INFO, "LIST request - returned %d users", user_count);
    int result = protocol_send_message(client_fd, OP_ACK, response, (uint32_t)offset);
    free(response);
    return result;
}

int handle_add_access_read(int client_fd, const char *payload, size_t payload_len) {
    if (!payload || payload_len < sizeof(FileOpPayload)) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid request");
    }
    
    FileOpPayload *op_payload = (FileOpPayload *)payload;
    
    // Extract target username from the payload (appended after FileOpPayload)
    const char *target_username = payload + sizeof(FileOpPayload);
    if (payload_len <= sizeof(FileOpPayload) || strlen(target_username) == 0) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Target username missing");
    }
    
    // Check if requesting user is the owner
    if (!access_is_owner(access_manager, op_payload->username, op_payload->filename)) {
        return send_error_response(client_fd, ERR_PERMISSION_DENIED, 
                                 "Only file owner can grant access");
    }
    
    // Grant read access (usernames will be normalized inside access_grant_read)
    if (access_grant_read(access_manager, op_payload->filename, target_username) != ERR_OK) {
        return send_error_response(client_fd, ERR_INTERNAL_ERROR, "Failed to grant access");
    }
    
    logger_log(LOG_INFO, "Read access granted for %s to %s by %s", 
              op_payload->filename, target_username, op_payload->username);
    persist_acl_state();
    return send_ack_response(client_fd, "Access granted");
}

int handle_add_access_write(int client_fd, const char *payload, size_t payload_len) {
    if (!payload || payload_len < sizeof(FileOpPayload)) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid request");
    }
    
    FileOpPayload *op_payload = (FileOpPayload *)payload;
    
    // Extract target username from the payload (appended after FileOpPayload)
    const char *target_username = payload + sizeof(FileOpPayload);
    if (payload_len <= sizeof(FileOpPayload) || strlen(target_username) == 0) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Target username missing");
    }
    
    // Check if requesting user is the owner
    if (!access_is_owner(access_manager, op_payload->username, op_payload->filename)) {
        return send_error_response(client_fd, ERR_PERMISSION_DENIED, 
                                 "Only file owner can grant access");
    }
    
    // Grant both read and write access (as per spec: write includes read)
    if (access_grant_read(access_manager, op_payload->filename, target_username) != ERR_OK ||
        access_grant_write(access_manager, op_payload->filename, target_username) != ERR_OK) {
        return send_error_response(client_fd, ERR_INTERNAL_ERROR, "Failed to grant access");
    }
    
    logger_log(LOG_INFO, "Write access granted for %s to %s by %s", 
              op_payload->filename, target_username, op_payload->username);
    persist_acl_state();
    return send_ack_response(client_fd, "Access granted");
}

int handle_remove_access(int client_fd, const char *payload, size_t payload_len) {
    if (!payload || payload_len < sizeof(FileOpPayload)) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid request");
    }
    
    FileOpPayload *op_payload = (FileOpPayload *)payload;
    
    // Extract target username from the payload (appended after FileOpPayload)
    const char *target_username = payload + sizeof(FileOpPayload);
    if (payload_len <= sizeof(FileOpPayload) || strlen(target_username) == 0) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Target username missing");
    }
    
    // Check if requesting user is the owner
    if (!access_is_owner(access_manager, op_payload->username, op_payload->filename)) {
        return send_error_response(client_fd, ERR_PERMISSION_DENIED, 
                                 "Only file owner can revoke access");
    }
    
    // Revoke access
    if (access_revoke_access(access_manager, op_payload->filename, target_username) != ERR_OK) {
        return send_error_response(client_fd, ERR_INTERNAL_ERROR, "Failed to revoke access");
    }
    
    logger_log(LOG_INFO, "Access revoked for %s from %s by %s", 
              op_payload->filename, target_username, op_payload->username);
    persist_acl_state();
    return send_ack_response(client_fd, "Access removed");
}

int handle_add_owner(int client_fd, const char *payload, size_t payload_len) {
    if (!payload || payload_len < sizeof(FileOpPayload)) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid request");
    }

    FileOpPayload *op_payload = (FileOpPayload *)payload;
    const char *target_username = payload + sizeof(FileOpPayload);
    if (payload_len <= sizeof(FileOpPayload) || !target_username || strlen(target_username) == 0) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Target username missing");
    }

    if (!access_is_owner(access_manager, op_payload->username, op_payload->filename)) {
        return send_error_response(client_fd, ERR_PERMISSION_DENIED, "Only file owners can add owners");
    }

    int result = access_add_owner(access_manager, op_payload->filename, target_username);
    if (result != ERR_OK) {
        return send_error_response(client_fd, result, "Failed to add owner");
    }

    logger_log(LOG_INFO, "Owner %s added to %s by %s",
              target_username, op_payload->filename, op_payload->username);
    persist_acl_state();
    return send_ack_response(client_fd, "Owner added successfully");
}

int handle_remove_owner(int client_fd, const char *payload, size_t payload_len) {
    if (!payload || payload_len < sizeof(FileOpPayload)) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Invalid request");
    }

    FileOpPayload *op_payload = (FileOpPayload *)payload;
    const char *target_username = payload + sizeof(FileOpPayload);
    if (payload_len <= sizeof(FileOpPayload) || !target_username || strlen(target_username) == 0) {
        return send_error_response(client_fd, ERR_INVALID_PAYLOAD, "Target username missing");
    }

    if (!access_is_owner(access_manager, op_payload->username, op_payload->filename)) {
        return send_error_response(client_fd, ERR_PERMISSION_DENIED, "Only file owners can remove owners");
    }

    if (strcmp(target_username, SUPERADMIN_USERNAME) == 0) {
        return send_error_response(client_fd, ERR_PERMISSION_DENIED, "Cannot remove superadmin ownership");
    }

    int result = access_remove_owner(access_manager, op_payload->filename, target_username);
    if (result != ERR_OK) {
        return send_error_response(client_fd, result, "Failed to remove owner");
    }

    logger_log(LOG_INFO, "Owner %s removed from %s by %s",
              target_username, op_payload->filename, op_payload->username);
    persist_acl_state();
    return send_ack_response(client_fd, "Owner removed successfully");
}

// Helper functions
static void format_timestamp_or_unknown(time_t ts, char *buffer, size_t len) {
    if (!buffer || len == 0) {
        return;
    }

    if (ts <= 0) {
        snprintf(buffer, len, "unknown");
        return;
    }

    struct tm tm_info;
    if (!localtime_r(&ts, &tm_info)) {
        snprintf(buffer, len, "unknown");
        return;
    }

    strftime(buffer, len, "%Y-%m-%d %H:%M:%S", &tm_info);
}

static int user_in_list(const char *user, char **list, size_t count) {
    if (!user || !list) {
        return 0;
    }
    for (size_t i = 0; i < count; i++) {
        if (list[i] && strcmp(list[i], user) == 0) {
            return 1;
        }
    }
    return 0;
}

static void format_access_summary(const char *filename, char *buffer, size_t len) {
    if (!buffer || len == 0) {
        return;
    }

    if (!access_manager || !filename) {
        snprintf(buffer, len, "unknown");
        return;
    }

    size_t read_count = 0, write_count = 0;
    char **read_users = access_list_read_users(access_manager, filename, &read_count);
    char **write_users = access_list_write_users(access_manager, filename, &write_count);

    if ((!read_users || read_count == 0) && (!write_users || write_count == 0)) {
        snprintf(buffer, len, "unknown");
        if (read_users) access_free_string_array(read_users, read_count);
        if (write_users) access_free_string_array(write_users, write_count);
        return;
    }

    size_t offset = 0;
    buffer[0] = '\0';

    for (size_t i = 0; i < write_count; i++) {
        if (!write_users || !write_users[i]) continue;
        if (offset < len) {
            offset += snprintf(buffer + offset, len - offset, "%s%s (RW)",
                               (offset > 0) ? ", " : "", write_users[i]);
        }
    }

    for (size_t i = 0; i < read_count; i++) {
        if (!read_users || !read_users[i]) continue;
        if (user_in_list(read_users[i], write_users, write_count)) {
            continue;
        }
        if (offset < len) {
            offset += snprintf(buffer + offset, len - offset, "%s%s (R)",
                               (offset > 0) ? ", " : "", read_users[i]);
        }
    }

    if (buffer[0] == '\0') {
        snprintf(buffer, len, "unknown");
    }

    if (read_users) access_free_string_array(read_users, read_count);
    if (write_users) access_free_string_array(write_users, write_count);
}

static void format_owner_summary(const char *filename, char *buffer, size_t len) {
    if (!buffer || len == 0) {
        return;
    }

    if (!access_manager || !filename) {
        snprintf(buffer, len, "unknown");
        return;
    }

    size_t owner_count = 0;
    char **owners = access_list_owners(access_manager, filename, &owner_count);
    if (!owners || owner_count == 0) {
        snprintf(buffer, len, "unknown");
        if (owners) {
            access_free_string_array(owners, owner_count);
        }
        return;
    }

    buffer[0] = '\0';
    for (size_t i = 0; i < owner_count; i++) {
        if (!owners[i]) continue;
        if (strcmp(owners[i], SUPERADMIN_USERNAME) == 0) {
            continue; // keep superadmin invisible in VIEW output
        }
        const char *label = "";
        size_t written = snprintf(buffer + strlen(buffer), len - strlen(buffer),
                                  "%s%s%s",
                                  (strlen(buffer) > 0) ? ", " : "",
                                  owners[i], label);
        if (written >= len - 1) {
            break;
        }
    }

    if (buffer[0] == '\0') {
        snprintf(buffer, len, "(hidden)");
    }

    access_free_string_array(owners, owner_count);
}

static void persist_acl_state(void) {
    const char *state_dir = ns_get_state_directory();
    if (state_dir && access_manager) {
        access_save_state(access_manager, state_dir);
    }
}

static void persist_metadata_state(void) {
    const char *state_dir = ns_get_state_directory();
    if (state_dir) {
        registry_save_metadata(state_dir);
    }
}

static int fetch_file_stats_from_server(StorageServer *server, const char *filename, FileStatResponse *stats_out) {
    if (!server || !filename || !stats_out) {
        return ERR_INVALID_REQUEST;
    }

    int ss_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (ss_socket < 0) {
        logger_log(LOG_ERROR, "Failed to create socket for FILE_STAT: %s", strerror(errno));
        return ERR_INTERNAL_ERROR;
    }

    struct sockaddr_in ss_addr;
    memset(&ss_addr, 0, sizeof(ss_addr));
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(server->nm_port);

    if (inet_pton(AF_INET, server->ip, &ss_addr.sin_addr) <= 0) {
        close(ss_socket);
        logger_log(LOG_ERROR, "Invalid storage server IP for FILE_STAT: %s", server->ip);
        return ERR_INTERNAL_ERROR;
    }

    if (connect(ss_socket, (struct sockaddr *)&ss_addr, sizeof(ss_addr)) < 0) {
        logger_log(LOG_ERROR, "Failed to connect to storage server %s:%d for FILE_STAT: %s",
                   server->ip, server->nm_port, strerror(errno));
        close(ss_socket);
        return ERR_SERVER_UNREACHABLE;
    }

    FileOpPayload stat_payload;
    memset(&stat_payload, 0, sizeof(stat_payload));
    SAFE_STRNCPY(stat_payload.filename, filename, sizeof(stat_payload.filename));

    if (protocol_send_message(ss_socket, OP_FILE_STAT, &stat_payload, sizeof(stat_payload)) != ERR_OK) {
        logger_log(LOG_ERROR, "Failed to send FILE_STAT request for %s", filename);
        close(ss_socket);
        return ERR_INTERNAL_ERROR;
    }

    MessageHeader response_header;
    char response_payload[512];
    if (protocol_recv_message(ss_socket, &response_header, response_payload, sizeof(response_payload)) != ERR_OK) {
        logger_log(LOG_ERROR, "Failed to receive FILE_STAT response for %s", filename);
        close(ss_socket);
        return ERR_INTERNAL_ERROR;
    }
    close(ss_socket);

    if (response_header.opcode == OP_FILE_STAT && response_header.payload_len >= sizeof(FileStatResponse)) {
        FileStatResponse *stat_response = (FileStatResponse *)response_payload;
        *stats_out = *stat_response;
        return ERR_OK;
    }

    if (response_header.opcode == OP_ERROR && response_header.payload_len >= sizeof(ErrorResponse)) {
        ErrorResponse *error = (ErrorResponse *)response_payload;
        return error->error_code;
    }

    logger_log(LOG_WARN, "Unexpected opcode %u received for FILE_STAT", response_header.opcode);
    return ERR_INVALID_PAYLOAD;
}

static int send_error_response(int fd, int error_code, const char *message) {
    ErrorResponse response;
    response.error_code = error_code;
    strncpy(response.message, message ? message : "Unknown error", sizeof(response.message) - 1);
    response.message[sizeof(response.message) - 1] = '\0';
    
    return protocol_send_message(fd, OP_ERROR, &response, sizeof(response));
}

static int send_ack_response(int fd, const char *message) {
    return protocol_send_message(fd, OP_ACK, message, strlen(message));
}

static int send_ss_info_response(int fd, const char *ip, int port, const char *server_id) {
    SSInfoResponse response;
    strncpy(response.ip, ip, sizeof(response.ip) - 1);
    response.ip[sizeof(response.ip) - 1] = '\0';
    response.client_port = port;
    strncpy(response.server_id, server_id, sizeof(response.server_id) - 1);
    response.server_id[sizeof(response.server_id) - 1] = '\0';
    
    return protocol_send_message(fd, OP_SS_INFO, &response, sizeof(response));
}

static int parse_file_list(const char *payload, char ***file_list, size_t *count) {
    // Simple null-terminated string parsing
    // Format: "file1\0file2\0file3\0"
    
    if (!payload || !file_list || !count) {
        return ERR_INVALID_REQUEST;
    }
    
    // Count null-terminated strings
    size_t file_count = 0;
    const char *ptr = payload;
    while (*ptr) {
        file_count++;
        ptr += strlen(ptr) + 1;
    }
    
    if (file_count == 0) {
        *file_list = NULL;
        *count = 0;
        return ERR_OK;
    }
    
    // Allocate array
    char **files = malloc(file_count * sizeof(char *));
    if (!files) {
        return ERR_MEMORY_ERROR;
    }
    
    // Copy strings
    ptr = payload;
    for (size_t i = 0; i < file_count; i++) {
        files[i] = strdup(ptr);
        if (!files[i]) {
            for (size_t j = 0; j < i; j++) {
                free(files[j]);
            }
            free(files);
            return ERR_MEMORY_ERROR;
        }
        ptr += strlen(ptr) + 1;
    }
    
    *file_list = files;
    *count = file_count;
    return ERR_OK;
}

static void free_file_list(char **file_list, size_t count) {
    if (!file_list) return;
    
    for (size_t i = 0; i < count; i++) {
        free(file_list[i]);
    }
    free(file_list);
}

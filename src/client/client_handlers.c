/**
 * OSN Course Project - Distributed File System
 * Client Handlers Implementation
 * 
 * Handles network communication with Name Server and Storage Servers.
 * Implements request/response logic for all client operations.
 */

#include "../../include/basic.h"
#include "../../include/protocol.h"
#include "../../include/error.h"
#include "../../include/client.h"
#include <strings.h>

static CommandHistory g_write_history = {0};

// Storage Server operation type constants (from teammate's specification)
#define OP_SS_READ    0
#define OP_SS_CREATE  1
#define OP_SS_WRITE   2
#define OP_SS_UNDO    3
#define OP_SS_DELETE  4
#define OP_SS_STREAM  5

/**
 * Helper function to allocate a message buffer
 * Avoids stack overflow by using heap allocation
 */
static char* alloc_message_buffer(void) {
    char *buffer = malloc(MAX_MESSAGE_SIZE);
    if (!buffer) {
        client_log_error(ERR_INTERNAL_ERROR, "Failed to allocate message buffer");
    }
    return buffer;
}

/**
 * Initialize connection to the Name Server
 */
int client_connect_to_nm(ClientState *state) {
    if (!state) {
        return ERR_INVALID_REQUEST;
    }
    
    // Create socket
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        client_log_error(ERR_NETWORK_ERROR, "Failed to create socket");
        return ERR_NETWORK_ERROR;
    }
    
    // Setup server address
    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(state->nm_port);
    
    if (inet_pton(AF_INET, state->nm_ip, &server_addr.sin_addr) <= 0) {
        close(sock);
        client_log_error(ERR_NETWORK_ERROR, "Invalid Name Server address");
        return ERR_NETWORK_ERROR;
    }
    
    // Connect to server
    if (connect(sock, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        close(sock);
        client_log_error(ERR_NETWORK_ERROR, "Failed to connect to Name Server");
        return ERR_NETWORK_ERROR;
    }
    
    state->nm_socket = sock;
    state->connected = true;
    
    return ERR_OK;
}

/**
 * Register client with the Name Server
 */
int client_register_with_nm(ClientState *state) {
    if (!state || state->nm_socket < 0) {
        return ERR_INVALID_REQUEST;
    }
    
    // Build registration payload
    ClientRegistrationPayload payload;
    memset(&payload, 0, sizeof(payload));
    SAFE_STRNCPY(payload.username, state->username, sizeof(payload.username));
    SAFE_STRNCPY(payload.ip, "0.0.0.0", sizeof(payload.ip));
    payload.port = 0;
    
    // Send registration message
    int result = protocol_send_message(state->nm_socket, OP_REGISTER_CLIENT, 
                                      &payload, sizeof(payload));
    if (result != ERR_OK) {
        fprintf(stderr, "Failed to send registration\n");
        return result;
    }
    
    // Allocate response buffer dynamically to avoid stack overflow
    char *response_buffer = malloc(4096); // Use smaller buffer for now
    if (!response_buffer) {
        fprintf(stderr, "Failed to allocate response buffer\n");
        return ERR_INTERNAL_ERROR;
    }
    
    // Receive response
    MessageHeader header;
    memset(&header, 0, sizeof(header));
    result = protocol_recv_message(state->nm_socket, &header, response_buffer, 4096);
    
    if (result != ERR_OK) {
        fprintf(stderr, "Failed to receive registration response\n");
        free(response_buffer);
        return result;
    }
    
    // Check response type
    int ret = ERR_INTERNAL_ERROR;
    if (header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)response_buffer;
        fprintf(stderr, "Registration error: %s\n", error->message);
        ret = error->error_code;
    } else if (header.opcode == OP_ACK) {
        ret = ERR_OK;
    }
    
    free(response_buffer);
    return ret;
}

/**
 * Connect to a storage server
 */
int connect_to_storage_server(const char *ss_ip, int ss_port) {
    if (!ss_ip) {
        return -1;
    }
    
    // Create socket
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        client_log_error(ERR_NETWORK_ERROR, "Failed to create socket for storage server");
        return -1;
    }
    
    // Setup server address
    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(ss_port);
    
    if (inet_pton(AF_INET, ss_ip, &server_addr.sin_addr) <= 0) {
        close(sock);
        client_log_error(ERR_NETWORK_ERROR, "Invalid storage server address");
        return -1;
    }
    
    // Connect to server
    if (connect(sock, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        close(sock);
        client_log_error(ERR_NETWORK_ERROR, "Failed to connect to storage server");
        return -1;
    }
    
    client_log_network("CONNECTED", ss_ip, ss_port, "Connected to storage server");
    
    return sock;
}

/**
 * Close storage server connection
 */
void close_storage_server(int ss_socket) {
    if (ss_socket >= 0) {
        close(ss_socket);
    }
}

/**
 * Handle VIEW command - list files
 */
int handle_view_command(ClientState *state, const ParsedCommand *cmd) {
    if (!state || !cmd) {
        return ERR_INVALID_REQUEST;
    }
    
    // Reconnect to Name Server (NS closes connection after each request)
    if (state->nm_socket >= 0) {
        close(state->nm_socket);
    }
    if (client_connect_to_nm(state) != ERR_OK) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to reconnect to Name Server");
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Build request payload
    FileOpPayload payload;
    memset(&payload, 0, sizeof(payload));
    SAFE_STRNCPY(payload.username, state->username, sizeof(payload.username));
    payload.flags = cmd->flags;
    
    // Send request to Name Server
    int result = protocol_send_message(state->nm_socket, OP_VIEW, &payload, sizeof(payload));
    if (result != ERR_OK) {
        display_error(result, "Failed to send VIEW request");
        return result;
    }
    
    // Allocate response buffer
    char *response_buffer = alloc_message_buffer();
    if (!response_buffer) {
        return ERR_INTERNAL_ERROR;
    }
    
    // Receive response
    MessageHeader header;
    result = protocol_recv_message(state->nm_socket, &header, response_buffer, MAX_MESSAGE_SIZE);
    
    if (result != ERR_OK) {
        display_error(result, "Failed to receive VIEW response");
        free(response_buffer);
        return result;
    }
    
    // Handle response
    if (header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)response_buffer;
        int err_code = error->error_code;
        display_error(error->error_code, error->message);
        free(response_buffer);
        return err_code;
    } else if (header.opcode == OP_FILE_LIST || header.opcode == OP_ACK) {
        response_buffer[header.payload_len] = '\0';
        display_file_list(response_buffer, cmd->flags);
        free(response_buffer);
        return ERR_OK;
    }
    
    free(response_buffer);
    return ERR_INTERNAL_ERROR;
}

/**
 * Handle READ command - read entire file
 */
int handle_read_command(ClientState *state, const ParsedCommand *cmd) {
    if (!state || !cmd) {
        return ERR_INVALID_REQUEST;
    }
    
    // Reconnect to Name Server (NS closes connection after each request)
    if (state->nm_socket >= 0) {
        close(state->nm_socket);
    }
    if (client_connect_to_nm(state) != ERR_OK) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to reconnect to Name Server");
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Build request payload
    FileOpPayload payload;
    memset(&payload, 0, sizeof(payload));
    SAFE_STRNCPY(payload.username, state->username, sizeof(payload.username));
    SAFE_STRNCPY(payload.filename, cmd->filename, sizeof(payload.filename));
    
    // Send request to Name Server
    int result = protocol_send_message(state->nm_socket, OP_READ, &payload, sizeof(payload));
    if (result != ERR_OK) {
        display_error(result, "Failed to send READ request");
        return result;
    }
    
    // Allocate response buffer
    char *response_buffer = alloc_message_buffer();
    if (!response_buffer) {
        return ERR_INTERNAL_ERROR;
    }
    
    // Receive SS info response
    MessageHeader header;
    result = protocol_recv_message(state->nm_socket, &header, response_buffer, MAX_MESSAGE_SIZE);
    
    if (result != ERR_OK) {
        display_error(result, "Failed to receive READ response");
        free(response_buffer);
        return result;
    }
    
    // Handle error response
    if (header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)response_buffer;
        int err_code = error->error_code;
        display_error(error->error_code, error->message);
        free(response_buffer);
        return err_code;
    }
    
    // Expect SS info response
    if (header.opcode != OP_SS_INFO) {
        display_error(ERR_INTERNAL_ERROR, "Unexpected response from Name Server");
        free(response_buffer);
        return ERR_INTERNAL_ERROR;
    }
    
    SSInfoResponse *ss_info = (SSInfoResponse *)response_buffer;
    char ss_ip[64];
    SAFE_STRNCPY(ss_ip, ss_info->ip, sizeof(ss_ip));
    int ss_port = ss_info->client_port;
    
    // Connect to storage server
    int ss_socket = connect_to_storage_server(ss_ip, ss_port);
    if (ss_socket < 0) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to connect to storage server");
        free(response_buffer);
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Send READ command to storage server
    char ss_command[1024];
    snprintf(ss_command, sizeof(ss_command), "READ %s", cmd->filename);
    if (send(ss_socket, ss_command, strlen(ss_command), 0) < 0) {
        display_error(ERR_NETWORK_ERROR, "Failed to send READ command to storage server");
        free(response_buffer);
        close_storage_server(ss_socket);
        return ERR_NETWORK_ERROR;
    }
    
    // Free the SS info buffer as we're done with it
    free(response_buffer);
    
    // Allocate file buffer
    char *file_buffer = alloc_message_buffer();
    if (!file_buffer) {
        close_storage_server(ss_socket);
        return ERR_INTERNAL_ERROR;
    }
    
    // First, receive the SIZE message from storage server
    char size_buffer[256];
    ssize_t bytes_received = recv(ss_socket, size_buffer, sizeof(size_buffer) - 1, 0);
    
    if (bytes_received <= 0) {
        display_error(ERR_NETWORK_ERROR, "Failed to receive size info from storage server");
        free(file_buffer);
        close_storage_server(ss_socket);
        return ERR_NETWORK_ERROR;
    }
    
    size_buffer[bytes_received] = '\0';
    
    // Check if it's an error response
    if (strncmp(size_buffer, "ERROR:", 6) == 0) {
        display_error(ERR_FILE_NOT_FOUND, size_buffer + 6);
        free(file_buffer);
        close_storage_server(ss_socket);
        return ERR_FILE_NOT_FOUND;
    }
    
    // Parse the size from "SIZE:xxxx\n" format
    long file_size = 0;
    if (sscanf(size_buffer, "SIZE:%ld", &file_size) != 1) {
        display_error(ERR_INTERNAL_ERROR, "Invalid size response from storage server");
        free(file_buffer);
        close_storage_server(ss_socket);
        return ERR_INTERNAL_ERROR;
    }
    
    // Now read the actual file content in a loop
    long total_bytes_read = 0;
    int buffer_offset = 0;
    
    while (total_bytes_read < file_size && buffer_offset < MAX_MESSAGE_SIZE - 1) {
        ssize_t bytes_read = recv(ss_socket, file_buffer + buffer_offset, 
                                 MAX_MESSAGE_SIZE - buffer_offset - 1, 0);
        
        if (bytes_read <= 0) {
            // Connection closed or error
            if (bytes_read < 0) {
                display_error(ERR_NETWORK_ERROR, "Error reading file content from storage server");
                free(file_buffer);
                close_storage_server(ss_socket);
                return ERR_NETWORK_ERROR;
            }
            break; // Connection closed normally
        }
        
        buffer_offset += bytes_read;
        total_bytes_read += bytes_read;
    }
    
    // Null-terminate the buffer
    file_buffer[buffer_offset] = '\0';
    
    // Display the file content (strip any trailing "END_OF_FILE" marker if present)
    char *end_marker = strstr(file_buffer, "\nEND_OF_FILE");
    if (end_marker) {
        *end_marker = '\0';
    }
    
    display_file_content(file_buffer);
    
    free(file_buffer);
    close_storage_server(ss_socket);
    return ERR_OK;
}

/**
 * Handle CREATE command - create new file
 */
/**
 * Handle CREATE command - create a new file
 */
int handle_create_command(ClientState *state, const ParsedCommand *cmd) {
    if (!state || !cmd) {
        return ERR_INVALID_REQUEST;
    }
    
    // Reconnect to Name Server (NS closes connection after each request)
    if (state->nm_socket >= 0) {
        close(state->nm_socket);
    }
    if (client_connect_to_nm(state) != ERR_OK) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to reconnect to Name Server");
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Build request payload
    FileOpPayload payload;
    memset(&payload, 0, sizeof(payload));
    SAFE_STRNCPY(payload.username, state->username, sizeof(payload.username));
    SAFE_STRNCPY(payload.filename, cmd->filename, sizeof(payload.filename));
    
    // Send request to Name Server
    int result = protocol_send_message(state->nm_socket, OP_CREATE, &payload, sizeof(payload));
    if (result != ERR_OK) {
        display_error(result, "Failed to send CREATE request");
        return result;
    }
    
    // Allocate response buffer
    char *response_buffer = alloc_message_buffer();
    if (!response_buffer) {
        return ERR_INTERNAL_ERROR;
    }
    
    // Receive response
    MessageHeader header;
    result = protocol_recv_message(state->nm_socket, &header, response_buffer, MAX_MESSAGE_SIZE);
    
    if (result != ERR_OK) {
        display_error(result, "Failed to receive CREATE response");
        free(response_buffer);
        return result;
    }
    
    // Handle response
    if (header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)response_buffer;
        int err_code = error->error_code;
        display_error(error->error_code, error->message);
        free(response_buffer);
        return err_code;
    } else if (header.opcode == OP_ACK) {
        display_success("File created successfully!");
        free(response_buffer);
        return ERR_OK;
    }
    
    free(response_buffer);
    return ERR_INTERNAL_ERROR;
}

/**
 * Handle WRITE command - write to file
 */
int handle_write_command(ClientState *state, const ParsedCommand *cmd) {
    if (!state || !cmd) {
        return ERR_INVALID_REQUEST;
    }
    
    // Reconnect to Name Server (NS closes connection after each request)
    if (state->nm_socket >= 0) {
        close(state->nm_socket);
    }
    if (client_connect_to_nm(state) != ERR_OK) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to reconnect to Name Server");
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Check write access BEFORE collecting write operations
    FileOpPayload payload;
    memset(&payload, 0, sizeof(payload));
    SAFE_STRNCPY(payload.username, state->username, sizeof(payload.username));
    SAFE_STRNCPY(payload.filename, cmd->filename, sizeof(payload.filename));
    payload.flags = cmd->sentence_number;
    
    // Send request to Name Server to check permissions
    int result = protocol_send_message(state->nm_socket, OP_WRITE, &payload, sizeof(payload));
    if (result != ERR_OK) {
        display_error(result, "Failed to send WRITE request");
        return result;
    }
    
    // Allocate response buffer
    char *response_buffer = alloc_message_buffer();
    if (!response_buffer) {
        return ERR_INTERNAL_ERROR;
    }
    
    // Receive response
    MessageHeader header;
    result = protocol_recv_message(state->nm_socket, &header, response_buffer, MAX_MESSAGE_SIZE);
    
    if (result != ERR_OK) {
        display_error(result, "Failed to receive WRITE response");
        free(response_buffer);
        return result;
    }
    
    // Handle error response (including access denied)
    if (header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)response_buffer;
        int err_code = error->error_code;
        display_error(error->error_code, error->message);
        free(response_buffer);
        return err_code;
    }
    
    // Expect SS info response
    if (header.opcode != OP_SS_INFO) {
        display_error(ERR_INTERNAL_ERROR, "Unexpected response from Name Server");
        free(response_buffer);
        return ERR_INTERNAL_ERROR;
    }
    
    SSInfoResponse *ss_info = (SSInfoResponse *)response_buffer;
    
    // Permission granted - now collect write operations
    // Connect to storage server (we already have SS info from permission check)
    int ss_socket = connect_to_storage_server(ss_info->ip, ss_info->client_port);
    if (ss_socket < 0) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to connect to storage server");
        free(response_buffer);
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Free the SS info buffer (no longer needed)
    free(response_buffer);
    response_buffer = NULL;
    
    // Send WRITE command to storage server first
    char ss_command[1024];
    snprintf(ss_command, sizeof(ss_command), "WRITE %s", cmd->filename);
    if (send(ss_socket, ss_command, strlen(ss_command), 0) < 0) {
        display_error(ERR_NETWORK_ERROR, "Failed to send WRITE command to storage server");
        close_storage_server(ss_socket);
        return ERR_NETWORK_ERROR;
    }
    
    // Small delay to let storage server process the command (100ms)
    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 100000;
    select(0, NULL, NULL, NULL, &tv);
    
    // Request sentence lock before collecting input
    char lock_cmd[64];
    snprintf(lock_cmd, sizeof(lock_cmd), "LOCK %d\n", cmd->sentence_number);
    if (send(ss_socket, lock_cmd, strlen(lock_cmd), 0) < 0) {
        display_error(ERR_NETWORK_ERROR, "Failed to send lock request to storage server");
        close_storage_server(ss_socket);
        return ERR_NETWORK_ERROR;
    }

    char lock_response[128];
    ssize_t lock_bytes = recv(ss_socket, lock_response, sizeof(lock_response) - 1, 0);
    if (lock_bytes <= 0) {
        display_error(ERR_NETWORK_ERROR, "No response from storage server for lock request");
        close_storage_server(ss_socket);
        return ERR_NETWORK_ERROR;
    }
    lock_response[lock_bytes] = '\0';
    if (strncmp(lock_response, "LOCKED", 6) != 0) {
        for (ssize_t i = lock_bytes - 1; i >= 0; i--) {
            if (lock_response[i] == '\n' || lock_response[i] == '\r') {
                lock_response[i] = '\0';
            } else {
                break;
            }
        }
        display_error(ERR_FILE_LOCKED, lock_response);
        close_storage_server(ss_socket);
        return ERR_FILE_LOCKED;
    }

    printf("Enter write operations (word_index content), type 'ETIRW' when done:\n");

    char line[MAX_MESSAGE_LENGTH];
    while (1) {
        int rc = read_command_with_history("Client: ", line, sizeof(line), &g_write_history);
        if (rc < 0) {
            printf("Input ended unexpectedly. Aborting write.\n");
            close_storage_server(ss_socket);
            return ERR_INVALID_REQUEST;
        }
        if (rc == 0) {
            continue;
        }

        if (strcasecmp(line, "ETIRW") == 0) {
            const char *terminator = "ETIRW\n";
            if (send(ss_socket, terminator, strlen(terminator), 0) != (ssize_t)strlen(terminator)) {
                display_error(ERR_NETWORK_ERROR, "Failed to send write terminator to storage server");
                close_storage_server(ss_socket);
                return ERR_NETWORK_ERROR;
            }
            break;
        }

        char *space = strpbrk(line, " \t");
        if (!space) {
            printf("Format error: expected '<word_index> <content>'. Please retry.\n");
            continue;
        }

        *space = '\0';
        char *content_ptr = space + 1;
        while (*content_ptr == ' ' || *content_ptr == '\t') {
            content_ptr++;
        }
        if (*content_ptr == '\0') {
            printf("Format error: missing content after index.\n");
            continue;
        }

        errno = 0;
        char *endptr = NULL;
        long word_index = strtol(line, &endptr, 10);
        if (errno != 0 || !endptr || *endptr != '\0' || word_index < 0) {
            printf("Format error: word index must be a non-negative integer.\n");
            continue;
        }

        char send_buffer[MAX_MESSAGE_LENGTH];
        int send_len = snprintf(send_buffer, sizeof(send_buffer), "%ld %s\n", word_index, content_ptr);
        if (send_len < 0 || send_len >= (int)sizeof(send_buffer)) {
            printf("Input too long, please shorten your content.\n");
            continue;
        }

        if (send(ss_socket, send_buffer, send_len, 0) != send_len) {
            display_error(ERR_NETWORK_ERROR, "Failed to send write data to storage server");
            close_storage_server(ss_socket);
            return ERR_NETWORK_ERROR;
        }

        history_add_entry(&g_write_history, line);
    }

    // Receive acknowledgment
    char ack_buffer[256];
    ssize_t bytes_read = recv(ss_socket, ack_buffer, sizeof(ack_buffer) - 1, 0);
    if (bytes_read > 0) {
        ack_buffer[bytes_read] = '\0';
        if (strstr(ack_buffer, "SUCCESS") || strstr(ack_buffer, "OK")) {
            display_success("Write successful!");
        } else if (strstr(ack_buffer, "Locked")) {
            display_error(ERR_FILE_LOCKED, ack_buffer);
        } else {
            display_error(ERR_INTERNAL_ERROR, ack_buffer);
        }
    } else {
        display_error(ERR_NETWORK_ERROR, "No acknowledgment from storage server");
    }

    close_storage_server(ss_socket);
    return ERR_OK;
}

/**
 * Handle DELETE command - delete file
 */
int handle_delete_command(ClientState *state, const ParsedCommand *cmd) {
    if (!state || !cmd) {
        return ERR_INVALID_REQUEST;
    }
    
    // Reconnect to Name Server (NS closes connection after each request)
    if (state->nm_socket >= 0) {
        close(state->nm_socket);
    }
    if (client_connect_to_nm(state) != ERR_OK) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to reconnect to Name Server");
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Build request payload
    FileOpPayload payload;
    memset(&payload, 0, sizeof(payload));
    SAFE_STRNCPY(payload.username, state->username, sizeof(payload.username));
    SAFE_STRNCPY(payload.filename, cmd->filename, sizeof(payload.filename));
    
    // Send request to Name Server
    int result = protocol_send_message(state->nm_socket, OP_DELETE, &payload, sizeof(payload));
    if (result != ERR_OK) {
        display_error(result, "Failed to send DELETE request");
        return result;
    }
    
    // Allocate response buffer
    char *response_buffer = alloc_message_buffer();
    if (!response_buffer) {
        return ERR_INTERNAL_ERROR;
    }
    
    // Receive response
    MessageHeader header;
    result = protocol_recv_message(state->nm_socket, &header, response_buffer, MAX_MESSAGE_SIZE);
    
    if (result != ERR_OK) {
        display_error(result, "Failed to receive DELETE response");
        free(response_buffer);
        return result;
    }
    
    // Handle response
    if (header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)response_buffer;
        int err_code = error->error_code;
        display_error(error->error_code, error->message);
        free(response_buffer);
        return err_code;
    } else if (header.opcode == OP_ACK) {
        char success_msg[256];
        snprintf(success_msg, sizeof(success_msg), "File '%s' deleted successfully!", cmd->filename);
        display_success(success_msg);
        free(response_buffer);
        return ERR_OK;
    }
    
    free(response_buffer);
    return ERR_INTERNAL_ERROR;
}

/**
 * Handle UNDO command - undo last file modification
 */
int handle_undo_command(ClientState *state, const ParsedCommand *cmd) {
    if (!state || !cmd) {
        return ERR_INVALID_REQUEST;
    }
    
    // Reconnect to Name Server (NS closes connection after each request)
    if (state->nm_socket >= 0) {
        close(state->nm_socket);
    }
    if (client_connect_to_nm(state) != ERR_OK) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to reconnect to Name Server");
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Build request payload
    FileOpPayload payload;
    memset(&payload, 0, sizeof(payload));
    SAFE_STRNCPY(payload.username, state->username, sizeof(payload.username));
    SAFE_STRNCPY(payload.filename, cmd->filename, sizeof(payload.filename));
    
    // Send request to Name Server (UNDO)
    int result = protocol_send_message(state->nm_socket, OP_UNDO, &payload, sizeof(payload));
    if (result != ERR_OK) {
        display_error(result, "Failed to send UNDO request");
        return result;
    }
    
    // Allocate response buffer
    char *response_buffer = alloc_message_buffer();
    if (!response_buffer) {
        return ERR_INTERNAL_ERROR;
    }
    
    // Receive SS info response
    MessageHeader header;
    result = protocol_recv_message(state->nm_socket, &header, response_buffer, MAX_MESSAGE_SIZE);
    
    if (result != ERR_OK) {
        display_error(result, "Failed to receive UNDO response");
        free(response_buffer);
        return result;
    }
    
    // Handle error response
    if (header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)response_buffer;
        int err_code = error->error_code;
        display_error(error->error_code, error->message);
        free(response_buffer);
        return err_code;
    }
    
    // Expect SS info response
    if (header.opcode != OP_SS_INFO) {
        // Name server may handle this directly
        if (header.opcode == OP_ACK) {
            display_success("Undo successful!");
            free(response_buffer);
            return ERR_OK;
        }
        display_error(ERR_INTERNAL_ERROR, "Unexpected response from Name Server");
        free(response_buffer);
        return ERR_INTERNAL_ERROR;
    }
    
    SSInfoResponse *ss_info = (SSInfoResponse *)response_buffer;
    
    // Connect to storage server
    int ss_socket = connect_to_storage_server(ss_info->ip, ss_info->client_port);
    if (ss_socket < 0) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to connect to storage server");
        free(response_buffer);
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Send UNDO command to storage server
    char ss_command[1024];
    snprintf(ss_command, sizeof(ss_command), "UNDO %s", cmd->filename);
    if (send(ss_socket, ss_command, strlen(ss_command), 0) < 0) {
        display_error(ERR_NETWORK_ERROR, "Failed to send UNDO command to storage server");
        free(response_buffer);
        close_storage_server(ss_socket);
        return ERR_NETWORK_ERROR;
    }
    
    // Free response buffer
    free(response_buffer);
    
    // Receive acknowledgment
    char ack_buffer[256];
    ssize_t bytes_read = recv(ss_socket, ack_buffer, sizeof(ack_buffer) - 1, 0);
    if (bytes_read <= 0) {
        display_error(ERR_NETWORK_ERROR, "No response from storage server");
        close_storage_server(ss_socket);
        return ERR_NETWORK_ERROR;
    }

    ack_buffer[bytes_read] = '\0';
    close_storage_server(ss_socket);

    if (strncmp(ack_buffer, "ERROR:", 6) == 0) {
        const char *detail = ack_buffer + 6;
        int err_code = ERR_INTERNAL_ERROR;
        if (strstr(detail, "FILE_NOT_FOUND")) {
            err_code = ERR_FILE_NOT_FOUND;
        } else if (strstr(detail, "NO_UNDO_AVAILABLE")) {
            err_code = ERR_INVALID_REQUEST;
        }
        display_error(err_code, detail);
        return err_code;
    }

    display_success("Undo successful!");
    return ERR_OK;
}

/**
 * Handle INFO command - get file metadata
 */
int handle_info_command(ClientState *state, const ParsedCommand *cmd) {
    if (!state || !cmd) {
        return ERR_INVALID_REQUEST;
    }
    
    // Reconnect to Name Server (NS closes connection after each request)
    if (state->nm_socket >= 0) {
        close(state->nm_socket);
    }
    if (client_connect_to_nm(state) != ERR_OK) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to reconnect to Name Server");
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Build request payload
    FileOpPayload payload;
    memset(&payload, 0, sizeof(payload));
    SAFE_STRNCPY(payload.username, state->username, sizeof(payload.username));
    SAFE_STRNCPY(payload.filename, cmd->filename, sizeof(payload.filename));
    
    // Send request to Name Server
    int result = protocol_send_message(state->nm_socket, OP_INFO, &payload, sizeof(payload));
    if (result != ERR_OK) {
        display_error(result, "Failed to send INFO request");
        return result;
    }
    
    // Allocate response buffer
    char *response_buffer = alloc_message_buffer();
    if (!response_buffer) {
        return ERR_INTERNAL_ERROR;
    }
    
    // Receive response
    MessageHeader header;
    result = protocol_recv_message(state->nm_socket, &header, response_buffer, MAX_MESSAGE_SIZE);
    
    if (result != ERR_OK) {
        display_error(result, "Failed to receive INFO response");
        free(response_buffer);
        return result;
    }
    
    // Handle response
    if (header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)response_buffer;
        int err_code = error->error_code;
        display_error(error->error_code, error->message);
        free(response_buffer);
        return err_code;
    } else if (header.opcode == OP_FILE_INFO || header.opcode == OP_ACK) {
        response_buffer[header.payload_len] = '\0';
        display_file_info(response_buffer);
        free(response_buffer);
        return ERR_OK;
    }
    
    free(response_buffer);
    return ERR_INTERNAL_ERROR;
}

/**
 * Handle STREAM command - stream file content word by word
 */
int handle_stream_command(ClientState *state, const ParsedCommand *cmd) {
    if (!state || !cmd) {
        return ERR_INVALID_REQUEST;
    }
    
    // Reconnect to Name Server (NS closes connection after each request)
    if (state->nm_socket >= 0) {
        close(state->nm_socket);
    }
    if (client_connect_to_nm(state) != ERR_OK) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to reconnect to Name Server");
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Build request payload
    FileOpPayload payload;
    memset(&payload, 0, sizeof(payload));
    SAFE_STRNCPY(payload.username, state->username, sizeof(payload.username));
    SAFE_STRNCPY(payload.filename, cmd->filename, sizeof(payload.filename));
    
    // Send request to Name Server
    int result = protocol_send_message(state->nm_socket, OP_STREAM, &payload, sizeof(payload));
    if (result != ERR_OK) {
        display_error(result, "Failed to send STREAM request");
        return result;
    }
    
    // Allocate response buffer
    char *response_buffer = alloc_message_buffer();
    if (!response_buffer) {
        return ERR_INTERNAL_ERROR;
    }
    
    // Receive SS info response
    MessageHeader header;
    result = protocol_recv_message(state->nm_socket, &header, response_buffer, MAX_MESSAGE_SIZE);
    
    if (result != ERR_OK) {
        display_error(result, "Failed to receive STREAM response");
        free(response_buffer);
        return result;
    }
    
    // Handle error response
    if (header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)response_buffer;
        int err_code = error->error_code;
        display_error(error->error_code, error->message);
        free(response_buffer);
        return err_code;
    }
    
    // Expect SS info response
    if (header.opcode != OP_SS_INFO) {
        display_error(ERR_INTERNAL_ERROR, "Unexpected response from Name Server");
        free(response_buffer);
        return ERR_INTERNAL_ERROR;
    }
    
    SSInfoResponse *ss_info = (SSInfoResponse *)response_buffer;
    
    // Connect to storage server
    int ss_socket = connect_to_storage_server(ss_info->ip, ss_info->client_port);
    if (ss_socket < 0) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to connect to storage server");
        free(response_buffer);
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Send STREAM command to storage server
    char ss_command[1024];
    snprintf(ss_command, sizeof(ss_command), "STREAM %s", cmd->filename);
    if (send(ss_socket, ss_command, strlen(ss_command), 0) < 0) {
        display_error(ERR_NETWORK_ERROR, "Failed to send STREAM command to storage server");
        free(response_buffer);
        close_storage_server(ss_socket);
        return ERR_NETWORK_ERROR;
    }
    
    // Free response buffer
    free(response_buffer);
    
    // Read and display words as they arrive
    // The storage server sends words with built-in delays
    char word_buffer[256];
    int word_pos = 0;
    char ch;
    
    printf("\nStreaming '%s':\n", cmd->filename);
    printf("-------------------------------------------\n");
    
    while (recv(ss_socket, &ch, 1, 0) == 1) {
        if (ch == ' ' || ch == '\n' || ch == '\t') {
            if (word_pos > 0) {
                word_buffer[word_pos] = '\0';
                printf("%s ", word_buffer);
                fflush(stdout);
                word_pos = 0;
            }
            if (ch == '\n') {
                printf("\n");
            }
        } else {
            if (word_pos < sizeof(word_buffer) - 1) {
                word_buffer[word_pos++] = ch;
            }
        }
    }
    
    // Print last word if any
    if (word_pos > 0) {
        word_buffer[word_pos] = '\0';
        printf("%s", word_buffer);
        fflush(stdout);
    }
    
    printf("\n-------------------------------------------\n");
    printf("Stream complete.\n");
    
    close_storage_server(ss_socket);
    return ERR_OK;
}

/**
 * Handle LIST command - list all users
 */
int handle_list_command(ClientState *state, const ParsedCommand *cmd) {
    if (!state || !cmd) {
        return ERR_INVALID_REQUEST;
    }
    
    // Reconnect to Name Server (NS closes connection after each request)
    if (state->nm_socket >= 0) {
        close(state->nm_socket);
    }
    if (client_connect_to_nm(state) != ERR_OK) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to reconnect to Name Server");
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Build request payload (minimal for LIST)
    FileOpPayload payload;
    memset(&payload, 0, sizeof(payload));
    SAFE_STRNCPY(payload.username, state->username, sizeof(payload.username));
    
    // Send request to Name Server
    int result = protocol_send_message(state->nm_socket, OP_LIST, &payload, sizeof(payload));
    if (result != ERR_OK) {
        display_error(result, "Failed to send LIST request");
        return result;
    }
    
    // Allocate response buffer
    char *response_buffer = alloc_message_buffer();
    if (!response_buffer) {
        return ERR_INTERNAL_ERROR;
    }
    
    // Receive response
    MessageHeader header;
    result = protocol_recv_message(state->nm_socket, &header, response_buffer, MAX_MESSAGE_SIZE);
    
    if (result != ERR_OK) {
        display_error(result, "Failed to receive LIST response");
        free(response_buffer);
        return result;
    }
    
    // Handle response
    if (header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)response_buffer;
        int err_code = error->error_code;
        display_error(error->error_code, error->message);
        free(response_buffer);
        return err_code;
    } else if (header.opcode == OP_ACK) {
        response_buffer[header.payload_len] = '\0';
        display_user_list(response_buffer);
        free(response_buffer);
        return ERR_OK;
    }
    
    free(response_buffer);
    return ERR_INTERNAL_ERROR;
}

/**
 * Handle ADDACCESS command - grant access to user
 */
int handle_addaccess_command(ClientState *state, const ParsedCommand *cmd) {
    if (!state || !cmd) {
        return ERR_INVALID_REQUEST;
    }
    
    // Reconnect to Name Server (NS closes connection after each request)
    if (state->nm_socket >= 0) {
        close(state->nm_socket);
    }
    if (client_connect_to_nm(state) != ERR_OK) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to reconnect to Name Server");
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Build request payload
    // For access control, we'll pack filename and target_user in the payload
    char access_payload[sizeof(FileOpPayload) + MAX_USERNAME_LENGTH];
    memset(access_payload, 0, sizeof(access_payload)); // Zero entire buffer
    
    FileOpPayload *payload = (FileOpPayload *)access_payload;
    SAFE_STRNCPY(payload->username, state->username, sizeof(payload->username));
    SAFE_STRNCPY(payload->filename, cmd->filename, sizeof(payload->filename));
    
    // Append target username after the payload
    char *target_ptr = access_payload + sizeof(FileOpPayload);
    strncpy(target_ptr, cmd->target_user, MAX_USERNAME_LENGTH - 1);
    target_ptr[MAX_USERNAME_LENGTH - 1] = '\0';
    
    // Choose opcode based on access type
    OpCode opcode = (cmd->access_type == ACCESS_READ) ? OP_ADDACCESS_R : OP_ADDACCESS_W;
    
    // Send request to Name Server
    int result = protocol_send_message(state->nm_socket, opcode, 
                                      access_payload, sizeof(FileOpPayload) + strlen(cmd->target_user) + 1);
    
    if (result != ERR_OK) {
        display_error(result, "Failed to send ADDACCESS request");
        return result;
    }
    
    // Allocate response buffer
    char *response_buffer = alloc_message_buffer();
    if (!response_buffer) {
        return ERR_INTERNAL_ERROR;
    }
    
    // Receive response
    MessageHeader header;
    result = protocol_recv_message(state->nm_socket, &header, response_buffer, MAX_MESSAGE_SIZE);
    
    if (result != ERR_OK) {
        display_error(result, "Failed to receive ADDACCESS response");
        free(response_buffer);
        return result;
    }
    
    // Handle response
    if (header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)response_buffer;
        int err_code = error->error_code;
        display_error(error->error_code, error->message);
        free(response_buffer);
        return err_code;
    } else if (header.opcode == OP_ACK) {
        display_success("Access granted successfully!");
        free(response_buffer);
        return ERR_OK;
    }
    
    free(response_buffer);
    return ERR_INTERNAL_ERROR;
}

/**
 * Handle REMACCESS command - revoke access from user
 */
int handle_remaccess_command(ClientState *state, const ParsedCommand *cmd) {
    if (!state || !cmd) {
        return ERR_INVALID_REQUEST;
    }
    
    // Reconnect to Name Server (NS closes connection after each request)
    if (state->nm_socket >= 0) {
        close(state->nm_socket);
    }
    if (client_connect_to_nm(state) != ERR_OK) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to reconnect to Name Server");
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Build request payload
    char access_payload[sizeof(FileOpPayload) + MAX_USERNAME_LENGTH];
    memset(access_payload, 0, sizeof(access_payload)); // Zero entire buffer
    
    FileOpPayload *payload = (FileOpPayload *)access_payload;
    SAFE_STRNCPY(payload->username, state->username, sizeof(payload->username));
    SAFE_STRNCPY(payload->filename, cmd->filename, sizeof(payload->filename));
    
    // Append target username after the payload
    char *target_ptr = access_payload + sizeof(FileOpPayload);
    strncpy(target_ptr, cmd->target_user, MAX_USERNAME_LENGTH - 1);
    target_ptr[MAX_USERNAME_LENGTH - 1] = '\0';
    
    // Send request to Name Server
    int result = protocol_send_message(state->nm_socket, OP_REMACCESS, 
                                      access_payload, sizeof(FileOpPayload) + strlen(cmd->target_user) + 1);
    if (result != ERR_OK) {
        display_error(result, "Failed to send REMACCESS request");
        return result;
    }
    
    // Allocate response buffer
    char *response_buffer = alloc_message_buffer();
    if (!response_buffer) {
        return ERR_INTERNAL_ERROR;
    }
    
    // Receive response
    MessageHeader header;
    result = protocol_recv_message(state->nm_socket, &header, response_buffer, MAX_MESSAGE_SIZE);
    
    if (result != ERR_OK) {
        display_error(result, "Failed to receive REMACCESS response");
        free(response_buffer);
        return result;
    }
    
    // Handle response
    if (header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)response_buffer;
        int err_code = error->error_code;
        display_error(error->error_code, error->message);
        free(response_buffer);
        return err_code;
    } else if (header.opcode == OP_ACK) {
        display_success("Access removed successfully!");
        free(response_buffer);
        return ERR_OK;
    }
    
    free(response_buffer);
    return ERR_INTERNAL_ERROR;
}

int handle_addowner_command(ClientState *state, const ParsedCommand *cmd) {
    if (!state || !cmd) {
        return ERR_INVALID_REQUEST;
    }

    if (state->nm_socket >= 0) {
        close(state->nm_socket);
    }
    if (client_connect_to_nm(state) != ERR_OK) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to reconnect to Name Server");
        return ERR_SERVER_UNREACHABLE;
    }

    char payload_buffer[sizeof(FileOpPayload) + MAX_USERNAME_LENGTH];
    memset(payload_buffer, 0, sizeof(payload_buffer));

    FileOpPayload *payload = (FileOpPayload *)payload_buffer;
    SAFE_STRNCPY(payload->username, state->username, sizeof(payload->username));
    SAFE_STRNCPY(payload->filename, cmd->filename, sizeof(payload->filename));

    char *target_ptr = payload_buffer + sizeof(FileOpPayload);
    SAFE_STRNCPY(target_ptr, cmd->target_user, MAX_USERNAME_LENGTH);

    int result = protocol_send_message(state->nm_socket, OP_ADDOWNER,
                                      payload_buffer, sizeof(FileOpPayload) + strlen(target_ptr) + 1);
    if (result != ERR_OK) {
        display_error(result, "Failed to send ADDOWNER request");
        return result;
    }

    char *response_buffer = alloc_message_buffer();
    if (!response_buffer) {
        return ERR_INTERNAL_ERROR;
    }

    MessageHeader header;
    result = protocol_recv_message(state->nm_socket, &header, response_buffer, MAX_MESSAGE_SIZE);

    if (result != ERR_OK) {
        display_error(result, "Failed to receive ADDOWNER response");
        free(response_buffer);
        return result;
    }

    if (header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)response_buffer;
        int err_code = error->error_code;
        display_error(error->error_code, error->message);
        free(response_buffer);
        return err_code;
    } else if (header.opcode == OP_ACK) {
        display_success("Ownership granted successfully!");
        free(response_buffer);
        return ERR_OK;
    }

    free(response_buffer);
    return ERR_INTERNAL_ERROR;
}

int handle_remowner_command(ClientState *state, const ParsedCommand *cmd) {
    if (!state || !cmd) {
        return ERR_INVALID_REQUEST;
    }

    if (state->nm_socket >= 0) {
        close(state->nm_socket);
    }
    if (client_connect_to_nm(state) != ERR_OK) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to reconnect to Name Server");
        return ERR_SERVER_UNREACHABLE;
    }

    char payload_buffer[sizeof(FileOpPayload) + MAX_USERNAME_LENGTH];
    memset(payload_buffer, 0, sizeof(payload_buffer));

    FileOpPayload *payload = (FileOpPayload *)payload_buffer;
    SAFE_STRNCPY(payload->username, state->username, sizeof(payload->username));
    SAFE_STRNCPY(payload->filename, cmd->filename, sizeof(payload->filename));

    char *target_ptr = payload_buffer + sizeof(FileOpPayload);
    SAFE_STRNCPY(target_ptr, cmd->target_user, MAX_USERNAME_LENGTH);

    int result = protocol_send_message(state->nm_socket, OP_REMOWNER,
                                      payload_buffer, sizeof(FileOpPayload) + strlen(target_ptr) + 1);
    if (result != ERR_OK) {
        display_error(result, "Failed to send REMOWNER request");
        return result;
    }

    char *response_buffer = alloc_message_buffer();
    if (!response_buffer) {
        return ERR_INTERNAL_ERROR;
    }

    MessageHeader header;
    result = protocol_recv_message(state->nm_socket, &header, response_buffer, MAX_MESSAGE_SIZE);

    if (result != ERR_OK) {
        display_error(result, "Failed to receive REMOWNER response");
        free(response_buffer);
        return result;
    }

    if (header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)response_buffer;
        int err_code = error->error_code;
        display_error(error->error_code, error->message);
        free(response_buffer);
        return err_code;
    } else if (header.opcode == OP_ACK) {
        display_success("Ownership revoked successfully!");
        free(response_buffer);
        return ERR_OK;
    }

    free(response_buffer);
    return ERR_INTERNAL_ERROR;
}

/**
 * Handle EXEC command - execute file as shell script
 */
int handle_exec_command(ClientState *state, const ParsedCommand *cmd) {
    if (!state || !cmd) {
        return ERR_INVALID_REQUEST;
    }
    
    // Reconnect to Name Server (NS closes connection after each request)
    if (state->nm_socket >= 0) {
        close(state->nm_socket);
    }
    if (client_connect_to_nm(state) != ERR_OK) {
        display_error(ERR_SERVER_UNREACHABLE, "Failed to reconnect to Name Server");
        return ERR_SERVER_UNREACHABLE;
    }
    
    // Build request payload
    FileOpPayload payload;
    memset(&payload, 0, sizeof(payload));
    SAFE_STRNCPY(payload.username, state->username, sizeof(payload.username));
    SAFE_STRNCPY(payload.filename, cmd->filename, sizeof(payload.filename));
    
    // Send request to Name Server
    int result = protocol_send_message(state->nm_socket, OP_EXEC, &payload, sizeof(payload));
    if (result != ERR_OK) {
        display_error(result, "Failed to send EXEC request");
        return result;
    }
    
    // Allocate response buffer
    char *response_buffer = alloc_message_buffer();
    if (!response_buffer) {
        return ERR_INTERNAL_ERROR;
    }
    
    // Receive and display output
    MessageHeader header;
    result = protocol_recv_message(state->nm_socket, &header, response_buffer, MAX_MESSAGE_SIZE);
    
    if (result != ERR_OK) {
        display_error(result, "Failed to receive EXEC response");
        free(response_buffer);
        return result;
    }
    
    // Handle response
    if (header.opcode == OP_ERROR) {
        ErrorResponse *error = (ErrorResponse *)response_buffer;
        int err_code = error->error_code;
        display_error(error->error_code, error->message);
        free(response_buffer);
        return err_code;
    } else if (header.opcode == OP_ACK) {
        response_buffer[header.payload_len] = '\0';
        printf("\nExecution output:\n%s\n", response_buffer);
        free(response_buffer);
        return ERR_OK;
    }
    
    free(response_buffer);
    return ERR_INTERNAL_ERROR;
}

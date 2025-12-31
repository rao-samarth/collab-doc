#include "../../include/basic.h"
#include "../../include/protocol.h"
#include "../../include/error.h"
#include "../../include/logger.h"
#include "../../include/access.h"
#include "../../include/name_server.h"

// External function declarations
extern AccessManager *access_manager;

// Internal function declarations
static char *fetch_file_from_ss(const char *filename, const char *server_ip, int server_port);
static int execute_commands_and_send(int client_fd, const char *commands);
static int send_exec_output(int client_fd, const char *output, size_t output_len);
static int send_exec_error(int client_fd, const char *error_msg);

int ns_exec_handle(int client_fd, const char *username, const char *filename) {
    if (!username || !filename) {
        return send_exec_error(client_fd, "Invalid username or filename");
    }
    
    logger_log(LOG_INFO, "EXEC request: user=%s, file=%s", username, filename);
    
    // Check read access (EXEC requires read permission)
    if (!access_has_read_permission(access_manager, username, filename)) {
        logger_log(LOG_WARN, "EXEC access denied for user %s on file %s", username, filename);
        return send_exec_error(client_fd, "Access denied: insufficient permissions");
    }
    
    // Find storage server hosting the file
    StorageServer *server = lookup_best_server_for_file(filename);
    if (!server) {
        logger_log(LOG_WARN, "EXEC failed: file %s not found", filename);
        return send_exec_error(client_fd, "File not found");
    }
    
    // Fetch file content from storage server
    char *file_content = fetch_file_from_ss(filename, server->ip, server->nm_port);
    if (!file_content) {
        logger_log(LOG_ERROR, "Failed to fetch file %s from storage server %s:%d", 
                  filename, server->ip, server->client_port);
        return send_exec_error(client_fd, "Failed to retrieve file content");
    }
    
    logger_log(LOG_INFO, "Executing file %s content for user %s", filename, username);
    
    // Execute the commands and send output back to client
    int result = execute_commands_and_send(client_fd, file_content);
    
    free(file_content);
    return result;
}

static char *fetch_file_from_ss(const char *filename, const char *server_ip, int server_port) {
    int ss_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (ss_socket < 0) {
        logger_log(LOG_ERROR, "Failed to create socket for SS connection");
        return NULL;
    }
    
    // Connect to storage server
    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(server_port);
    
    if (inet_pton(AF_INET, server_ip, &server_addr.sin_addr) <= 0) {
        logger_log(LOG_ERROR, "Invalid SS IP address: %s", server_ip);
        close(ss_socket);
        return NULL;
    }
    
    if (connect(ss_socket, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        logger_log(LOG_ERROR, "Failed to connect to storage server %s:%d", server_ip, server_port);
        close(ss_socket);
        return NULL;
    }
    
    // Send READ request to storage server
    FileOpPayload read_request = {0};
    strncpy(read_request.username, "nameserver", sizeof(read_request.username) - 1);
    read_request.username[sizeof(read_request.username) - 1] = '\0';
    strncpy(read_request.filename, filename, sizeof(read_request.filename) - 1);
    read_request.filename[sizeof(read_request.filename) - 1] = '\0';
    read_request.flags = 0;
    
    if (protocol_send_message(ss_socket, OP_READ, &read_request, sizeof(read_request)) != ERR_OK) {
        logger_log(LOG_ERROR, "Failed to send read request to storage server");
        close(ss_socket);
        return NULL;
    }
    
    // Receive response
    MessageHeader header;
    char *response_buffer = malloc(MAX_MESSAGE_SIZE);
    if (!response_buffer) {
        logger_log(LOG_ERROR, "Failed to allocate EXEC response buffer");
        close(ss_socket);
        return NULL;
    }

    int recv_result = protocol_recv_message(ss_socket, &header, response_buffer, MAX_MESSAGE_SIZE);
    close(ss_socket);

    if (recv_result != ERR_OK) {
        logger_log(LOG_ERROR, "Failed to receive response from storage server (err=%d)", recv_result);
        free(response_buffer);
        return NULL;
    }

    if (header.opcode == OP_ERROR) {
        logger_log(LOG_ERROR, "Storage server returned error for file %s", filename);
        free(response_buffer);
        return NULL;
    }

    if (header.payload_len == 0) {
        char *empty = calloc(1, 1);
        free(response_buffer);
        return empty;
    }

    char *content = malloc(header.payload_len + 1);
    if (!content) {
        logger_log(LOG_ERROR, "Failed to allocate %u bytes for EXEC payload", header.payload_len);
        free(response_buffer);
        return NULL;
    }

    memcpy(content, response_buffer, header.payload_len);
    content[header.payload_len] = '\0';
    free(response_buffer);
    return content;
}

static int execute_commands_and_send(int client_fd, const char *commands) {
    if (!commands || strlen(commands) == 0) {
        return send_exec_output(client_fd, "", 0);
    }
    
    // Security warning: This executes arbitrary commands!
    logger_log(LOG_WARN, "SECURITY: Executing arbitrary commands from file content");
    
    // Create a pipe for capturing output
    int pipefd[2];
    if (pipe(pipefd) == -1) {
        logger_log(LOG_ERROR, "Failed to create pipe for command execution");
        return send_exec_error(client_fd, "Internal error: pipe creation failed");
    }
    
    pid_t pid = fork();
    if (pid == -1) {
        logger_log(LOG_ERROR, "Failed to fork for command execution");
        close(pipefd[0]);
        close(pipefd[1]);
        return send_exec_error(client_fd, "Internal error: fork failed");
    }
    
    if (pid == 0) {
        // Child process
        close(pipefd[0]); // Close read end
        
        // Redirect stdout and stderr to pipe
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);
        
        // Execute commands using shell
        // For security, we could restrict to a limited shell or sandbox
        execl("/bin/sh", "sh", "-c", commands, NULL);
        
        // If execl fails
        exit(127);
    } else {
        // Parent process
        close(pipefd[1]); // Close write end
        
        // Read output from child
        char output_buffer[8192];
        ssize_t output_len = 0;
        ssize_t bytes_read;
        
        while ((bytes_read = read(pipefd[0], output_buffer + output_len, 
                                sizeof(output_buffer) - output_len - 1)) > 0) {
            output_len += bytes_read;
            if (output_len >= sizeof(output_buffer) - 1) {
                break; // Buffer full
            }
        }
        
        close(pipefd[0]);
        
        // Wait for child to complete
        int status;
        waitpid(pid, &status, 0);
        
        output_buffer[output_len] = '\0';
        
        logger_log(LOG_INFO, "Command execution completed, output size: %zd bytes", output_len);
        
        // Send output back to client
        return send_exec_output(client_fd, output_buffer, output_len);
    }
}

static int send_exec_output(int client_fd, const char *output, size_t output_len) {
    // Send the output as response payload
    return protocol_send_message(client_fd, OP_ACK, output, output_len);
}

static int send_exec_error(int client_fd, const char *error_msg) {
    ErrorResponse error_response;
    error_response.error_code = ERR_EXEC_FAILED;
    strncpy(error_response.message, error_msg ? error_msg : "Execution failed", 
            sizeof(error_response.message) - 1);
    error_response.message[sizeof(error_response.message) - 1] = '\0';
    
    return protocol_send_message(client_fd, OP_ERROR, &error_response, sizeof(error_response));
}

// handles message exchange between Storage Server and Name Server/clients

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <errno.h>
#include "ss_logger.h"
#include "ss_operations.h"

#define BUFFER_SIZE 4096
#define MAX_PENDING_CONNECTIONS 10
#define MAX_PATH_LENGTH 256

// Structure to pass data to client handler thread
typedef struct {
    int client_socket;
    char client_ip[INET_ADDRSTRLEN];
    int client_port;
    int operation_type;  // Type of operation the client will perform
    char filename[MAX_PATH_LENGTH];  // File name to operate on
} ClientThreadData;

// Function to handle individual client connection in a separate thread
void* handle_client_thread(void* arg) {
    ClientThreadData* client_data = (ClientThreadData*)arg;
    char buffer[BUFFER_SIZE];
    ssize_t bytes_received;
    int result = 0;
    
    ss_log_info("Client handler thread started for %s:%d (operation type: %d, file: %s)", 
                client_data->client_ip, client_data->client_port, 
                client_data->operation_type, client_data->filename);
    
    // Perform operation based on operation_type
    // The storage server carries out the operation, not the client
    switch (client_data->operation_type) {
        case 0:  // READ operation
            ss_log_info("Performing READ operation for client %s:%d on file: %s", 
                       client_data->client_ip, client_data->client_port, client_data->filename);
            // Execute READ operation - connection maintained until completion
            result = ss_handle_read_operation(client_data->client_socket, client_data->filename);
            break;
            
        case 1:  // CREATE operation
            ss_log_info("Performing CREATE operation for client %s:%d on file: %s", 
                       client_data->client_ip, client_data->client_port, client_data->filename);
            // Execute CREATE operation - connection maintained until completion
            result = ss_handle_create_operation(client_data->client_socket, client_data->filename);
            break;
            
        case 2:  // WRITE operation
            ss_log_info("Performing WRITE operation for client %s:%d on file: %s", 
                       client_data->client_ip, client_data->client_port, client_data->filename);
            // TODO: Implement WRITE operation handler
            // result = ss_handle_write_operation(client_data->client_socket, client_data->filename);
            ss_log_warning("WRITE operation not yet implemented");
            break;
            
        case 3:  // UNDO operation
            ss_log_info("Performing UNDO operation for client %s:%d on file: %s", 
                       client_data->client_ip, client_data->client_port, client_data->filename);
            // TODO: Implement UNDO operation handler
            // result = ss_handle_undo_operation(client_data->client_socket, client_data->filename);
            ss_log_warning("UNDO operation not yet implemented");
            break;
            
        case 4:  // DELETE operation
            ss_log_info("Performing DELETE operation for client %s:%d on file: %s", 
                       client_data->client_ip, client_data->client_port, client_data->filename);
            // TODO: Implement DELETE operation handler
            // result = ss_handle_delete_operation(client_data->client_socket, client_data->filename);
            ss_log_warning("DELETE operation not yet implemented");
            break;
            
        case 5:  // STREAM operation
            ss_log_info("Performing STREAM operation for client %s:%d on file: %s", 
                       client_data->client_ip, client_data->client_port, client_data->filename);
            // TODO: Implement STREAM operation handler
            // result = ss_handle_stream_operation(client_data->client_socket, client_data->filename);
            ss_log_warning("STREAM operation not yet implemented");
            break;
            
        default:
            ss_log_warning("Unknown operation type %d for client %s:%d", 
                          client_data->operation_type,
                          client_data->client_ip, client_data->client_port);
            
            // Send error to client
            const char* error_msg = "ERROR: Unknown operation type";
            send(client_data->client_socket, error_msg, strlen(error_msg), 0);
            result = -1;
            break;
    }
    
    // Log operation result
    if (result == 0) {
        ss_log_info("Operation type %d completed successfully for client %s:%d",
                   client_data->operation_type,
                   client_data->client_ip, client_data->client_port);
    } else {
        char error_msg[256];
        snprintf(error_msg, sizeof(error_msg), 
                "Operation type %d failed for client %s:%d",
                client_data->operation_type,
                client_data->client_ip, client_data->client_port);
        ss_log_error("Operation execution", error_msg);
    }
    
    // Cleanup
    ss_log_disconnection(client_data->client_ip, client_data->client_port, 
                        "Operation completed - closing connection");
    close(client_data->client_socket);
    free(client_data);
    
    pthread_exit(NULL);
}

// Function to create a dedicated connection for a specific client
// Parameters:
//   - client_ip: IP address of the client
//   - client_port: Port number the client will connect to (SS will listen on this)
//   - operation_type: Type of operation to be performed
//   - filename: Name of the file to operate on
// Returns: 0 on success, -1 on failure
int ss_create_client_connection(const char* client_ip, int client_port, 
                                int operation_type, const char* filename) {
    int server_socket, client_socket;
    struct sockaddr_in server_addr, client_addr;
    socklen_t client_addr_len = sizeof(client_addr);
    pthread_t thread_id;
    pthread_attr_t attr;
    
    ss_log_info("Creating dedicated connection for client %s on port %d (operation: %d, file: %s)", 
                client_ip, client_port, operation_type, filename);
    
    // Create socket
    server_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (server_socket < 0) {
        ss_log_error("Client connection setup", "Failed to create socket");
        return -1;
    }
    
    // Set socket options to reuse address
    int opt = 1;
    if (setsockopt(server_socket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        ss_log_warning("Failed to set SO_REUSEADDR option");
    }
    
    // Setup server address structure
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(client_port);
    
    // Bind socket to port
    if (bind(server_socket, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        ss_log_error("Client connection setup", 
                    "Failed to bind socket to port");
        close(server_socket);
        return -1;
    }
    
    // Listen for connections
    if (listen(server_socket, MAX_PENDING_CONNECTIONS) < 0) {
        ss_log_error("Client connection setup", "Failed to listen on socket");
        close(server_socket);
        return -1;
    }
    
    ss_log_info("Listening for client connection on port %d", client_port);
    
    // Accept the client connection
    client_socket = accept(server_socket, (struct sockaddr*)&client_addr, &client_addr_len);
    if (client_socket < 0) {
        ss_log_error("Client connection", "Failed to accept connection");
        close(server_socket);
        return -1;
    }
    
    // Get client information
    char connected_client_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &client_addr.sin_addr, connected_client_ip, INET_ADDRSTRLEN);
    int connected_client_port = ntohs(client_addr.sin_port);
    
    ss_log_connection(connected_client_ip, connected_client_port, "Client");
    
    // Close the server socket as we only need one connection
    close(server_socket);
    
    // Prepare thread data
    ClientThreadData* thread_data = (ClientThreadData*)malloc(sizeof(ClientThreadData));
    if (thread_data == NULL) {
        ss_log_error("Client connection", "Failed to allocate memory for thread data");
        close(client_socket);
        return -1;
    }
    
    thread_data->client_socket = client_socket;
    strncpy(thread_data->client_ip, connected_client_ip, INET_ADDRSTRLEN);
    thread_data->client_port = connected_client_port;
    thread_data->operation_type = operation_type;
    strncpy(thread_data->filename, filename, MAX_PATH_LENGTH);
    thread_data->filename[MAX_PATH_LENGTH - 1] = '\0';  // Ensure null termination
    
    // Initialize thread attributes for detached thread
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    
    // Create thread to handle client
    if (pthread_create(&thread_id, &attr, handle_client_thread, (void*)thread_data) != 0) {
        ss_log_error("Client connection", "Failed to create thread");
        pthread_attr_destroy(&attr);
        close(client_socket);
        free(thread_data);
        return -1;
    }
    
    pthread_attr_destroy(&attr);
    
    ss_log_info("Client handler thread created successfully (Thread ID: %lu)", 
                (unsigned long)thread_id);
    
    return 0;
}

// Function to start a server that listens for multiple client connections
// This creates a persistent listener that can handle multiple clients concurrently
// Parameters:
//   - port: Port to listen on
//   - operation_type: Default operation type for connections (can be overridden per client)
// Returns: 0 on success, -1 on failure
int ss_start_client_listener(int port, int operation_type) {
    int server_socket, client_socket;
    struct sockaddr_in server_addr, client_addr;
    socklen_t client_addr_len = sizeof(client_addr);
    pthread_t thread_id;
    pthread_attr_t attr;
    
    ss_log_info("Starting client listener on port %d", port);
    
    // Create socket
    server_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (server_socket < 0) {
        ss_log_error("Client listener", "Failed to create socket");
        return -1;
    }
    
    // Set socket options
    int opt = 1;
    if (setsockopt(server_socket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        ss_log_warning("Failed to set SO_REUSEADDR option");
    }
    
    // Setup server address
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(port);
    
    // Bind
    if (bind(server_socket, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        ss_log_error("Client listener", "Failed to bind socket");
        close(server_socket);
        return -1;
    }
    
    // Listen
    if (listen(server_socket, MAX_PENDING_CONNECTIONS) < 0) {
        ss_log_error("Client listener", "Failed to listen on socket");
        close(server_socket);
        return -1;
    }
    
    ss_log_info("Client listener ready on port %d", port);
    
    // Initialize thread attributes
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    
    // Accept loop - continuously accept new clients
    while (1) {
        client_socket = accept(server_socket, (struct sockaddr*)&client_addr, &client_addr_len);
        if (client_socket < 0) {
            ss_log_error("Client listener", "Failed to accept connection");
            continue;
        }
        
        // Get client information
        char client_ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &client_addr.sin_addr, client_ip, INET_ADDRSTRLEN);
        int client_port = ntohs(client_addr.sin_port);
        
        ss_log_connection(client_ip, client_port, "Client");
        
        // Prepare thread data
        ClientThreadData* thread_data = (ClientThreadData*)malloc(sizeof(ClientThreadData));
        if (thread_data == NULL) {
            ss_log_error("Client listener", "Failed to allocate memory");
            close(client_socket);
            continue;
        }
        
        thread_data->client_socket = client_socket;
        strncpy(thread_data->client_ip, client_ip, INET_ADDRSTRLEN);
        thread_data->client_port = client_port;
        thread_data->operation_type = operation_type;
        strncpy(thread_data->filename, "", MAX_PATH_LENGTH);  // Empty filename for listener mode
        
        // Create thread
        if (pthread_create(&thread_id, &attr, handle_client_thread, (void*)thread_data) != 0) {
            ss_log_error("Client listener", "Failed to create thread");
            close(client_socket);
            free(thread_data);
            continue;
        }
        
        ss_log_info("New client thread created (Thread ID: %lu)", (unsigned long)thread_id);
    }
    
    pthread_attr_destroy(&attr);
    close(server_socket);
    
    return 0;
}

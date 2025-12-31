#ifndef SS_COMM_H
#define SS_COMM_H

// Function to create a dedicated connection for a specific client
// This function creates a temporary server socket, waits for ONE client to connect,
// then handles that client in a separate thread
// Parameters:
//   - client_ip: IP address of the expected client (for logging purposes)
//   - client_port: Port number on which to listen for the client connection
//   - operation_type: Type of operation to be performed
//   - filename: Name of the file to operate on
// Returns: 0 on success, -1 on failure
int ss_create_client_connection(const char* client_ip, int client_port, 
                                int operation_type, const char* filename);

// Function to start a persistent server that listens for multiple client connections
// This creates a long-running listener that can handle many clients concurrently
// Each client connection is handled in a separate detached thread
// Parameters:
//   - port: Port to listen on
//   - operation_type: Default operation type for connections
// Returns: 0 on success, -1 on failure (note: this function blocks indefinitely)
int ss_start_client_listener(int port, int operation_type);

#endif // SS_COMM_H

#ifndef SS_OPERATIONS_H
#define SS_OPERATIONS_H

// Operation type constants
#define OP_READ         0
#define OP_CREATE       1
#define OP_WRITE        2
#define OP_UNDO         3
#define OP_DELETE       4
#define OP_STREAM       5

// Function prototypes for storage server operations
// These functions will be implemented to handle different client operations

// READ operation - Storage server reads file and sends to client
// Parameters:
//   - client_socket: Socket connected to the client
//   - filename: Name of the file to read
// Returns: 0 on success, -1 on failure
int ss_handle_read_operation(int client_socket, const char* filename);

// CREATE operation - Storage server creates new file
// Parameters:
//   - client_socket: Socket connected to the client
//   - filename: Name of the file to create
// Returns: 0 on success, -1 on failure
int ss_handle_create_operation(int client_socket, const char* filename);

// WRITE operation - Storage server receives data and writes to file
// Parameters:
//   - client_socket: Socket connected to the client
//   - filename: Name of the file to write to
// Returns: 0 on success, -1 on failure
int ss_handle_write_operation(int client_socket, const char* filename);

// UNDO operation - Storage server undoes last operation
// Parameters:
//   - client_socket: Socket connected to the client
//   - filename: Name of the file involved in undo operation
// Returns: 0 on success, -1 on failure
int ss_handle_undo_operation(int client_socket, const char* filename);

// DELETE operation - Storage server deletes file
// Parameters:
//   - client_socket: Socket connected to the client
//   - filename: Name of the file to delete
// Returns: 0 on success, -1 on failure
int ss_handle_delete_operation(int client_socket, const char* filename);

// STREAM operation - Storage server streams data to client
// Parameters:
//   - client_socket: Socket connected to the client
//   - filename: Name of the file to stream
// Returns: 0 on success, -1 on failure
int ss_handle_stream_operation(int client_socket, const char* filename);

#endif // SS_OPERATIONS_H

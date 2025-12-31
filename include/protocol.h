#ifndef PROTOCOL_H
#define PROTOCOL_H

#include "basic.h"

// Communication protocol definitions
// Message structures, opcodes, and packet formats

// Operation codes for Name Server communication
typedef enum {
    OP_REGISTER_SS = 1,     // Storage Server registration
    OP_REGISTER_CLIENT,     // Client registration
    OP_VIEW,               // View file list
    OP_READ,               // Read file request
    OP_CREATE,             // Create file
    OP_WRITE,              // Write to file
    OP_DELETE,             // Delete file
    OP_UNDO,               // Undo operation
    OP_INFO,               // Get file info
    OP_STREAM,             // Stream file content
    OP_LIST,               // List files
    OP_ADDACCESS_R,        // Add read access
    OP_ADDACCESS_W,        // Add write access
    OP_REMACCESS,          // Remove access
    OP_ADDOWNER,           // Grant ownership
    OP_REMOWNER,           // Revoke ownership
    OP_EXEC,               // Execute file
    OP_FILE_STAT,          // Request file size/stat from Storage Server
    OP_FILE_STAT_DELTA,    // Storage Server sends stat deltas to Name Server
    
    // Response codes
    OP_ACK = 100,          // Acknowledgment
    OP_SS_INFO,            // Storage Server info response
    OP_FILE_LIST,          // File list response
    OP_FILE_INFO,          // File info response
    OP_ERROR               // Error response
} OpCode;

// Message header for all communications
typedef struct {
    uint16_t opcode;        // Operation code
    uint32_t payload_len;   // Length of following payload
    uint32_t sequence_id;   // Message sequence ID for tracking
} __attribute__((packed)) MessageHeader;

// Storage Server registration payload
typedef struct {
    char ip[64];           // IP address of storage server
    int nm_port;           // Port for Name Server communication
    int client_port;       // Port for client communication
    uint32_t file_count;   // Number of files this SS hosts
    // Followed by file_count null-terminated filename strings
} __attribute__((packed)) SSRegistrationPayload;

// Storage Server registration message (teammate's format)
typedef struct {
    char ip_address[INET_ADDRSTRLEN];
    int nm_port;
    int client_port;
    int file_count;
    char files[MAX_FILES][MAX_PATH_LENGTH];
    long file_sizes[MAX_FILES];  // File sizes in bytes
} RegistrationMessage;

// Client registration payload
typedef struct {
    char username[64];     // Username
    char ip[64];          // Client IP
    int port;             // Client port (optional)
} __attribute__((packed)) ClientRegistrationPayload;

// File operation payload
typedef struct {
    char username[64];     // Requesting user
    char filename[256];    // Target filename
    uint32_t flags;       // Operation flags
} __attribute__((packed)) FileOpPayload;

// Storage Server info response
typedef struct {
    char ip[64];          // SS IP address
    int client_port;      // Port for client to connect to
    char server_id[64];   // Server identifier
} __attribute__((packed)) SSInfoResponse;

// File stat response payload
typedef struct {
    uint64_t size_bytes;   // Size of the file in bytes
    uint64_t word_count;   // Total words in the file
    uint64_t char_count;   // Total characters in the file
} __attribute__((packed)) FileStatResponse;

typedef struct {
    char filename[MAX_FILENAME_LENGTH];
    int64_t size_delta;     // +/- change in bytes
    int64_t word_delta;     // +/- change in words
    int64_t char_delta;     // +/- change in characters
} __attribute__((packed)) FileStatDeltaPayload;

// Error response payload
typedef struct {
    int error_code;       // Error code from error.h
    char message[256];    // Error message
} __attribute__((packed)) ErrorResponse;

// Protocol constants
// Maximum sizes
#define MAX_MESSAGE_SIZE (5 * 1024 * 1024)  // 5MB - enough for large registration messages
#define PROTOCOL_VERSION 1
#define DEFAULT_NM_PORT 8080

// Message parsing and construction functions
int protocol_parse_header(const char *buffer, MessageHeader *header);
int protocol_build_header(char *buffer, uint16_t opcode, uint32_t payload_len, uint32_t seq_id);
int protocol_send_message(int fd, uint16_t opcode, const void *payload, uint32_t payload_len);
int protocol_recv_message(int fd, MessageHeader *header, char *payload, uint32_t max_payload_len);

#endif // PROTOCOL_H
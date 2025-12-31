#ifndef ERROR_H
#define ERROR_H

// Universal error codes for the distributed file system

// Success codes
#define ERR_OK 0

// General error codes
#define ERR_INVALID_REQUEST 1
#define ERR_INTERNAL_ERROR 2
#define ERR_MEMORY_ERROR 3
#define ERR_NETWORK_ERROR 4
#define ERR_TIMEOUT 5

// File system errors
#define ERR_FILE_NOT_FOUND 10
#define ERR_FILE_EXISTS 11
#define ERR_FILE_LOCKED 12
#define ERR_FILE_TOO_LARGE 13
#define ERR_INVALID_FILENAME 14

// Access control errors
#define ERR_ACCESS_DENIED 20
#define ERR_INVALID_USER 21
#define ERR_PERMISSION_DENIED 22

// Storage server errors
#define ERR_SERVER_UNREACHABLE 30
#define ERR_SERVER_FULL 31
#define ERR_SERVER_NOT_FOUND 32
#define ERR_SERVER_UNAVAILABLE 33

// Lock errors
#define ERR_LOCK_FAILED 40
#define ERR_LOCK_TIMEOUT 41
#define ERR_ALREADY_LOCKED 42
#define ERR_NOT_LOCKED 43

// Protocol errors
#define ERR_INVALID_OPCODE 50
#define ERR_INVALID_PAYLOAD 51
#define ERR_MESSAGE_TOO_LARGE 52
#define ERR_PROTOCOL_VERSION 53

// Execution errors
#define ERR_EXEC_FAILED 60
#define ERR_EXEC_TIMEOUT 61
#define ERR_EXEC_PERMISSION 62

// Function to get human-readable error string
const char *error_string(int error_code);

// Function to check if error code is fatal
int error_is_fatal(int error_code);

#endif // ERROR_H
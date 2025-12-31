#include "../../include/basic.h"
#include "../../include/error.h"

// Maps error codes to human-readable messages and error handling functions

const char *error_string(int error_code) {
    switch (error_code) {
        case ERR_OK:
            return "Success";
            
        // General errors
        case ERR_INVALID_REQUEST:
            return "Invalid request";
        case ERR_INTERNAL_ERROR:
            return "Internal error";
        case ERR_MEMORY_ERROR:
            return "Memory allocation error";
        case ERR_NETWORK_ERROR:
            return "Network error";
        case ERR_TIMEOUT:
            return "Operation timeout";
            
        // File system errors
        case ERR_FILE_NOT_FOUND:
            return "File not found";
        case ERR_FILE_EXISTS:
            return "File already exists";
        case ERR_FILE_LOCKED:
            return "File is locked";
        case ERR_FILE_TOO_LARGE:
            return "File too large";
        case ERR_INVALID_FILENAME:
            return "Invalid filename";
            
        // Access control errors
        case ERR_ACCESS_DENIED:
            return "Access denied";
        case ERR_INVALID_USER:
            return "Invalid user";
        case ERR_PERMISSION_DENIED:
            return "Permission denied";
            
        // Storage server errors
        case ERR_SERVER_UNREACHABLE:
            return "Storage server unreachable";
        case ERR_SERVER_FULL:
            return "Storage server full";
        case ERR_SERVER_NOT_FOUND:
            return "Storage server not found";
        case ERR_SERVER_UNAVAILABLE:
            return "Storage server unavailable";
            
        // Lock errors
        case ERR_LOCK_FAILED:
            return "Lock operation failed";
        case ERR_LOCK_TIMEOUT:
            return "Lock timeout";
        case ERR_ALREADY_LOCKED:
            return "Resource already locked";
        case ERR_NOT_LOCKED:
            return "Resource not locked";
            
        // Protocol errors
        case ERR_INVALID_OPCODE:
            return "Invalid operation code";
        case ERR_INVALID_PAYLOAD:
            return "Invalid message payload";
        case ERR_MESSAGE_TOO_LARGE:
            return "Message too large";
        case ERR_PROTOCOL_VERSION:
            return "Unsupported protocol version";
            
        // Execution errors
        case ERR_EXEC_FAILED:
            return "Execution failed";
        case ERR_EXEC_TIMEOUT:
            return "Execution timeout";
        case ERR_EXEC_PERMISSION:
            return "Execution permission denied";
            
        default:
            return "Unknown error";
    }
}

int error_is_fatal(int error_code) {
    switch (error_code) {
        // Non-fatal errors that can be retried or handled gracefully
        case ERR_OK:
        case ERR_FILE_NOT_FOUND:
        case ERR_FILE_EXISTS:
        case ERR_FILE_LOCKED:
        case ERR_ACCESS_DENIED:
        case ERR_INVALID_USER:
        case ERR_PERMISSION_DENIED:
        case ERR_SERVER_UNREACHABLE:
        case ERR_SERVER_FULL:
        case ERR_SERVER_NOT_FOUND:
        case ERR_LOCK_FAILED:
        case ERR_LOCK_TIMEOUT:
        case ERR_ALREADY_LOCKED:
        case ERR_NOT_LOCKED:
        case ERR_INVALID_OPCODE:
        case ERR_INVALID_PAYLOAD:
        case ERR_EXEC_FAILED:
        case ERR_EXEC_TIMEOUT:
        case ERR_EXEC_PERMISSION:
            return 0; // Not fatal
            
        // Fatal errors that indicate serious problems
        case ERR_MEMORY_ERROR:
        case ERR_INTERNAL_ERROR:
            return 1; // Fatal
            
        // Network and protocol errors can be either depending on context
        case ERR_NETWORK_ERROR:
        case ERR_TIMEOUT:
        case ERR_MESSAGE_TOO_LARGE:
        case ERR_PROTOCOL_VERSION:
        default:
            return 0; // Assume not fatal by default
    }
}

#include "../../include/basic.h"
#include "../../include/protocol.h"
#include "../../include/error.h"
#include "../../include/logger.h"
#include "../../include/name_server.h"
#include "../../include/ns_ss_interface.h"

/**
 * Implementation of NS-SS interface functions
 * These are stub implementations that your teammate can test against
 * while implementing the actual storage server functionality.
 */

/**
 * Helper function to connect to a storage server
 */
static int connect_to_storage_server(StorageServer *server) {
    if (!server) {
        logger_log(LOG_ERROR, "NULL server pointer");
        return -1;
    }

    int ss_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (ss_socket < 0) {
        logger_log(LOG_ERROR, "Failed to create socket for SS communication: %s", 
                  strerror(errno));
        return -1;
    }

    struct sockaddr_in ss_addr;
    memset(&ss_addr, 0, sizeof(ss_addr));
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(server->nm_port);

    if (inet_pton(AF_INET, server->ip, &ss_addr.sin_addr) <= 0) {
        close(ss_socket);
        logger_log(LOG_ERROR, "Invalid storage server IP: %s", server->ip);
        return -1;
    }

    if (connect(ss_socket, (struct sockaddr *)&ss_addr, sizeof(ss_addr)) < 0) {
        close(ss_socket);
        logger_log(LOG_ERROR, "Failed to connect to SS %s:%d: %s",
                  server->ip, server->nm_port, strerror(errno));
        return -1;
    }

    return ss_socket;
}

int ns_request_ss_create(StorageServer *server, const char *filename, const char *username) {
    if (!server || !filename || !username) {
        logger_log(LOG_ERROR, "Invalid parameters for ss_create request");
        return -1;
    }

    logger_log(LOG_INFO, "NS requesting SS to create file: %s (user: %s, server: %s)",
              filename, username, server->id);

    // Connect to storage server
    int ss_socket = connect_to_storage_server(server);
    if (ss_socket < 0) {
        return -1;
    }

    // TODO: Your teammate will implement the SS side to handle this
    // For now, we send a CREATE operation request
    FileOpPayload payload;
    memset(&payload, 0, sizeof(payload));
    strncpy(payload.filename, filename, sizeof(payload.filename) - 1);
    strncpy(payload.username, username, sizeof(payload.username) - 1);
    payload.flags = 0;

    int result = protocol_send_message(ss_socket, OP_CREATE, 
                                      (char *)&payload, sizeof(payload));
    
    if (result < 0) {
        logger_log(LOG_ERROR, "Failed to send CREATE request to SS");
        close(ss_socket);
        return -1;
    }

    // Wait for response from SS
    MessageHeader response_header;
    char response_buffer[MAX_MESSAGE_SIZE];
    result = protocol_recv_message(ss_socket, &response_header, 
                                  response_buffer, sizeof(response_buffer));
    
    close(ss_socket);

    if (result < 0) {
        logger_log(LOG_ERROR, "Failed to receive CREATE response from SS");
        return -1;
    }

    if (response_header.opcode == OP_ERROR) {
        logger_log(LOG_WARN, "SS returned error for CREATE: %s", response_buffer);
        return -1;
    }

    logger_log(LOG_INFO, "File created successfully on SS: %s", filename);
    return 0;
}

int ns_request_ss_delete(StorageServer *server, const char *filename, const char *username) {
    if (!server || !filename || !username) {
        logger_log(LOG_ERROR, "Invalid parameters for ss_delete request");
        return -1;
    }

    logger_log(LOG_INFO, "NS requesting SS to delete file: %s (user: %s, server: %s)",
              filename, username, server->id);

    int ss_socket = connect_to_storage_server(server);
    if (ss_socket < 0) {
        return -1;
    }

    // TODO: Your teammate will implement the SS side to handle this
    FileOpPayload payload;
    memset(&payload, 0, sizeof(payload));
    strncpy(payload.filename, filename, sizeof(payload.filename) - 1);
    strncpy(payload.username, username, sizeof(payload.username) - 1);
    payload.flags = 0;

    int result = protocol_send_message(ss_socket, OP_DELETE, 
                                      (char *)&payload, sizeof(payload));
    
    if (result < 0) {
        logger_log(LOG_ERROR, "Failed to send DELETE request to SS");
        close(ss_socket);
        return -1;
    }

    MessageHeader response_header;
    char response_buffer[MAX_MESSAGE_SIZE];
    result = protocol_recv_message(ss_socket, &response_header,
                                  response_buffer, sizeof(response_buffer));
    
    close(ss_socket);

    if (result < 0) {
        logger_log(LOG_ERROR, "Failed to receive DELETE response from SS");
        return -1;
    }

    if (response_header.opcode == OP_ERROR) {
        logger_log(LOG_WARN, "SS returned error for DELETE: %s", response_buffer);
        return -1;
    }

    logger_log(LOG_INFO, "File deleted successfully on SS: %s", filename);
    return 0;
}

int ns_request_ss_copy(StorageServer *src_server, StorageServer *dest_server,
                       const char *filename, const char *username) {
    if (!src_server || !dest_server || !filename || !username) {
        logger_log(LOG_ERROR, "Invalid parameters for ss_copy request");
        return -1;
    }

    logger_log(LOG_INFO, "NS requesting SS copy: %s from %s to %s",
              filename, src_server->id, dest_server->id);

    // TODO: Your teammate will implement the actual copy mechanism
    // This might involve:
    // 1. Reading from source SS
    // 2. Writing to destination SS
    // Or having SS-to-SS direct communication

    logger_log(LOG_WARN, "SS copy not yet fully implemented - stub function");
    return -1; // Not implemented yet
}

int ns_request_ss_info(StorageServer *server, const char *filename,
                       char *info_buffer, size_t buffer_size) {
    if (!server || !filename || !info_buffer || buffer_size == 0) {
        logger_log(LOG_ERROR, "Invalid parameters for ss_info request");
        return -1;
    }

    logger_log(LOG_INFO, "NS requesting file info from SS: %s on %s",
              filename, server->id);

    int ss_socket = connect_to_storage_server(server);
    if (ss_socket < 0) {
        return -1;
    }

    // TODO: Your teammate will implement the SS side to handle this
    FileOpPayload payload;
    memset(&payload, 0, sizeof(payload));
    strncpy(payload.filename, filename, sizeof(payload.filename) - 1);
    payload.flags = 0;

    int result = protocol_send_message(ss_socket, OP_INFO,
                                      (char *)&payload, sizeof(payload));
    
    if (result < 0) {
        logger_log(LOG_ERROR, "Failed to send INFO request to SS");
        close(ss_socket);
        return -1;
    }

    MessageHeader response_header;
    result = protocol_recv_message(ss_socket, &response_header,
                                  info_buffer, buffer_size);
    
    close(ss_socket);

    if (result < 0) {
        logger_log(LOG_ERROR, "Failed to receive INFO response from SS");
        return -1;
    }

    if (response_header.opcode == OP_ERROR) {
        logger_log(LOG_WARN, "SS returned error for INFO: %s", info_buffer);
        return -1;
    }

    logger_log(LOG_INFO, "Received file info from SS: %s", filename);
    return 0;
}

int ns_notify_ss_file_registered(StorageServer *server, const char *filename) {
    if (!server || !filename) {
        logger_log(LOG_ERROR, "Invalid parameters for file registration notification");
        return -1;
    }

    logger_log(LOG_INFO, "Notifying SS about file registration: %s on %s",
              filename, server->id);

    // TODO: Your teammate might want to implement this if SS needs to
    // update its internal state when NS registers a file
    // For now, this is a no-op

    return 0;
}

int ns_notify_ss_file_unregistered(StorageServer *server, const char *filename) {
    if (!server || !filename) {
        logger_log(LOG_ERROR, "Invalid parameters for file unregistration notification");
        return -1;
    }

    logger_log(LOG_INFO, "Notifying SS about file unregistration: %s on %s",
              filename, server->id);

    // TODO: Your teammate might want to implement this if SS needs to
    // update its internal state when NS unregisters a file
    // For now, this is a no-op

    return 0;
}

#ifndef NS_SS_INTERFACE_H
#define NS_SS_INTERFACE_H

#include "basic.h"
#include "name_server.h"

/**
 * Interface functions for Name Server to communicate with Storage Server
 * These functions abstract the NS-SS communication protocol.
 * 
 * Your teammate should implement the actual storage server handlers
 * that respond to these requests.
 */

/**
 * Request storage server to create a new file
 * 
 * @param server Pointer to the StorageServer structure
 * @param filename Name of the file to create
 * @param username User requesting the operation
 * @return 0 on success, -1 on failure
 */
int ns_request_ss_create(StorageServer *server, const char *filename, const char *username);

/**
 * Request storage server to delete a file
 * 
 * @param server Pointer to the StorageServer structure
 * @param filename Name of the file to delete
 * @param username User requesting the operation
 * @return 0 on success, -1 on failure
 */
int ns_request_ss_delete(StorageServer *server, const char *filename, const char *username);

/**
 * Request storage server to copy a file
 * 
 * @param src_server Source storage server
 * @param dest_server Destination storage server
 * @param filename Name of the file to copy
 * @param username User requesting the operation
 * @return 0 on success, -1 on failure
 */
int ns_request_ss_copy(StorageServer *src_server, StorageServer *dest_server, 
                       const char *filename, const char *username);

/**
 * Request storage server to get file information
 * 
 * @param server Pointer to the StorageServer structure
 * @param filename Name of the file
 * @param info_buffer Buffer to store file info (JSON format)
 * @param buffer_size Size of the info buffer
 * @return 0 on success, -1 on failure
 */
int ns_request_ss_info(StorageServer *server, const char *filename, 
                       char *info_buffer, size_t buffer_size);

/**
 * Notify storage server about a new file registration
 * This is called after successful create operation
 * 
 * @param server Pointer to the StorageServer structure
 * @param filename Name of the file that was created
 * @return 0 on success, -1 on failure
 */
int ns_notify_ss_file_registered(StorageServer *server, const char *filename);

/**
 * Notify storage server about file unregistration
 * This is called before delete operation
 * 
 * @param server Pointer to the StorageServer structure
 * @param filename Name of the file to be deleted
 * @return 0 on success, -1 on failure
 */
int ns_notify_ss_file_unregistered(StorageServer *server, const char *filename);

#endif // NS_SS_INTERFACE_H

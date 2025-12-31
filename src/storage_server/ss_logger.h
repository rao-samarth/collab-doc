#ifndef SS_LOGGER_H
#define SS_LOGGER_H

// Initialize logging system
int ss_logger_init(const char *log_dir);

// Log connection events
void ss_log_connection(const char *remote_ip, int remote_port, const char *connection_type);
void ss_log_disconnection(const char *remote_ip, int remote_port, const char *reason);

// Log registration events
void ss_log_registration(const char *nm_ip, int nm_port, const char *ss_ip, 
                         int ss_nm_port, int ss_client_port, int file_count);
void ss_log_registration_response(const char *response, int success);

// Log file operations
void ss_log_file_operation(const char *operation, const char *file_path, 
                           const char *client_ip, int client_port);
void ss_log_file_operation_result(const char *operation, const char *file_path, 
                                  int success, const char *message);

// Log requests and responses
void ss_log_request(const char *request_type, const char *details, 
                   const char *source_ip, int source_port);
void ss_log_response(const char *request_type, const char *response, 
                    const char *dest_ip, int dest_port);
void ss_log_ack(const char *ack_type, const char *details);

// Log messages by level
void ss_log_error(const char *error_context, const char *error_message);
void ss_log_warning(const char *warning_message, ...);
void ss_log_info(const char *format, ...);
void ss_log_debug(const char *format, ...);

// Log server lifecycle
void ss_log_init(const char *ss_ip, int nm_port, int client_port, const char *storage_path);
void ss_log_shutdown(const char *reason);

// Log heartbeat
void ss_log_heartbeat(const char *nm_ip, int nm_port, int success);

// Log statistics
void ss_log_statistics(int total_requests, int successful_ops, int failed_ops, 
                       int active_connections);

#endif // SS_LOGGER_H
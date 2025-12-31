#ifndef NAME_SERVER_H
#define NAME_SERVER_H

#include "basic.h"
#include "hashmap.h"
#include "access.h"
#include "protocol.h"

// Forward declarations
typedef struct StorageServer StorageServer;
typedef struct ClientInfo ClientInfo;

// Storage Server structure
struct StorageServer {
    char id[64];                // Unique server ID (usually "ip:port")
    char ip[64];                // IP address
    int nm_port;                // Port for Name Server communication
    int client_port;            // Port for client communication
    time_t last_heartbeat;      // Last heartbeat timestamp
    int status;                 // Server status: 0=down, 1=up
    HashMap *files;             // Files hosted by this server (filename -> "1")
    pthread_mutex_t lock;       // Protect this server struct
};

// Client information structure
struct ClientInfo {
    char username[64];          // Username
    char ip[64];                // Client IP
    int port;                   // Client port (optional)
    time_t last_seen;           // Last activity timestamp
    pthread_mutex_t lock;       // Protect this client struct
};

// File metadata tracked by the Name Server
typedef struct FileMetadataRecord {
    char filename[MAX_FILENAME_LENGTH];
    char owner[MAX_USERNAME_LENGTH];
    time_t created_at;
    time_t last_modified;
    time_t last_accessed;
    char last_accessed_by[MAX_USERNAME_LENGTH];
    uint64_t size_bytes;
    uint64_t word_count;
    uint64_t char_count;
    int stats_initialized;
} FileMetadataRecord;

// Registry functions (from ns_registry.c)
int init_name_server_registry(void);
void cleanup_name_server_registry(void);
int register_storage_server(const char *ip, int nm_port, int client_port, char **file_list, size_t n_files);
int unregister_storage_server(const char *server_id);
StorageServer *lookup_best_server_for_file(const char *filename);
StorageServer *get_any_available_storage_server(void);
int register_file_with_server(const char *filename, const char *server_id);
int register_client(const char *username, const char *ip, int port);
int unregister_client(const char *username);
const char* registry_get_file_owner(const char *filename);
int registry_init_file_metadata(const char *filename, const char *owner);
int registry_touch_file_access(const char *filename, const char *username);
int registry_touch_file_modified(const char *filename, const char *username);
int registry_get_file_metadata(const char *filename, FileMetadataRecord *out_meta);
int registry_update_file_stats(const char *filename, uint64_t size_bytes, uint64_t word_count, uint64_t char_count);
int registry_apply_file_stat_delta(const char *filename, int64_t size_delta, int64_t word_delta, int64_t char_delta);
int registry_get_file_stats(const char *filename, FileStatResponse *out_stats);
int registry_remove_file_metadata(const char *filename);
int registry_save_metadata(const char *state_dir);
int registry_load_metadata(const char *state_dir);
void registry_set_state_directory(const char *state_dir);

const char* ns_get_state_directory(void);

// Handler functions (from ns_handlers.c)
int handle_connection(int client_fd, struct sockaddr_in *client_addr);
int handle_register_ss(int client_fd, struct sockaddr_in *client_addr, const char *payload, size_t payload_len);
int handle_register_client(int client_fd, struct sockaddr_in *client_addr, const char *payload, size_t payload_len);
int handle_view(int client_fd, const char *payload, size_t payload_len);
int handle_read_request(int client_fd, const char *payload, size_t payload_len);
int handle_create(int client_fd, const char *payload, size_t payload_len);
int handle_write_request(int client_fd, const char *payload, size_t payload_len);
int handle_stream_request(int client_fd, const char *payload, size_t payload_len);
int handle_delete(int client_fd, const char *payload, size_t payload_len);
int handle_info(int client_fd, const char *payload, size_t payload_len);
int handle_list(int client_fd, const char *payload, size_t payload_len);
int handle_add_access_read(int client_fd, const char *payload, size_t payload_len);
int handle_add_access_write(int client_fd, const char *payload, size_t payload_len);
int handle_remove_access(int client_fd, const char *payload, size_t payload_len);
int handle_add_owner(int client_fd, const char *payload, size_t payload_len);
int handle_remove_owner(int client_fd, const char *payload, size_t payload_len);
int handle_exec(int client_fd, const char *payload, size_t payload_len);

// Access functions (external)
extern int access_has_read_permission(AccessManager *manager, const char *username, const char *filename);
extern int access_has_write_permission(AccessManager *manager, const char *username, const char *filename);
extern int access_grant_read(AccessManager *manager, const char *filename, const char *username);
extern int access_grant_write(AccessManager *manager, const char *filename, const char *username);
extern int access_revoke_access(AccessManager *manager, const char *filename, const char *username);

// Execution functions (external)
extern int ns_exec_handle(int client_fd, const char *username, const char *filename);

#endif // NAME_SERVER_H
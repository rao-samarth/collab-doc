#ifndef CLIENT_H
#define CLIENT_H

#include "basic.h"
#include "protocol.h"
#include "error.h"

// Client configuration
#define CLIENT_VERSION "1.0"
#define MAX_COMMAND_LENGTH 4096
#define HISTORY_CAPACITY 128
#define MAX_ARGS 64
#define MAX_WRITE_OPERATIONS 1024

// Client state structure
typedef struct {
    char username[MAX_USERNAME_LENGTH];
    char nm_ip[INET_ADDRSTRLEN];
    int nm_port;
    int nm_socket;
    bool connected;
} ClientState;

typedef struct {
    char entries[HISTORY_CAPACITY][MAX_COMMAND_LENGTH];
    int count;
} CommandHistory;

// Command types
typedef enum {
    CMD_VIEW,
    CMD_READ,
    CMD_CREATE,
    CMD_WRITE,
    CMD_DELETE,
    CMD_UNDO,
    CMD_INFO,
    CMD_STREAM,
    CMD_LIST,
    CMD_ADDACCESS,
    CMD_REMACCESS,
    CMD_ADDOWNER,
    CMD_REMOWNER,
    CMD_EXEC,
    CMD_HELP,
    CMD_QUIT,
    CMD_UNKNOWN
} CommandType;

// View flags
#define VIEW_FLAG_ALL    0x01   // -a flag
#define VIEW_FLAG_LONG   0x02   // -l flag

// Access types
typedef enum {
    ACCESS_READ,
    ACCESS_WRITE
} AccessType;

// Parsed command structure
typedef struct {
    CommandType type;
    uint32_t flags;
    char filename[MAX_PATH_LENGTH];
    char target_user[MAX_USERNAME_LENGTH];
    int sentence_number;
    AccessType access_type;
    
    // For WRITE command
    int num_write_ops;
    struct {
        int word_index;
        char content[MAX_MESSAGE_LENGTH];
    } write_ops[MAX_WRITE_OPERATIONS];
} ParsedCommand;

// =============================================================================
// CLIENT INPUT UTILITIES (client.c)
// =============================================================================

int read_command_with_history(const char *prompt, char *buffer, size_t buf_size, CommandHistory *history);
void history_add_entry(CommandHistory *history, const char *line);

// =============================================================================
// CLIENT PARSER FUNCTIONS (client_parser.c)
// =============================================================================

/**
 * Parse a user input command string into a ParsedCommand structure
 * 
 * @param input User input string
 * @param cmd Output parsed command structure
 * @return 0 on success, error code on failure
 */
int parse_command(const char *input, ParsedCommand *cmd);

/**
 * Validate a parsed command for correctness
 * 
 * @param cmd Parsed command to validate
 * @return 0 if valid, error code otherwise
 */
int validate_command(const ParsedCommand *cmd);

// =============================================================================
// CLIENT HANDLER FUNCTIONS (client_handlers.c)
// =============================================================================

/**
 * Initialize connection to the Name Server
 * 
 * @param state Client state
 * @return 0 on success, error code on failure
 */
int client_connect_to_nm(ClientState *state);

/**
 * Register client with the Name Server
 * 
 * @param state Client state
 * @return 0 on success, error code on failure
 */
int client_register_with_nm(ClientState *state);

/**
 * Handle VIEW command - list files
 * 
 * @param state Client state
 * @param cmd Parsed command
 * @return 0 on success, error code on failure
 */
int handle_view_command(ClientState *state, const ParsedCommand *cmd);

/**
 * Handle READ command - read entire file
 * 
 * @param state Client state
 * @param cmd Parsed command
 * @return 0 on success, error code on failure
 */
int handle_read_command(ClientState *state, const ParsedCommand *cmd);

/**
 * Handle CREATE command - create new file
 * 
 * @param state Client state
 * @param cmd Parsed command
 * @return 0 on success, error code on failure
 */
int handle_create_command(ClientState *state, const ParsedCommand *cmd);

/**
 * Handle WRITE command - write to file
 * 
 * @param state Client state
 * @param cmd Parsed command
 * @return 0 on success, error code on failure
 */
int handle_write_command(ClientState *state, const ParsedCommand *cmd);

/**
 * Handle DELETE command - delete file
 * 
 * @param state Client state
 * @param cmd Parsed command
 * @return 0 on success, error code on failure
 */
int handle_delete_command(ClientState *state, const ParsedCommand *cmd);

/**
 * Handle UNDO command - undo last file modification
 * 
 * @param state Client state
 * @param cmd Parsed command
 * @return 0 on success, error code on failure
 */
int handle_undo_command(ClientState *state, const ParsedCommand *cmd);

/**
 * Handle INFO command - get file metadata
 * 
 * @param state Client state
 * @param cmd Parsed command
 * @return 0 on success, error code on failure
 */
int handle_info_command(ClientState *state, const ParsedCommand *cmd);

/**
 * Handle STREAM command - stream file content word by word
 * 
 * @param state Client state
 * @param cmd Parsed command
 * @return 0 on success, error code on failure
 */
int handle_stream_command(ClientState *state, const ParsedCommand *cmd);

/**
 * Handle LIST command - list all users
 * 
 * @param state Client state
 * @param cmd Parsed command
 * @return 0 on success, error code on failure
 */
int handle_list_command(ClientState *state, const ParsedCommand *cmd);

/**
 * Handle ADDACCESS command - grant access to user
 * 
 * @param state Client state
 * @param cmd Parsed command
 * @return 0 on success, error code on failure
 */
int handle_addaccess_command(ClientState *state, const ParsedCommand *cmd);

/**
 * Handle REMACCESS command - revoke access from user
 * 
 * @param state Client state
 * @param cmd Parsed command
 * @return 0 on success, error code on failure
 */
int handle_remaccess_command(ClientState *state, const ParsedCommand *cmd);
int handle_addowner_command(ClientState *state, const ParsedCommand *cmd);
int handle_remowner_command(ClientState *state, const ParsedCommand *cmd);

/**
 * Handle EXEC command - execute file as shell script
 * 
 * @param state Client state
 * @param cmd Parsed command
 * @return 0 on success, error code on failure
 */
int handle_exec_command(ClientState *state, const ParsedCommand *cmd);

/**
 * Connect to a storage server
 * 
 * @param ss_ip Storage server IP address
 * @param ss_port Storage server port
 * @return Socket file descriptor on success, -1 on failure
 */
int connect_to_storage_server(const char *ss_ip, int ss_port);

/**
 * Close storage server connection
 * 
 * @param ss_socket Storage server socket
 */
void close_storage_server(int ss_socket);

// =============================================================================
// CLIENT DISPLAY FUNCTIONS (client_display.c)
// =============================================================================

/**
 * Display error message to user
 * 
 * @param error_code Error code
 * @param message Additional error message
 */
void display_error(int error_code, const char *message);

/**
 * Display success message
 * 
 * @param message Success message
 */
void display_success(const char *message);

/**
 * Display file list from VIEW command
 * 
 * @param files Array of file information
 * @param count Number of files
 * @param flags View flags (for formatting)
 */
void display_file_list(const char *response, uint32_t flags);

/**
 * Display file content (from READ)
 * 
 * @param content File content to display
 */
void display_file_content(const char *content);

/**
 * Display file metadata (from INFO)
 * 
 * @param info File metadata
 */
void display_file_info(const char *info);

/**
 * Display user list (from LIST)
 * 
 * @param users List of usernames
 */
void display_user_list(const char *users);

/**
 * Display help message with available commands
 */
void display_help(void);

/**
 * Display welcome banner
 */
void display_welcome(void);

/**
 * Display prompt for user input
 * 
 * @param username Current username
 */
void display_prompt(const char *username);

// =============================================================================
// CLIENT LOGGER FUNCTIONS (client_logger.c)
// =============================================================================

/**
 * Initialize client logger
 * 
 * @param log_file Path to log file
 * @return 0 on success, error code on failure
 */
int client_logger_init(const char *log_file);

/**
 * Log a client operation
 * 
 * @param username Username performing operation
 * @param command Command being executed
 * @param status Result status
 * @param details Additional details
 */
void client_log_operation(const char *username, const char *command, 
                         const char *status, const char *details);

/**
 * Log a network event
 * 
 * @param event_type Type of network event
 * @param remote_ip Remote IP address
 * @param remote_port Remote port
 * @param details Additional details
 */
void client_log_network(const char *event_type, const char *remote_ip, 
                       int remote_port, const char *details);

/**
 * Log an error
 * 
 * @param error_code Error code
 * @param message Error message
 */
void client_log_error(int error_code, const char *message);

/**
 * Close client logger
 */
void client_logger_close(void);

#endif // CLIENT_H

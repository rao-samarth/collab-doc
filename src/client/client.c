/**
 * OSN Course Project - Distributed File System
 * Client Implementation
 * 
 * Main client program that provides an interactive CLI for users to interact
 * with the distributed file system through the Name Server and Storage Servers.
 */

#include "../../include/basic.h"
#include "../../include/protocol.h"
#include "../../include/error.h"
#include "../../include/client.h"
#include <ctype.h>
#include <strings.h>  // for strcasecmp
#include <termios.h>

// Simple replacement for readline if library not available
static char* simple_readline(const char *prompt) {
    printf("%s", prompt);
    fflush(stdout);
    
    char *line = malloc(MAX_COMMAND_LENGTH);
    if (!line) return NULL;
    
    if (fgets(line, MAX_COMMAND_LENGTH, stdin) == NULL) {
        free(line);
        return NULL;
    }
    
    // Remove trailing newline
    size_t len = strlen(line);
    if (len > 0 && line[len-1] == '\n') {
        line[len-1] = '\0';
    }
    
    return line;
}

// Simple history stub (no-op if readline not available)
static void simple_add_history(const char *line) {
    (void)line; // Unused
}

static CommandHistory g_default_history = {0};

void history_add_entry(CommandHistory *history, const char *line) {
    if (!history || !line || strlen(line) == 0) {
        return;
    }

    if (history->count > 0 && strcmp(history->entries[history->count - 1], line) == 0) {
        return;
    }

    if (history->count < HISTORY_CAPACITY) {
        SAFE_STRNCPY(history->entries[history->count], line, MAX_COMMAND_LENGTH);
        history->count++;
    } else {
        for (int i = 1; i < HISTORY_CAPACITY; i++) {
            SAFE_STRNCPY(history->entries[i - 1], history->entries[i], MAX_COMMAND_LENGTH);
        }
        SAFE_STRNCPY(history->entries[HISTORY_CAPACITY - 1], line, MAX_COMMAND_LENGTH);
    }
}

static void redraw_prompt_with_cursor(const char *prompt, const char *current_line, size_t cursor_pos) {
    const char *prompt_text = prompt ? prompt : "";
    const char *line_text = current_line ? current_line : "";
    size_t prompt_len = strlen(prompt_text);
    size_t line_len = strlen(line_text);

    printf("\r\033[K%s%s", prompt_text, line_text);

    size_t target_col = prompt_len + cursor_pos;
    size_t current_col = prompt_len + line_len;
    if (current_col > target_col) {
        printf("\033[%zuD", current_col - target_col);
    }
    fflush(stdout);
}

int read_command_with_history(const char *prompt, char *buffer, size_t buf_size, CommandHistory *history) {
    if (!buffer || buf_size == 0) {
        return -1;
    }

    CommandHistory *active_history = history ? history : &g_default_history;

    if (!isatty(STDIN_FILENO)) {
        printf("%s", prompt ? prompt : "");
        fflush(stdout);
        if (!fgets(buffer, buf_size, stdin)) {
            return -1;
        }
        size_t len = strlen(buffer);
        if (len > 0 && buffer[len - 1] == '\n') {
            buffer[len - 1] = '\0';
        }
        return (int)strlen(buffer);
    }

    struct termios original, raw;
    if (tcgetattr(STDIN_FILENO, &original) == -1) {
        printf("%s", prompt ? prompt : "");
        fflush(stdout);
        if (!fgets(buffer, buf_size, stdin)) {
            return -1;
        }
        size_t len = strlen(buffer);
        if (len > 0 && buffer[len - 1] == '\n') {
            buffer[len - 1] = '\0';
        }
        return (int)strlen(buffer);
    }

    raw = original;
    raw.c_lflag &= ~(ICANON | ECHO);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == -1) {
        return -1;
    }

    char current[MAX_COMMAND_LENGTH] = {0};
    size_t len = 0;
    size_t cursor = 0;
    int history_index = active_history ? active_history->count : 0;

    printf("%s", prompt ? prompt : "");
    fflush(stdout);

    while (1) {
        unsigned char ch;
        ssize_t read_len = read(STDIN_FILENO, &ch, 1);
        if (read_len <= 0) {
            tcsetattr(STDIN_FILENO, TCSAFLUSH, &original);
            return -1;
        }

        if (ch == '\n' || ch == '\r') {
            printf("\n");
            SAFE_STRNCPY(buffer, current, buf_size);
            tcsetattr(STDIN_FILENO, TCSAFLUSH, &original);
            return (int)strlen(buffer);
        } else if (ch == 0x7f || ch == '\b') {
            if (cursor > 0) {
                memmove(&current[cursor - 1], &current[cursor], len - cursor + 1);
                cursor--;
                len--;
                redraw_prompt_with_cursor(prompt, current, cursor);
            }
        } else if (ch == 0x1b) {
            unsigned char seq[2];
            if (read(STDIN_FILENO, seq, 2) != 2) {
                continue;
            }
            if (seq[0] == '[') {
                if (seq[1] == 'A') {
                    if (active_history && history_index > 0) {
                        history_index--;
                        SAFE_STRNCPY(current, active_history->entries[history_index], sizeof(current));
                        len = strlen(current);
                        cursor = len;
                        redraw_prompt_with_cursor(prompt, current, cursor);
                    }
                } else if (seq[1] == 'B') {
                    if (active_history && history_index < active_history->count) {
                        history_index++;
                    }
                    if (!active_history || history_index >= active_history->count) {
                        history_index = active_history ? active_history->count : 0;
                        current[0] = '\0';
                        len = 0;
                        cursor = 0;
                    } else {
                        SAFE_STRNCPY(current, active_history->entries[history_index], sizeof(current));
                        len = strlen(current);
                        cursor = len;
                    }
                    redraw_prompt_with_cursor(prompt, current, cursor);
                } else if (seq[1] == 'D') { // Left arrow
                    if (cursor > 0) {
                        cursor--;
                        redraw_prompt_with_cursor(prompt, current, cursor);
                    }
                } else if (seq[1] == 'C') { // Right arrow
                    if (cursor < len) {
                        cursor++;
                        redraw_prompt_with_cursor(prompt, current, cursor);
                    }
                }
            }
        } else if (ch == 0x03) { // Ctrl+C
            printf("^C\n");
            current[0] = '\0';
            len = 0;
            cursor = 0;
            history_index = active_history ? active_history->count : 0;
            printf("%s", prompt ? prompt : "");
            fflush(stdout);
        } else if (ch == 0x04) { // Ctrl+D
            if (len == 0) {
                printf("\n");
                tcsetattr(STDIN_FILENO, TCSAFLUSH, &original);
                return -1;
            }
        } else if (isprint(ch) || ch == '\t') {
            if (len < sizeof(current) - 1) {
                char insert_char = (ch == '\t') ? ' ' : (char)ch;
                memmove(&current[cursor + 1], &current[cursor], len - cursor + 1);
                current[cursor] = insert_char;
                len++;
                cursor++;
                redraw_prompt_with_cursor(prompt, current, cursor);
            }
        }
    }
}

// Global state
static ClientState g_client_state;
static CommandHistory g_cli_history = {0};
static volatile sig_atomic_t g_running = 1;

/**
 * Signal handler for graceful shutdown
 */
void signal_handler(int signum) {
    (void)signum;
    g_running = 0;
    printf("\nShutting down client...\n");
}

/**
 * Initialize client state
 */
void init_client_state(ClientState *state) {
    memset(state, 0, sizeof(ClientState));
    state->nm_socket = -1;
    state->connected = false;
}

/**
 * Get username from user
 */
int get_username(char *username, size_t size) {
    printf("Enter your username: ");
    fflush(stdout);
    
    char temp_username[MAX_USERNAME_LENGTH];
    if (fgets(temp_username, sizeof(temp_username), stdin) == NULL) {
        return -1;
    }
    
    // Remove trailing newline
    size_t len = strlen(temp_username);
    if (len > 0 && temp_username[len-1] == '\n') {
        temp_username[len-1] = '\0';
        len--;
    }
    
    // Validate username
    if (len == 0) {
        fprintf(stderr, "Error: Username cannot be empty\n");
        return -1;
    }
    
    if (len >= MAX_USERNAME_LENGTH) {
        fprintf(stderr, "Error: Username too long (max %d characters)\n", MAX_USERNAME_LENGTH - 1);
        return -1;
    }
    
    // Check for invalid characters (spaces, special chars)
    for (size_t i = 0; i < len; i++) {
        if (!isalnum(temp_username[i]) && temp_username[i] != '_' && temp_username[i] != '-') {
            fprintf(stderr, "Error: Username can only contain alphanumeric characters, underscore, and hyphen\n");
            return -1;
        }
    }
    
    // Normalize username to lowercase for case-insensitive comparison
    normalize_username(username, temp_username, size);
    
    return 0;
}

/**
 * Execute a parsed command
 */
int execute_command(ClientState *state, const ParsedCommand *cmd) {
    int result = ERR_OK;
    
    switch (cmd->type) {
        case CMD_VIEW:
            result = handle_view_command(state, cmd);
            break;
            
        case CMD_READ:
            result = handle_read_command(state, cmd);
            break;
            
        case CMD_CREATE:
            result = handle_create_command(state, cmd);
            break;
            
        case CMD_WRITE:
            result = handle_write_command(state, cmd);
            break;
            
        case CMD_DELETE:
            result = handle_delete_command(state, cmd);
            break;
            
        case CMD_UNDO:
            result = handle_undo_command(state, cmd);
            break;
            
        case CMD_INFO:
            result = handle_info_command(state, cmd);
            break;
            
        case CMD_STREAM:
            result = handle_stream_command(state, cmd);
            break;
            
        case CMD_LIST:
            result = handle_list_command(state, cmd);
            break;
            
        case CMD_ADDACCESS:
            result = handle_addaccess_command(state, cmd);
            break;
            
        case CMD_REMACCESS:
            result = handle_remaccess_command(state, cmd);
            break;

        case CMD_ADDOWNER:
            result = handle_addowner_command(state, cmd);
            break;

        case CMD_REMOWNER:
            result = handle_remowner_command(state, cmd);
            break;
            
        case CMD_EXEC:
            result = handle_exec_command(state, cmd);
            break;
            
        case CMD_HELP:
            display_help();
            break;
            
        case CMD_QUIT:
            g_running = 0;
            printf("Goodbye!\n");
            break;
            
        case CMD_UNKNOWN:
        default:
            display_error(ERR_INVALID_REQUEST, "Unknown command. Type 'help' for available commands.");
            result = ERR_INVALID_REQUEST;
            break;
    }
    
    return result;
}

/**
 * Main interactive loop
 */
void interactive_loop(ClientState *state) {
    if (!state) {
        fprintf(stderr, "Error: NULL state in interactive_loop\n");
        return;
    }
    
    // Make a safe copy of username to avoid any pointer issues
    static char username_safe[MAX_USERNAME_LENGTH];
    SAFE_STRNCPY(username_safe, state->username, sizeof(username_safe));
    
    printf("Interactive loop started. Type 'help' for commands, 'quit' to exit.\n");
    
    // Minimal test loop
    while (g_running) {
        char input[512];
        char prompt[96];
        snprintf(prompt, sizeof(prompt), "%s@dfs> ", username_safe);
        
        if (read_command_with_history(prompt, input, sizeof(input), &g_cli_history) < 0) {
            break;
        }
        
        // Skip empty input
        if (strlen(input) == 0) {
            continue;
        }

        history_add_entry(&g_cli_history, input);
        
        // Check for quit
        if (strcmp(input, "quit") == 0 || strcmp(input, "exit") == 0) {
            printf("Goodbye!\n");
            break;
        }
        
        // Check for help
        if (strcmp(input, "help") == 0) {
            display_help();
            continue;
        }
        
        // Parse command with arguments
        char input_copy[512];
        SAFE_STRNCPY(input_copy, input, sizeof(input_copy));
        
        char *cmd = strtok(input_copy, " \t");
        if (!cmd) continue;
        
        // VIEW command
        if (strcasecmp(cmd, "VIEW") == 0) {
            // Allocate ParsedCommand on HEAP (structure is 8MB!)
            ParsedCommand *pcmd = calloc(1, sizeof(ParsedCommand));
            if (!pcmd) {
                fprintf(stderr, "Error: Failed to allocate memory for command\n");
                continue;
            }
            
            pcmd->type = CMD_VIEW;
            pcmd->flags = 0;
            
            // Check for flag tokens (supports combined forms like -al or -lalala)
            char *arg = strtok(NULL, " \t");
            while (arg) {
                if (arg[0] != '-') {
                    break; // Stop parsing if non-flag token encountered
                }

                for (size_t i = 1; arg[i] != '\0'; i++) {
                    char flag = (char)tolower((unsigned char)arg[i]);
                    if (flag == 'l') {
                        pcmd->flags |= VIEW_FLAG_LONG;
                    } else if (flag == 'a') {
                        pcmd->flags |= VIEW_FLAG_ALL;
                    } else if (!isspace((unsigned char)arg[i])) {
                        printf("Ignoring unknown VIEW flag '-%c'\n", arg[i]);
                    }
                }

                arg = strtok(NULL, " \t");
            }
            
            handle_view_command(state, pcmd);
            free(pcmd);
            continue;
        }
        
        // CREATE command
        if (strcasecmp(cmd, "CREATE") == 0) {
            char *filename = strtok(NULL, " \t");
            if (!filename) {
                printf("Usage: CREATE <filename>\n");
                continue;
            }
            
            ParsedCommand *pcmd = calloc(1, sizeof(ParsedCommand));
            if (!pcmd) {
                fprintf(stderr, "Error: Failed to allocate memory for command\n");
                continue;
            }
            
            pcmd->type = CMD_CREATE;
            SAFE_STRNCPY(pcmd->filename, filename, sizeof(pcmd->filename));
            
            int create_result = handle_create_command(state, pcmd);
            free(pcmd);
            if (create_result != ERR_OK && create_result != ERR_SERVER_UNREACHABLE && create_result != ERR_FILE_EXISTS) {
                // Severe error, might need to exit
                fprintf(stderr, "Fatal error occurred\n");
            }
            continue;
        }
        
        // READ command
        if (strcasecmp(cmd, "READ") == 0) {
            char *filename = strtok(NULL, " \t");
            if (!filename) {
                printf("Usage: READ <filename>\n");
                continue;
            }
            
            ParsedCommand *pcmd = calloc(1, sizeof(ParsedCommand));
            if (!pcmd) {
                fprintf(stderr, "Error: Failed to allocate memory for command\n");
                continue;
            }
            
            pcmd->type = CMD_READ;
            SAFE_STRNCPY(pcmd->filename, filename, sizeof(pcmd->filename));
            
            handle_read_command(state, pcmd);
            free(pcmd);
            continue;
        }
        
        // WRITE command
        if (strcasecmp(cmd, "WRITE") == 0) {
            char *filename = strtok(NULL, " \t");
            char *sentence_num_str = strtok(NULL, " \t");
            
            if (!filename || !sentence_num_str) {
                printf("Usage: WRITE <filename> <sentence_number>\n");
                continue;
            }
            
            int sentence_num = atoi(sentence_num_str);
            if (sentence_num < 0) {
                printf("Error: Sentence number must be non-negative\n");
                continue;
            }
            
            ParsedCommand *pcmd = calloc(1, sizeof(ParsedCommand));
            if (!pcmd) {
                fprintf(stderr, "Error: Failed to allocate memory for command\n");
                continue;
            }
            
            pcmd->type = CMD_WRITE;
            SAFE_STRNCPY(pcmd->filename, filename, sizeof(pcmd->filename));
            pcmd->sentence_number = sentence_num;
            
            handle_write_command(state, pcmd);
            free(pcmd);
            continue;
        }
        
        // DELETE command
        if (strcasecmp(cmd, "DELETE") == 0) {
            char *filename = strtok(NULL, " \t");
            if (!filename) {
                printf("Usage: DELETE <filename>\n");
                continue;
            }
            
            ParsedCommand *pcmd = calloc(1, sizeof(ParsedCommand));
            if (!pcmd) {
                fprintf(stderr, "Error: Failed to allocate memory for command\n");
                continue;
            }
            
            pcmd->type = CMD_DELETE;
            SAFE_STRNCPY(pcmd->filename, filename, sizeof(pcmd->filename));
            
            handle_delete_command(state, pcmd);
            free(pcmd);
            continue;
        }
        
        // ADDACCESS command
        if (strcasecmp(cmd, "ADDACCESS") == 0) {
            char *flag = strtok(NULL, " \t");
            char *filename = strtok(NULL, " \t");
            char *target_user = strtok(NULL, " \t");
            
            if (!flag || !filename || !target_user) {
                printf("Usage: ADDACCESS -R <filename> <username>  or  ADDACCESS -W <filename> <username>\n");
                continue;
            }
            
            ParsedCommand *pcmd = calloc(1, sizeof(ParsedCommand));
            if (!pcmd) {
                fprintf(stderr, "Error: Failed to allocate memory for command\n");
                continue;
            }
            
            pcmd->type = CMD_ADDACCESS;
            SAFE_STRNCPY(pcmd->filename, filename, sizeof(pcmd->filename));
            SAFE_STRNCPY(pcmd->target_user, target_user, sizeof(pcmd->target_user));
            
            if (strcmp(flag, "-R") == 0 || strcmp(flag, "-r") == 0) {
                pcmd->access_type = ACCESS_READ;
            } else if (strcmp(flag, "-W") == 0 || strcmp(flag, "-w") == 0) {
                pcmd->access_type = ACCESS_WRITE;
            } else {
                printf("Invalid flag. Use -R for read or -W for write access\n");
                free(pcmd);
                continue;
            }
            
            handle_addaccess_command(state, pcmd);
            free(pcmd);
            continue;
        }
        
        // REMACCESS command
        if (strcasecmp(cmd, "REMACCESS") == 0) {
            char *filename = strtok(NULL, " \t");
            char *target_user = strtok(NULL, " \t");
            
            if (!filename || !target_user) {
                printf("Usage: REMACCESS <filename> <username>\n");
                continue;
            }
            
            ParsedCommand *pcmd = calloc(1, sizeof(ParsedCommand));
            if (!pcmd) {
                fprintf(stderr, "Error: Failed to allocate memory for command\n");
                continue;
            }
            
            pcmd->type = CMD_REMACCESS;
            SAFE_STRNCPY(pcmd->filename, filename, sizeof(pcmd->filename));
            SAFE_STRNCPY(pcmd->target_user, target_user, sizeof(pcmd->target_user));
            
            handle_remaccess_command(state, pcmd);
            free(pcmd);
            continue;
        }

        // ADDOWNER command
        if (strcasecmp(cmd, "ADDOWNER") == 0) {
            char *filename = strtok(NULL, " \t");
            char *target_user = strtok(NULL, " \t");

            if (!filename || !target_user) {
                printf("Usage: ADDOWNER <filename> <username>\n");
                continue;
            }

            ParsedCommand *pcmd = calloc(1, sizeof(ParsedCommand));
            if (!pcmd) {
                fprintf(stderr, "Error: Failed to allocate memory for command\n");
                continue;
            }

            pcmd->type = CMD_ADDOWNER;
            SAFE_STRNCPY(pcmd->filename, filename, sizeof(pcmd->filename));
            SAFE_STRNCPY(pcmd->target_user, target_user, sizeof(pcmd->target_user));

            handle_addowner_command(state, pcmd);
            free(pcmd);
            continue;
        }

        // REMOWNER command
        if (strcasecmp(cmd, "REMOWNER") == 0) {
            char *filename = strtok(NULL, " \t");
            char *target_user = strtok(NULL, " \t");

            if (!filename || !target_user) {
                printf("Usage: REMOWNER <filename> <username>\n");
                continue;
            }

            ParsedCommand *pcmd = calloc(1, sizeof(ParsedCommand));
            if (!pcmd) {
                fprintf(stderr, "Error: Failed to allocate memory for command\n");
                continue;
            }

            pcmd->type = CMD_REMOWNER;
            SAFE_STRNCPY(pcmd->filename, filename, sizeof(pcmd->filename));
            SAFE_STRNCPY(pcmd->target_user, target_user, sizeof(pcmd->target_user));

            handle_remowner_command(state, pcmd);
            free(pcmd);
            continue;
        }
        
        // LIST command
        if (strcasecmp(cmd, "LIST") == 0) {
            ParsedCommand *pcmd = calloc(1, sizeof(ParsedCommand));
            if (!pcmd) {
                fprintf(stderr, "Error: Failed to allocate memory for command\n");
                continue;
            }
            
            pcmd->type = CMD_LIST;
            handle_list_command(state, pcmd);
            free(pcmd);
            continue;
        }
        
        // INFO command
        if (strcasecmp(cmd, "INFO") == 0) {
            char *filename = strtok(NULL, " \t");
            if (!filename) {
                printf("Usage: INFO <filename>\n");
                continue;
            }
            
            ParsedCommand *pcmd = calloc(1, sizeof(ParsedCommand));
            if (!pcmd) {
                fprintf(stderr, "Error: Failed to allocate memory for command\n");
                continue;
            }
            
            pcmd->type = CMD_INFO;
            SAFE_STRNCPY(pcmd->filename, filename, sizeof(pcmd->filename));
            
            handle_info_command(state, pcmd);
            free(pcmd);
            continue;
        }
        
        // UNDO command
        if (strcasecmp(cmd, "UNDO") == 0) {
            char *filename = strtok(NULL, " \t");
            if (!filename) {
                printf("Usage: UNDO <filename>\n");
                continue;
            }
            
            ParsedCommand *pcmd = calloc(1, sizeof(ParsedCommand));
            if (!pcmd) {
                fprintf(stderr, "Error: Failed to allocate memory for command\n");
                continue;
            }
            
            pcmd->type = CMD_UNDO;
            SAFE_STRNCPY(pcmd->filename, filename, sizeof(pcmd->filename));
            
            handle_undo_command(state, pcmd);
            free(pcmd);
            continue;
        }
        
        // STREAM command
        if (strcasecmp(cmd, "STREAM") == 0) {
            char *filename = strtok(NULL, " \t");
            if (!filename) {
                printf("Usage: STREAM <filename>\n");
                continue;
            }
            
            ParsedCommand *pcmd = calloc(1, sizeof(ParsedCommand));
            if (!pcmd) {
                fprintf(stderr, "Error: Failed to allocate memory for command\n");
                continue;
            }
            
            pcmd->type = CMD_STREAM;
            SAFE_STRNCPY(pcmd->filename, filename, sizeof(pcmd->filename));
            
            handle_stream_command(state, pcmd);
            free(pcmd);
            continue;
        }
        
        // EXEC command
        if (strcasecmp(cmd, "EXEC") == 0) {
            char *filename = strtok(NULL, " \t");
            if (!filename) {
                printf("Usage: EXEC <filename>\n");
                continue;
            }
            
            ParsedCommand *pcmd = calloc(1, sizeof(ParsedCommand));
            if (!pcmd) {
                fprintf(stderr, "Error: Failed to allocate memory for command\n");
                continue;
            }
            
            pcmd->type = CMD_EXEC;
            SAFE_STRNCPY(pcmd->filename, filename, sizeof(pcmd->filename));
            
            handle_exec_command(state, pcmd);
            free(pcmd);
            continue;
        }
        
        printf("Unknown command: %s. Type 'help' for available commands.\n", input);
    }
}

/**
 * Main entry point
 */
int main(int argc, char *argv[]) {
    // Parse command line arguments
    char *nm_ip = "127.0.0.1";
    int nm_port = DEFAULT_NM_PORT;
    
    if (argc >= 2) {
        nm_ip = argv[1];
    }
    if (argc >= 3) {
        nm_port = atoi(argv[2]);
        if (nm_port <= 0 || nm_port > 65535) {
            fprintf(stderr, "Error: Invalid port number\n");
            return EXIT_FAILURE;
        }
    }
    
    // Setup signal handlers
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    
    // Initialize client state
    init_client_state(&g_client_state);
    
    // Initialize logger
    if (client_logger_init("data/logs/client.log") != ERR_OK) {
        fprintf(stderr, "Warning: Failed to initialize logger\n");
    }
    
    // Display welcome message
    display_welcome();
    
    // Get username
    if (get_username(g_client_state.username, sizeof(g_client_state.username)) != 0) {
        fprintf(stderr, "Failed to get username\n");
        client_logger_close();
        return EXIT_FAILURE;
    }
    
    printf("Welcome, %s!\n\n", g_client_state.username);
    
    // Save Name Server info
    SAFE_STRNCPY(g_client_state.nm_ip, nm_ip, sizeof(g_client_state.nm_ip));
    g_client_state.nm_port = nm_port;
    
    // Connect to Name Server
    printf("Connecting to Name Server at %s:%d...\n", nm_ip, nm_port);
    
    if (client_connect_to_nm(&g_client_state) != ERR_OK) {
        fprintf(stderr, "Failed to connect to Name Server\n");
        client_logger_close();
        return EXIT_FAILURE;
    }
    
    printf("Connected to Name Server\n");
    
    // Register with Name Server
    printf("Registering with Name Server...\n");
    
    if (client_register_with_nm(&g_client_state) != ERR_OK) {
        fprintf(stderr, "Failed to register with Name Server\n");
        close(g_client_state.nm_socket);
        client_logger_close();
        return EXIT_FAILURE;
    }
    
    printf("Registration successful\n\n");
    
    // Start interactive loop
    printf("Type 'help' for available commands, 'quit' to exit\n\n");
    
    // Add a small delay to let everything settle
    sleep(1);
    
    interactive_loop(&g_client_state);
    
    // Cleanup
    if (g_client_state.nm_socket >= 0) {
        close(g_client_state.nm_socket);
        client_log_network("DISCONNECTED", nm_ip, nm_port, "Disconnected from Name Server");
    }
    
    client_logger_close();
    
    return EXIT_SUCCESS;
}
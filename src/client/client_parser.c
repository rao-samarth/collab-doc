/**
 * OSN Course Project - Distributed File System
 * Client Parser Implementation
 * 
 * Parses user commands into structured requests for sending to Name Server.
 */

#include "../../include/basic.h"
#include "../../include/protocol.h"
#include "../../include/error.h"
#include "../../include/client.h"
#include <ctype.h>

/**
 * Trim whitespace from both ends of a string
 */
static void trim_whitespace(char *str) {
    if (!str || *str == '\0') return;
    
    // Trim leading whitespace
    char *start = str;
    while (isspace((unsigned char)*start)) start++;
    
    // Trim trailing whitespace
    char *end = start + strlen(start) - 1;
    while (end > start && isspace((unsigned char)*end)) end--;
    
    // Move trimmed string to beginning and null terminate
    size_t len = end - start + 1;
    memmove(str, start, len);
    str[len] = '\0';
}

/**
 * Split string by delimiter into tokens
 */
static int split_string(char *str, char delimiter, char **tokens, int max_tokens) {
    int count = 0;
    char *token = strtok(str, &delimiter);
    
    while (token != NULL && count < max_tokens) {
        trim_whitespace(token);
        if (strlen(token) > 0) {
            tokens[count++] = token;
        }
        token = strtok(NULL, &delimiter);
    }
    
    return count;
}

/**
 * Parse VIEW command
 * Format: VIEW [-a] [-l] [-al] [-la]
 */
static int parse_view_command(const char *args, ParsedCommand *cmd) {
    cmd->type = CMD_VIEW;
    cmd->flags = 0;
    
    if (args && strlen(args) > 0) {
        // Parse flags
        if (strstr(args, "-a") != NULL) {
            cmd->flags |= VIEW_FLAG_ALL;
        }
        if (strstr(args, "-l") != NULL) {
            cmd->flags |= VIEW_FLAG_LONG;
        }
    }
    
    return ERR_OK;
}

/**
 * Parse READ command
 * Format: READ <filename>
 */
static int parse_read_command(const char *args, ParsedCommand *cmd) {
    cmd->type = CMD_READ;
    
    if (!args || strlen(args) == 0) {
        return ERR_INVALID_REQUEST;
    }
    
    SAFE_STRNCPY(cmd->filename, args, sizeof(cmd->filename));
    return ERR_OK;
}

/**
 * Parse CREATE command
 * Format: CREATE <filename>
 */
static int parse_create_command(const char *args, ParsedCommand *cmd) {
    cmd->type = CMD_CREATE;
    
    if (!args || strlen(args) == 0) {
        return ERR_INVALID_REQUEST;
    }
    
    SAFE_STRNCPY(cmd->filename, args, sizeof(cmd->filename));
    return ERR_OK;
}

/**
 * Parse WRITE command (first line only)
 * Format: WRITE <filename> <sentence_number>
 * This is followed by interactive input
 */
static int parse_write_command(const char *args, ParsedCommand *cmd) {
    cmd->type = CMD_WRITE;
    cmd->num_write_ops = 0;
    
    if (!args || strlen(args) == 0) {
        return ERR_INVALID_REQUEST;
    }
    
    // Parse filename and sentence number
    char args_copy[MAX_COMMAND_LENGTH];
    SAFE_STRNCPY(args_copy, args, sizeof(args_copy));
    
    char *tokens[MAX_ARGS];
    int token_count = split_string(args_copy, ' ', tokens, MAX_ARGS);
    
    if (token_count < 2) {
        return ERR_INVALID_REQUEST;
    }
    
    SAFE_STRNCPY(cmd->filename, tokens[0], sizeof(cmd->filename));
    cmd->sentence_number = atoi(tokens[1]);
    
    if (cmd->sentence_number < 0) {
        return ERR_INVALID_REQUEST;
    }
    
    return ERR_OK;
}

/**
 * Parse DELETE command
 * Format: DELETE <filename>
 */
static int parse_delete_command(const char *args, ParsedCommand *cmd) {
    cmd->type = CMD_DELETE;
    
    if (!args || strlen(args) == 0) {
        return ERR_INVALID_REQUEST;
    }
    
    SAFE_STRNCPY(cmd->filename, args, sizeof(cmd->filename));
    return ERR_OK;
}

/**
 * Parse UNDO command
 * Format: UNDO <filename>
 */
static int parse_undo_command(const char *args, ParsedCommand *cmd) {
    cmd->type = CMD_UNDO;
    
    if (!args || strlen(args) == 0) {
        return ERR_INVALID_REQUEST;
    }
    
    SAFE_STRNCPY(cmd->filename, args, sizeof(cmd->filename));
    return ERR_OK;
}

/**
 * Parse INFO command
 * Format: INFO <filename>
 */
static int parse_info_command(const char *args, ParsedCommand *cmd) {
    cmd->type = CMD_INFO;
    
    if (!args || strlen(args) == 0) {
        return ERR_INVALID_REQUEST;
    }
    
    SAFE_STRNCPY(cmd->filename, args, sizeof(cmd->filename));
    return ERR_OK;
}

/**
 * Parse STREAM command
 * Format: STREAM <filename>
 */
static int parse_stream_command(const char *args, ParsedCommand *cmd) {
    cmd->type = CMD_STREAM;
    
    if (!args || strlen(args) == 0) {
        return ERR_INVALID_REQUEST;
    }
    
    SAFE_STRNCPY(cmd->filename, args, sizeof(cmd->filename));
    return ERR_OK;
}

/**
 * Parse LIST command
 * Format: LIST
 */
static int parse_list_command(const char *args, ParsedCommand *cmd) {
    (void)args; // Unused
    cmd->type = CMD_LIST;
    return ERR_OK;
}

/**
 * Parse ADDACCESS command
 * Format: ADDACCESS -R <filename> <username>
 *         ADDACCESS -W <filename> <username>
 */
static int parse_addaccess_command(const char *args, ParsedCommand *cmd) {
    cmd->type = CMD_ADDACCESS;
    
    if (!args || strlen(args) == 0) {
        return ERR_INVALID_REQUEST;
    }
    
    char args_copy[MAX_COMMAND_LENGTH];
    SAFE_STRNCPY(args_copy, args, sizeof(args_copy));
    
    char *tokens[MAX_ARGS];
    int token_count = split_string(args_copy, ' ', tokens, MAX_ARGS);
    
    if (token_count < 3) {
        return ERR_INVALID_REQUEST;
    }
    
    // Parse access type flag
    if (strcmp(tokens[0], "-R") == 0) {
        cmd->access_type = ACCESS_READ;
    } else if (strcmp(tokens[0], "-W") == 0) {
        cmd->access_type = ACCESS_WRITE;
    } else {
        return ERR_INVALID_REQUEST;
    }
    
    SAFE_STRNCPY(cmd->filename, tokens[1], sizeof(cmd->filename));
    SAFE_STRNCPY(cmd->target_user, tokens[2], sizeof(cmd->target_user));
    
    return ERR_OK;
}

/**
 * Parse REMACCESS command
 * Format: REMACCESS <filename> <username>
 */
static int parse_remaccess_command(const char *args, ParsedCommand *cmd) {
    cmd->type = CMD_REMACCESS;
    
    if (!args || strlen(args) == 0) {
        return ERR_INVALID_REQUEST;
    }
    
    char args_copy[MAX_COMMAND_LENGTH];
    SAFE_STRNCPY(args_copy, args, sizeof(args_copy));
    
    char *tokens[MAX_ARGS];
    int token_count = split_string(args_copy, ' ', tokens, MAX_ARGS);
    
    if (token_count < 2) {
        return ERR_INVALID_REQUEST;
    }
    
    SAFE_STRNCPY(cmd->filename, tokens[0], sizeof(cmd->filename));
    SAFE_STRNCPY(cmd->target_user, tokens[1], sizeof(cmd->target_user));
    
    return ERR_OK;
}

/**
 * Parse EXEC command
 * Format: EXEC <filename>
 */
static int parse_exec_command(const char *args, ParsedCommand *cmd) {
    cmd->type = CMD_EXEC;
    
    if (!args || strlen(args) == 0) {
        return ERR_INVALID_REQUEST;
    }
    
    SAFE_STRNCPY(cmd->filename, args, sizeof(cmd->filename));
    return ERR_OK;
}

/**
 * Main command parser
 */
int parse_command(const char *input, ParsedCommand *cmd) {
    if (!input || !cmd) {
        return ERR_INVALID_REQUEST;
    }
    
    // Initialize command structure
    memset(cmd, 0, sizeof(ParsedCommand));
    cmd->type = CMD_UNKNOWN;
    
    // Make a copy of input for parsing
    char input_copy[MAX_COMMAND_LENGTH];
    SAFE_STRNCPY(input_copy, input, sizeof(input_copy));
    trim_whitespace(input_copy);
    
    if (strlen(input_copy) == 0) {
        return ERR_INVALID_REQUEST;
    }
    
    // Extract command and arguments
    char *space = strchr(input_copy, ' ');
    char *command;
    char *args = NULL;
    
    if (space) {
        *space = '\0';
        command = input_copy;
        args = space + 1;
        trim_whitespace(args);
    } else {
        command = input_copy;
    }
    
    // Convert command to uppercase for case-insensitive comparison
    for (char *p = command; *p; p++) {
        *p = toupper((unsigned char)*p);
    }
    
    // Route to specific parser based on command
    if (strcmp(command, "VIEW") == 0) {
        return parse_view_command(args, cmd);
    } else if (strcmp(command, "READ") == 0) {
        return parse_read_command(args, cmd);
    } else if (strcmp(command, "CREATE") == 0) {
        return parse_create_command(args, cmd);
    } else if (strcmp(command, "WRITE") == 0) {
        return parse_write_command(args, cmd);
    } else if (strcmp(command, "DELETE") == 0) {
        return parse_delete_command(args, cmd);
    } else if (strcmp(command, "UNDO") == 0) {
        return parse_undo_command(args, cmd);
    } else if (strcmp(command, "INFO") == 0) {
        return parse_info_command(args, cmd);
    } else if (strcmp(command, "STREAM") == 0) {
        return parse_stream_command(args, cmd);
    } else if (strcmp(command, "LIST") == 0) {
        return parse_list_command(args, cmd);
    } else if (strcmp(command, "ADDACCESS") == 0) {
        return parse_addaccess_command(args, cmd);
    } else if (strcmp(command, "REMACCESS") == 0) {
        return parse_remaccess_command(args, cmd);
    } else if (strcmp(command, "EXEC") == 0) {
        return parse_exec_command(args, cmd);
    } else if (strcmp(command, "HELP") == 0 || strcmp(command, "?") == 0) {
        cmd->type = CMD_HELP;
        return ERR_OK;
    } else if (strcmp(command, "QUIT") == 0 || strcmp(command, "EXIT") == 0) {
        cmd->type = CMD_QUIT;
        return ERR_OK;
    } else {
        cmd->type = CMD_UNKNOWN;
        return ERR_INVALID_OPCODE;
    }
}

/**
 * Validate a parsed command
 */
int validate_command(const ParsedCommand *cmd) {
    if (!cmd) {
        return ERR_INVALID_REQUEST;
    }
    
    // Validate based on command type
    switch (cmd->type) {
        case CMD_VIEW:
        case CMD_LIST:
        case CMD_HELP:
        case CMD_QUIT:
            // No additional validation needed
            return ERR_OK;
            
        case CMD_READ:
        case CMD_CREATE:
        case CMD_DELETE:
        case CMD_UNDO:
        case CMD_INFO:
        case CMD_STREAM:
        case CMD_EXEC:
            // Require filename
            if (strlen(cmd->filename) == 0) {
                return ERR_INVALID_FILENAME;
            }
            return ERR_OK;
            
        case CMD_WRITE:
            // Require filename and valid sentence number
            if (strlen(cmd->filename) == 0) {
                return ERR_INVALID_FILENAME;
            }
            if (cmd->sentence_number < 0) {
                return ERR_INVALID_REQUEST;
            }
            return ERR_OK;
            
        case CMD_ADDACCESS:
        case CMD_REMACCESS:
            // Require filename and target user
            if (strlen(cmd->filename) == 0) {
                return ERR_INVALID_FILENAME;
            }
            if (strlen(cmd->target_user) == 0) {
                return ERR_INVALID_USER;
            }
            return ERR_OK;
            
        case CMD_UNKNOWN:
        default:
            return ERR_INVALID_OPCODE;
    }
}

/**
 * OSN Course Project - Distributed File System
 * Client Display Implementation
 * 
 * Formats and displays server responses and streamed content in user-friendly format.
 */

#include "../../include/basic.h"
#include "../../include/protocol.h"
#include "../../include/error.h"
#include "../../include/client.h"

// ANSI color codes for terminal output
#define COLOR_RESET   "\033[0m"
#define COLOR_RED     "\033[31m"
#define COLOR_GREEN   "\033[32m"
#define COLOR_YELLOW  "\033[33m"
#define COLOR_BLUE    "\033[34m"
#define COLOR_MAGENTA "\033[35m"
#define COLOR_CYAN    "\033[36m"
#define COLOR_BOLD    "\033[1m"

/**
 * Display error message to user
 */
void display_error(int error_code, const char *message) {
    printf("%s%sError [%d]:%s ", COLOR_BOLD, COLOR_RED, error_code, COLOR_RESET);
    
    if (message && strlen(message) > 0) {
        printf("%s\n", message);
    } else {
        printf("%s\n", error_string(error_code));
    }
}

/**
 * Display success message
 */
void display_success(const char *message) {
    printf("%s%s✓%s %s\n", COLOR_BOLD, COLOR_GREEN, COLOR_RESET, message);
}

/**
 * Display file list from VIEW command
 */
void display_file_list(const char *response, uint32_t flags) {
    if (!response || strlen(response) == 0) {
        printf("No files found.\n");
        return;
    }
    
    // Check if this is a detailed listing (-l flag)
    bool is_long = (flags & VIEW_FLAG_LONG) != 0;
    
    if (is_long) {
        // Display as table
        printf("\n");
        printf("%s%-40s %-8s %-8s %-20s %-15s%s\n", 
               COLOR_BOLD,
               "Filename", "Words", "Chars", "Last Access", "Owner",
               COLOR_RESET);
        printf("─────────────────────────────────────────────────────────────────────────────────────────────\n");
        
        // Parse and display file info - use strdup to avoid stack overflow
        char *response_copy = strdup(response);
        if (!response_copy) {
            printf("Error: Failed to allocate memory\n");
            return;
        }
        
        char *line = strtok(response_copy, "\n");
        while (line) {
            printf("%s\n", line);
            line = strtok(NULL, "\n");
        }
        free(response_copy);
    } else {
        // Simple listing
        printf("\n");
        char *response_copy = strdup(response);
        if (!response_copy) {
            printf("Error: Failed to allocate memory\n");
            return;
        }
        
        char *line = strtok(response_copy, "\n");
        while (line) {
            // Trim whitespace
            while (*line == ' ' || *line == '\t') line++;
            if (strlen(line) > 0) {
                printf("%s--> %s%s\n", COLOR_CYAN, COLOR_RESET, line);
            }
            line = strtok(NULL, "\n");
        }
        free(response_copy);
    }
    printf("\n");
}

/**
 * Display file content (from READ)
 */
void display_file_content(const char *content) {
    if (!content || strlen(content) == 0) {
        printf("(empty file)\n");
        return;
    }
    
    printf("\n");
    printf("%s", content);
    if (content[strlen(content) - 1] != '\n') {
        printf("\n");
    }
    printf("\n");
}

/**
 * Display file metadata (from INFO)
 */
void display_file_info(const char *info) {
    if (!info || strlen(info) == 0) {
        printf("No information available.\n");
        return;
    }
    
    printf("\n");
    printf("%s%sFile Information:%s\n", COLOR_BOLD, COLOR_BLUE, COLOR_RESET);
    printf("─────────────────────────────────────────────────────\n");
    
    // Parse and display info line by line - use strdup
    char *info_copy = strdup(info);
    if (!info_copy) {
        printf("Error: Failed to allocate memory\n");
        return;
    }
    
    char *line = strtok(info_copy, "\n");
    while (line) {
        // Trim leading whitespace
        while (*line == ' ' || *line == '\t') line++;
        
        if (strlen(line) > 0) {
            // Highlight key-value pairs
            char *colon = strchr(line, ':');
            if (colon) {
                *colon = '\0';
                printf("%s%s:%s%s\n", COLOR_BOLD, line, COLOR_RESET, colon + 1);
            } else {
                printf("%s\n", line);
            }
        }
        line = strtok(NULL, "\n");
    }
    
    free(info_copy);
    printf("\n");
}

/**
 * Display user list (from LIST)
 */
void display_user_list(const char *users) {
    if (!users || strlen(users) == 0) {
        printf("No users found.\n");
        return;
    }
    
    printf("\n");
    printf("%s%sRegistered Users:%s\n", COLOR_BOLD, COLOR_MAGENTA, COLOR_RESET);
    printf("─────────────────────────────────────────────────────\n");
    
    // Parse and display users - use strdup
    char *users_copy = strdup(users);
    if (!users_copy) {
        printf("Error: Failed to allocate memory\n");
        return;
    }
    
    char *line = strtok(users_copy, "\n");
    int count = 0;
    while (line) {
        // Trim whitespace
        while (*line == ' ' || *line == '\t') line++;
        if (strlen(line) > 0) {
            printf("%s--> %s%s\n", COLOR_CYAN, COLOR_RESET, line);
            count++;
        }
        line = strtok(NULL, "\n");
    }
    
    free(users_copy);
    
    printf("\n%sTotal: %d user%s%s\n\n", 
           COLOR_BOLD, count, (count != 1) ? "s" : "", COLOR_RESET);
}

/**
 * Display help message with available commands
 */
void display_help(void) {
    printf("\n");
    printf("%s%s═══════════════════════════════════════════════════════════════════════%s\n", 
           COLOR_BOLD, COLOR_BLUE, COLOR_RESET);
    printf("%s%s                    DISTRIBUTED FILE SYSTEM - HELP                     %s\n", 
           COLOR_BOLD, COLOR_BLUE, COLOR_RESET);
    printf("%s%s═══════════════════════════════════════════════════════════════════════%s\n\n", 
           COLOR_BOLD, COLOR_BLUE, COLOR_RESET);
    
    printf("%s%sFile Operations:%s\n", COLOR_BOLD, COLOR_YELLOW, COLOR_RESET);
    printf("  %sVIEW%s [-a] [-l]           List files (use -a for all, -l for details)\n", COLOR_BOLD, COLOR_RESET);
    printf("  %sREAD%s <filename>          Read and display file content\n", COLOR_BOLD, COLOR_RESET);
    printf("  %sCREATE%s <filename>        Create a new empty file\n", COLOR_BOLD, COLOR_RESET);
    printf("  %sWRITE%s <filename> <sent#> Write to file (interactive mode)\n", COLOR_BOLD, COLOR_RESET);
    printf("  %sDELETE%s <filename>        Delete a file\n", COLOR_BOLD, COLOR_RESET);
    printf("  %sUNDO%s <filename>          Undo last change to file\n", COLOR_BOLD, COLOR_RESET);
    printf("  %sINFO%s <filename>          Display file metadata\n", COLOR_BOLD, COLOR_RESET);
    printf("  %sSTREAM%s <filename>        Stream file content word-by-word\n", COLOR_BOLD, COLOR_RESET);
    printf("\n");
    
    printf("%s%sAccess Control:%s\n", COLOR_BOLD, COLOR_YELLOW, COLOR_RESET);
    printf("  %sLIST%s                     List all registered users\n", COLOR_BOLD, COLOR_RESET);
    printf("  %sADDACCESS%s -R <file> <user>  Grant read access\n", COLOR_BOLD, COLOR_RESET);
    printf("  %sADDACCESS%s -W <file> <user>  Grant write access\n", COLOR_BOLD, COLOR_RESET);
    printf("  %sREMACCESS%s <file> <user>     Remove access\n", COLOR_BOLD, COLOR_RESET);
    printf("  %sADDOWNER%s <file> <user>     Promote user to owner\n", COLOR_BOLD, COLOR_RESET);
    printf("  %sREMOWNER%s <file> <user>     Remove user from owners\n", COLOR_BOLD, COLOR_RESET);
    printf("\n");
    
    printf("%s%sExecution:%s\n", COLOR_BOLD, COLOR_YELLOW, COLOR_RESET);
    printf("  %sEXEC%s <filename>          Execute file as shell commands\n", COLOR_BOLD, COLOR_RESET);
    printf("\n");
    
    printf("%s%sOther Commands:%s\n", COLOR_BOLD, COLOR_YELLOW, COLOR_RESET);
    printf("  %sHELP%s                     Display this help message\n", COLOR_BOLD, COLOR_RESET);
    printf("  %sQUIT%s                     Exit the client\n", COLOR_BOLD, COLOR_RESET);
    printf("\n");
    
    printf("%s%sExamples:%s\n", COLOR_BOLD, COLOR_YELLOW, COLOR_RESET);
    printf("  VIEW -al                  # List all files with details\n");
    printf("  READ document.txt         # Read a file\n");
    printf("  CREATE newfile.txt        # Create a new file\n");
    printf("  WRITE notes.txt 0         # Write to first sentence\n");
    printf("  ADDACCESS -W doc.txt bob  # Give bob write access to doc.txt\n");
    printf("  EXEC script.sh            # Execute shell script\n");
    printf("\n");
    
    printf("%s%sWrite Command Format:%s\n", COLOR_BOLD, COLOR_YELLOW, COLOR_RESET);
    printf("  After entering WRITE command, you'll enter interactive mode:\n");
    printf("    Client: <word_index> <content>\n");
    printf("    Client: <word_index> <content>\n");
    printf("    Client: ETIRW  # Type this to finish writing\n");
    printf("\n");
}

/**
 * Display welcome banner
 */
void display_welcome(void) {
    printf("\n");
    printf("%s%s╔═══════════════════════════════════════════════════════════════════╗%s\n", 
           COLOR_BOLD, COLOR_CYAN, COLOR_RESET);
    printf("%s%s║                                                                   ║%s\n", 
           COLOR_BOLD, COLOR_CYAN, COLOR_RESET);
    printf("%s%s║          DISTRIBUTED FILE SYSTEM - CLIENT v%-5s              ║%s\n", 
           COLOR_BOLD, COLOR_CYAN, CLIENT_VERSION, COLOR_RESET);
    printf("%s%s║                                                                   ║%s\n", 
           COLOR_BOLD, COLOR_CYAN, COLOR_RESET);
    printf("%s%s║             OSN Course Project - Summon The Drop                 ║%s\n", 
           COLOR_BOLD, COLOR_CYAN, COLOR_RESET);
    printf("%s%s║                                                                   ║%s\n", 
           COLOR_BOLD, COLOR_CYAN, COLOR_RESET);
    printf("%s%s╚═══════════════════════════════════════════════════════════════════╝%s\n", 
           COLOR_BOLD, COLOR_CYAN, COLOR_RESET);
    printf("\n");
}

/**
 * Display prompt for user input
 */
void display_prompt(const char *username) {
    printf("%s%s@dfs>%s ", COLOR_BOLD, username, COLOR_RESET);
    fflush(stdout);
}

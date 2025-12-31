// implements file operations (CREATE, READ, WRITE, DELETE) with text parsing into sentences and words

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <errno.h>
#include <ctype.h>
#include <time.h>
#include "ss_operations.h"
#include "ss_logger.h"
#include "ss_persistence.h"
#include "../../include/error.h"

#define BUFFER_SIZE 4096
#define MAX_PATH_LENGTH 256
#define MAX_WORDS_PER_SENTENCE 10000
#define MAX_SENTENCES 10000
#define MAX_WRITE_LINE 4096

// External reference to global config from storage_server.c
typedef struct {
    char ip_address[16];
    int nm_port;
    int client_port;
    char storage_path[4096];
    int nm_listener_socket;
    int client_listener_socket;
} StorageServerConfig;

extern StorageServerConfig g_config;

// External functions from ss_lock.c
extern void ss_lock_init(void);
extern int ss_lock_acquire(const char *filename, int sentence_index, int client_id, int num_sentences);
extern int ss_lock_release(const char *filename, int sentence_index, int client_id);
extern int ss_lock_is_locked(const char *filename, int sentence_index);
extern void ss_lock_cleanup_file(const char *filename);
extern void ss_lock_update_sentence_count(const char *filename, int num_sentences);

// External functions from ss_undo.c
extern void ss_undo_init(void);
extern int ss_undo_save_state(const char *filename, const char *content, size_t content_size);
extern int ss_undo_restore_state(const char *filename, char **content, size_t *content_size);
extern int ss_undo_has_state(const char *filename);
extern void ss_undo_cleanup_file(const char *filename);

// Structure to represent a word
typedef struct {
    char *text;
    int length;
} Word;

// Structure to represent a sentence
typedef struct {
    Word *words;
    int word_count;
    int capacity;
    char delimiter;  // '.', '!', or '?'
} Sentence;

// Structure to represent a parsed file
typedef struct {
    Sentence *sentences;
    int sentence_count;
    int capacity;
} ParsedFile;

typedef struct {
    int word_index;
    char *content;
} PendingWriteOp;

static int load_file_content(const char *filepath, char **out_content, long *out_size) {
    if (!filepath || !out_content || !out_size) {
        return ERR_INVALID_REQUEST;
    }

    FILE *file = fopen(filepath, "rb");
    if (!file) {
        if (errno == ENOENT) {
            return ERR_FILE_NOT_FOUND;
        }
        return ERR_INTERNAL_ERROR;
    }

    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return ERR_INTERNAL_ERROR;
    }

    long file_size = ftell(file);
    if (file_size < 0) {
        fclose(file);
        return ERR_INTERNAL_ERROR;
    }
    rewind(file);

    char *buffer = malloc(file_size + 1);
    if (!buffer) {
        fclose(file);
        return ERR_MEMORY_ERROR;
    }

    size_t bytes_read = fread(buffer, 1, file_size, file);
    fclose(file);
    buffer[bytes_read] = '\0';

    *out_content = buffer;
    *out_size = (long)bytes_read;
    return ERR_OK;
}

static char* sentence_to_string(const Sentence *sent) {
    if (!sent) {
        return NULL;
    }

    size_t total = 0;
    for (int i = 0; i < sent->word_count; i++) {
        total += sent->words[i].length;
        if (i < sent->word_count - 1) {
            total += 1; // space between words
        }
    }
    if (sent->delimiter) {
        total += 1;
    }

    char *buffer = malloc(total + 1);
    if (!buffer) {
        return NULL;
    }

    size_t pos = 0;
    for (int i = 0; i < sent->word_count; i++) {
        memcpy(buffer + pos, sent->words[i].text, sent->words[i].length);
        pos += sent->words[i].length;
        if (i < sent->word_count - 1) {
            buffer[pos++] = ' ';
        }
    }
    if (sent->delimiter) {
        buffer[pos++] = sent->delimiter;
    }
    buffer[pos] = '\0';
    return buffer;
}

static int find_sentence_index_by_signature(ParsedFile *pf, const char *signature) {
    if (!pf || !signature) {
        return -1;
    }

    for (int i = 0; i < pf->sentence_count; i++) {
        char *candidate = sentence_to_string(&pf->sentences[i]);
        if (!candidate) {
            continue;
        }
        int match = strcmp(candidate, signature) == 0;
        free(candidate);
        if (match) {
            return i;
        }
    }

    return -1;
}

// Receive a single newline-terminated line from client
static ssize_t recv_line(int sock, char *buffer, size_t max_len) {
    size_t pos = 0;
    while (pos < max_len - 1) {
        char c;
        ssize_t bytes = recv(sock, &c, 1, 0);
        if (bytes <= 0) {
            return -1;
        }
        if (c == '\n') {
            break;
        }
        buffer[pos++] = c;
    }
    buffer[pos] = '\0';
    return (ssize_t)pos;
}

// Check if character is a sentence delimiter
static int is_sentence_delimiter(char c) {
    return (c == '.' || c == '!' || c == '?');
}

// Create a new parsed file structure
static ParsedFile* create_parsed_file(void) {
    ParsedFile *pf = calloc(1, sizeof(ParsedFile));
    if (!pf) return NULL;
    
    pf->capacity = 16;
    pf->sentences = calloc(pf->capacity, sizeof(Sentence));
    if (!pf->sentences) {
        free(pf);
        return NULL;
    }
    
    return pf;
}

// Free a parsed file structure
static void free_parsed_file(ParsedFile *pf) {
    if (!pf) return;
    
    for (int i = 0; i < pf->sentence_count; i++) {
        for (int j = 0; j < pf->sentences[i].word_count; j++) {
            free(pf->sentences[i].words[j].text);
        }
        free(pf->sentences[i].words);
    }
    
    free(pf->sentences);
    free(pf);
}

// Parse file content into sentences and words
static ParsedFile* parse_content(const char *content, size_t content_len) {
    ParsedFile *pf = create_parsed_file();
    if (!pf) return NULL;
    
    if (content_len == 0) {
        return pf;  // Empty file
    }
    
    // Current sentence
    Sentence *curr_sent = &pf->sentences[0];
    curr_sent->capacity = 16;
    curr_sent->words = calloc(curr_sent->capacity, sizeof(Word));
    curr_sent->word_count = 0;
    curr_sent->delimiter = 0;
    pf->sentence_count = 1;
    
    char word_buffer[4096];
    int word_len = 0;
    
    for (size_t i = 0; i < content_len; i++) {
        char c = content[i];
        
        // Check for sentence delimiter
        if (is_sentence_delimiter(c)) {
            // Save current word if any
            if (word_len > 0) {
                if (curr_sent->word_count >= curr_sent->capacity) {
                    curr_sent->capacity *= 2;
                    curr_sent->words = realloc(curr_sent->words, 
                                              curr_sent->capacity * sizeof(Word));
                }
                
                curr_sent->words[curr_sent->word_count].text = strndup(word_buffer, word_len);
                curr_sent->words[curr_sent->word_count].length = word_len;
                curr_sent->word_count++;
                word_len = 0;
            }
            
            // Set delimiter for current sentence
            curr_sent->delimiter = c;
            
            // Start new sentence if there's more content
            if (i + 1 < content_len) {
                pf->sentence_count++;
                if (pf->sentence_count > pf->capacity) {
                    pf->capacity *= 2;
                    pf->sentences = realloc(pf->sentences, pf->capacity * sizeof(Sentence));
                }
                
                curr_sent = &pf->sentences[pf->sentence_count - 1];
                curr_sent->capacity = 16;
                curr_sent->words = calloc(curr_sent->capacity, sizeof(Word));
                curr_sent->word_count = 0;
                curr_sent->delimiter = 0;
            }
        }
        // Handle spaces - word delimiters
        else if (isspace(c)) {
            if (word_len > 0) {
                if (curr_sent->word_count >= curr_sent->capacity) {
                    curr_sent->capacity *= 2;
                    curr_sent->words = realloc(curr_sent->words, 
                                              curr_sent->capacity * sizeof(Word));
                }
                
                curr_sent->words[curr_sent->word_count].text = strndup(word_buffer, word_len);
                curr_sent->words[curr_sent->word_count].length = word_len;
                curr_sent->word_count++;
                word_len = 0;
            }
        }
        // Regular character
        else {
            if (word_len < sizeof(word_buffer) - 1) {
                word_buffer[word_len++] = c;
            }
        }
    }
    
    // Handle last word if no delimiter at end
    if (word_len > 0) {
        if (curr_sent->word_count >= curr_sent->capacity) {
            curr_sent->capacity *= 2;
            curr_sent->words = realloc(curr_sent->words, curr_sent->capacity * sizeof(Word));
        }
        
        curr_sent->words[curr_sent->word_count].text = strndup(word_buffer, word_len);
        curr_sent->words[curr_sent->word_count].length = word_len;
        curr_sent->word_count++;
    }
    
    return pf;
}

// Convert parsed file back to string
static char* serialize_parsed_file(ParsedFile *pf, size_t *out_len) {
    // Calculate required size
    size_t total_size = 0;
    for (int i = 0; i < pf->sentence_count; i++) {
        for (int j = 0; j < pf->sentences[i].word_count; j++) {
            total_size += pf->sentences[i].words[j].length;
            if (j < pf->sentences[i].word_count - 1) {
                total_size++;  // Space between words
            }
        }
        if (pf->sentences[i].delimiter) {
            total_size++;  // Delimiter
        }
        if (i < pf->sentence_count - 1) {
            total_size++;  // Space between sentences
        }
    }
    
    char *result = malloc(total_size + 1);
    if (!result) return NULL;
    
    size_t pos = 0;
    for (int i = 0; i < pf->sentence_count; i++) {
        for (int j = 0; j < pf->sentences[i].word_count; j++) {
            memcpy(result + pos, pf->sentences[i].words[j].text, 
                   pf->sentences[i].words[j].length);
            pos += pf->sentences[i].words[j].length;
            
            if (j < pf->sentences[i].word_count - 1) {
                result[pos++] = ' ';
            }
        }
        
        if (pf->sentences[i].delimiter) {
            result[pos++] = pf->sentences[i].delimiter;
        }
        
        if (i < pf->sentence_count - 1) {
            result[pos++] = ' ';
        }
    }
    
    result[pos] = '\0';
    *out_len = pos;
    return result;
}

// Insert word at position, splitting on delimiters
static int insert_word_in_sentence(Sentence *sent, int word_index, const char *content) {
    if (!sent || !content) {
        return -1;
    }

    if (word_index < 0 || word_index > sent->word_count) {
        return -1;
    }

    size_t content_len = strlen(content);
    if (content_len == 0) {
        return 0;
    }

    char word_buffer[4096];
    int word_len = 0;
    int new_word_capacity = 8;
    int new_word_count = 0;
    Word *new_words = calloc(new_word_capacity, sizeof(Word));
    if (!new_words) {
        return -1;
    }

#define ENSURE_NEW_WORD_CAPACITY() \
    do { \
        if (new_word_count >= new_word_capacity) { \
            new_word_capacity *= 2; \
            Word *tmp = realloc(new_words, new_word_capacity * sizeof(Word)); \
            if (!tmp) { \
                for (int _k = 0; _k < new_word_count; _k++) { \
                    free(new_words[_k].text); \
                } \
                free(new_words); \
                return -1; \
            } \
            new_words = tmp; \
        } \
    } while (0)

    for (size_t i = 0; i <= content_len; i++) {
        char c = (i < content_len) ? content[i] : '\0';
        int is_delim = is_sentence_delimiter(c);
        int is_space = isspace((unsigned char)c);

        if (c == '\0' || is_delim || is_space) {
            if (word_len > 0) {
                ENSURE_NEW_WORD_CAPACITY();
                new_words[new_word_count].text = strndup(word_buffer, word_len);
                new_words[new_word_count].length = word_len;
                new_word_count++;
                word_len = 0;
            }

            if (is_delim) {
                ENSURE_NEW_WORD_CAPACITY();
                char *delim_word = malloc(2);
                if (!delim_word) {
                    for (int _k = 0; _k < new_word_count; _k++) {
                        free(new_words[_k].text);
                    }
                    free(new_words);
                    return -1;
                }
                delim_word[0] = c;
                delim_word[1] = '\0';
                new_words[new_word_count].text = delim_word;
                new_words[new_word_count].length = 1;
                new_word_count++;
            }

            continue;
        }

        if (word_len < (int)sizeof(word_buffer) - 1) {
            word_buffer[word_len++] = c;
        }
    }

    if (new_word_count == 0) {
        free(new_words);
        return 0;
    }

    while (sent->word_count + new_word_count > sent->capacity) {
        sent->capacity *= 2;
        sent->words = realloc(sent->words, sent->capacity * sizeof(Word));
    }

    memmove(&sent->words[word_index + new_word_count],
            &sent->words[word_index],
            (sent->word_count - word_index) * sizeof(Word));

    for (int i = 0; i < new_word_count; i++) {
        sent->words[word_index + i] = new_words[i];
    }

    sent->word_count += new_word_count;
    free(new_words);
    return new_word_count;

#undef ENSURE_NEW_WORD_CAPACITY
}

// Split sentence on delimiter markers
static void split_sentence_on_delimiters(ParsedFile *pf, int start_index) {
    if (!pf || start_index < 0 || start_index >= pf->sentence_count) {
        return;
    }

    for (int idx = start_index; idx < pf->sentence_count; idx++) {
        int split_performed = 0;

        Sentence *sent = &pf->sentences[idx];
        for (int i = 0; i < sent->word_count; i++) {
            if (sent->words[i].length == 1 &&
                is_sentence_delimiter(sent->words[i].text[0])) {

                char delim = sent->words[i].text[0];
                int trailing_words = sent->word_count - (i + 1);
                Sentence tail;
                memset(&tail, 0, sizeof(Sentence));

                if (trailing_words > 0) {
                    tail.word_count = trailing_words;
                    tail.capacity = tail.word_count + 16;
                    tail.words = calloc(tail.capacity, sizeof(Word));
                    if (!tail.words) {
                        ss_log_error("WRITE operation", "Failed to allocate memory while splitting sentences");
                        return;
                    }

                    for (int j = 0; j < tail.word_count; j++) {
                        tail.words[j] = sent->words[i + 1 + j];
                    }
                }

                free(sent->words[i].text);
                sent->word_count = i;
                sent->delimiter = delim;

                if (trailing_words > 0) {
                    if (pf->sentence_count >= pf->capacity) {
                        pf->capacity *= 2;
                        pf->sentences = realloc(pf->sentences, pf->capacity * sizeof(Sentence));
                    }

                    for (int j = pf->sentence_count; j > idx + 1; j--) {
                        pf->sentences[j] = pf->sentences[j - 1];
                    }

                    pf->sentences[idx + 1] = tail;
                    pf->sentence_count++;
                }

                split_performed = 1;
                break;
            }
        }

        if (!split_performed) {
            break;
        }
    }
}

// READ operation - Storage server reads file and sends all data to client
// Parameters:
//   - client_socket: Socket connected to the client
//   - filename: Name of the file to read
// Returns: 0 on success, -1 on failure
int ss_handle_read_operation(int client_socket, const char* filename) {
    char filepath[MAX_PATH_LENGTH];
    char buffer[BUFFER_SIZE];
    FILE* file = NULL;
    size_t bytes_read;
    ssize_t bytes_sent;
    long file_size;
    int result = 0;
    
    ss_log_info("READ operation started for file: %s", filename);
    
    // Build full file path
    snprintf(filepath, sizeof(filepath), "%s/%s", g_config.storage_path, filename);
    ss_log_debug("Full file path: %s", filepath);
    
    // Check if file exists and get file size
    struct stat file_stat;
    if (stat(filepath, &file_stat) != 0) {
        ss_log_error("READ operation", "File not found or cannot access");
        
        // Send error message to client
        const char* error_msg = "ERROR:FILE_NOT_FOUND";
        send(client_socket, error_msg, strlen(error_msg), 0);
        return -1;
    }
    
    file_size = file_stat.st_size;
    ss_log_info("File size: %ld bytes", file_size);
    
    // Open the file for reading
    file = fopen(filepath, "rb");
    if (file == NULL) {
        ss_log_error("READ operation", "Failed to open file");
        
        // Send error message to client
        const char* error_msg = "ERROR:CANNOT_OPEN_FILE";
        send(client_socket, error_msg, strlen(error_msg), 0);
        return -1;
    }
    
    // Send file size to client first (for client to know how much data to expect)
    char size_msg[64];
    snprintf(size_msg, sizeof(size_msg), "SIZE:%ld\n", file_size);
    bytes_sent = send(client_socket, size_msg, strlen(size_msg), 0);
    if (bytes_sent <= 0) {
        ss_log_error("READ operation", "Failed to send file size");
        fclose(file);
        return -1;
    }
    
    ss_log_info("Sent file size to client: %ld bytes", file_size);
    
    // Give client a moment to process the size
    sleep(1); // 1 second delay
    
    // Read file and send data to client in chunks
    long total_bytes_sent = 0;
    while ((bytes_read = fread(buffer, 1, BUFFER_SIZE, file)) > 0) {
        // Send this chunk to client
        size_t bytes_to_send = bytes_read;
        size_t total_sent = 0;
        
        while (total_sent < bytes_to_send) {
            bytes_sent = send(client_socket, buffer + total_sent, 
                            bytes_to_send - total_sent, 0);
            
            if (bytes_sent <= 0) {
                ss_log_error("READ operation", "Failed to send data chunk");
                fclose(file);
                return -1;
            }
            
            total_sent += bytes_sent;
            total_bytes_sent += bytes_sent;
        }
        
        ss_log_debug("Sent %zu bytes (total: %ld/%ld)", bytes_read, 
                    total_bytes_sent, file_size);
    }
    
    // Check for read errors
    if (ferror(file)) {
        ss_log_error("READ operation", "Error reading file");
        result = -1;
    } else {
        ss_log_info("Successfully sent all %ld bytes to client", total_bytes_sent);
        
        // Give client time to receive all data
        sleep(1); // 1 second delay
        
        // Send completion message
        const char* success_msg = "\nEND_OF_FILE";
        bytes_sent = send(client_socket, success_msg, strlen(success_msg), 0);
        if (bytes_sent > 0) {
            ss_log_info("READ operation completed successfully");
            result = 0;
        } else {
            ss_log_warning("Could not send completion message");
            result = 0; // Still consider it success if data was sent
        }
    }
    
    fclose(file);
    
    // Connection will be maintained until this function returns
    // Then the calling thread will close the connection
    return result;
}

// CREATE operation - Storage server creates an empty file
// Parameters:
//   - client_socket: Socket connected to the client (-1 if called from NS command)
//   - filename: Name of the file to create
// Returns: 0 on success, error code on failure
int ss_handle_create_operation(int client_socket, const char* filename) {
    char filepath[MAX_PATH_LENGTH];
    FILE* file = NULL;
    
    ss_log_info("CREATE operation started for file: %s", filename);
    
    // Build full file path
    snprintf(filepath, sizeof(filepath), "%s/%s", g_config.storage_path, filename);
    ss_log_debug("Full file path: %s", filepath);
    
    // Check if file already exists
    struct stat file_stat;
    if (stat(filepath, &file_stat) == 0) {
        ss_log_error("CREATE operation", "File already exists");
        
        // Send error message to client if this is a client connection
        if (client_socket >= 0) {
            const char* error_msg = "ERROR:FILE_ALREADY_EXISTS";
            send(client_socket, error_msg, strlen(error_msg), 0);
        }
        return ERR_FILE_EXISTS;
    }
    
    // Create the empty file
    file = fopen(filepath, "w");
    if (file == NULL) {
        char error_msg[512];
        snprintf(error_msg, sizeof(error_msg), "Failed to create file: %s", strerror(errno));
        ss_log_error("CREATE operation", error_msg);
        
        // Send error message to client if this is a client connection
        if (client_socket >= 0) {
            const char* client_error = "ERROR:CANNOT_CREATE_FILE";
            send(client_socket, client_error, strlen(client_error), 0);
        }
        return ERR_INTERNAL_ERROR;
    }
    
    ss_log_info("Empty file created successfully: %s", filepath);
    
    // Close the file immediately since we're creating an empty file
    fclose(file);
    
    // Send success message to client if this is a client connection
    if (client_socket >= 0) {
        const char* success_msg = "SUCCESS:FILE_CREATED";
        send(client_socket, success_msg, strlen(success_msg), 0);
    }
    
    if (ss_persistence_snapshot_file(filename) != ERR_OK) {
        ss_log_warning("CREATE operation", "Failed to snapshot %s", filename);
    }

    ss_log_info("CREATE operation completed successfully");
    return ERR_OK;
}

// DELETE operation - Storage server deletes a file
int ss_handle_delete_operation(int client_socket, const char* filename) {
    char filepath[MAX_PATH_LENGTH];
    
    ss_log_info("DELETE operation started for file: %s", filename);
    
    // Build full file path
    snprintf(filepath, sizeof(filepath), "%s/%s", g_config.storage_path, filename);
    ss_log_debug("Full file path: %s", filepath);
    
    // Check if file exists
    struct stat file_stat;
    if (stat(filepath, &file_stat) != 0) {
        ss_log_error("DELETE operation", "File not found");
        if (client_socket >= 0) {
            const char* error_msg = "ERROR:FILE_NOT_FOUND";
            send(client_socket, error_msg, strlen(error_msg), 0);
        }
        return ERR_FILE_NOT_FOUND;
    }
    
    // Delete the file
    if (unlink(filepath) != 0) {
        char error_msg[512];
        snprintf(error_msg, sizeof(error_msg), "Failed to delete file: %s", strerror(errno));
        ss_log_error("DELETE operation", error_msg);
        if (client_socket >= 0) {
            const char* client_error = "ERROR:CANNOT_DELETE_FILE";
            send(client_socket, client_error, strlen(client_error), 0);
        }
        return ERR_INTERNAL_ERROR;
    }
    
    ss_log_info("File deleted successfully: %s", filepath);

    // Drop any cached undo state for this file
    ss_undo_cleanup_file(filename);

    if (ss_persistence_remove_backup(filename) != ERR_OK) {
        ss_log_warning("DELETE operation", "Failed to remove backup for %s", filename);
    }
    
    if (client_socket >= 0) {
        const char* success_msg = "SUCCESS:FILE_DELETED";
        send(client_socket, success_msg, strlen(success_msg), 0);
    }
    
    ss_log_info("DELETE operation completed successfully");
    return ERR_OK;
}

// WRITE operation - Handles word-level editing with sentence splitting
int ss_handle_write_operation(int client_socket, const char* filename) {
    char filepath[MAX_PATH_LENGTH];
    char line_buffer[MAX_WRITE_LINE];
    PendingWriteOp *ops = NULL;
    int ops_count = 0;
    int ops_capacity = 0;
    int sentence_number = -1;
    int lock_held = 0;
    char *content = NULL;
    long file_size = 0;
    ParsedFile *pf = NULL;
    char *sentence_signature = NULL;
    int write_result = ERR_OK;

    ss_log_info("WRITE operation started for file: %s", filename);

    // Build full file path
    snprintf(filepath, sizeof(filepath), "%s/%s", g_config.storage_path, filename);

    // Check if file exists
    struct stat file_stat;
    if (stat(filepath, &file_stat) != 0) {
        ss_log_error("WRITE operation", "File not found");
        const char* error_msg = "ERROR:FILE_NOT_FOUND";
        send(client_socket, error_msg, strlen(error_msg), 0);
        return ERR_FILE_NOT_FOUND;
    }

    // Expect lock request line: LOCK <sentence_number>
    if (recv_line(client_socket, line_buffer, sizeof(line_buffer)) <= 0) {
        ss_log_error("WRITE operation", "Failed to receive lock request");
        const char* error_msg = "ERROR:NETWORK_ERROR";
        send(client_socket, error_msg, strlen(error_msg), 0);
        return ERR_NETWORK_ERROR;
    }

    char command[16];
    if (sscanf(line_buffer, "%15s %d", command, &sentence_number) != 2 || strcmp(command, "LOCK") != 0) {
        ss_log_error("WRITE operation", "Invalid lock request format");
        const char* error_msg = "ERROR:INVALID_FORMAT";
        send(client_socket, error_msg, strlen(error_msg), 0);
        return ERR_INVALID_REQUEST;
    }

    // Attempt to acquire lock before reading file content
    int lock_status = ss_lock_acquire(filename, sentence_number, client_socket, sentence_number + 1);
    if (lock_status == ERR_ALREADY_LOCKED) {
        ss_log_warning("WRITE operation", "Sentence %d in %s already locked", sentence_number, filename);
        const char *locked_msg = "Locked!";
        send(client_socket, locked_msg, strlen(locked_msg), 0);
        return ERR_FILE_LOCKED;
    } else if (lock_status != ERR_OK) {
        ss_log_error("WRITE operation", "Failed to acquire lock due to internal error");
        const char* error_msg = "ERROR:SENTENCE_LOCK_FAILED";
        send(client_socket, error_msg, strlen(error_msg), 0);
        return ERR_LOCK_FAILED;
    }
    lock_held = 1;

    const char *lock_ack = "LOCKED\n";
    send(client_socket, lock_ack, strlen(lock_ack), 0);

    // Read current file content (while lock is held)
    int load_rc = load_file_content(filepath, &content, &file_size);
    if (load_rc != ERR_OK) {
        char err_buf[128];
        snprintf(err_buf, sizeof(err_buf), "Cannot open file for reading (%d)", load_rc);
        ss_log_error("WRITE operation", err_buf);
        const char* error_msg = "ERROR:CANNOT_OPEN_FILE";
        send(client_socket, error_msg, strlen(error_msg), 0);
        if (lock_held) {
            ss_lock_release(filename, sentence_number, client_socket);
        }
        return load_rc;
    }

    // Parse file into sentences/words
    pf = parse_content(content, file_size);
    free(content);
    content = NULL;
    
    if (!pf) {
        const char* error_msg = "ERROR:PARSE_FAILED";
        send(client_socket, error_msg, strlen(error_msg), 0);
        if (lock_held) {
            ss_lock_release(filename, sentence_number, client_socket);
        }
        return ERR_INTERNAL_ERROR;
    }
    
    // Validate sentence number now that we know sentence count
    if (sentence_number < 0 || sentence_number > pf->sentence_count) {
        char err_buf[256];
        snprintf(err_buf, sizeof(err_buf), "Sentence index %d out of range (0-%d)",
                 sentence_number, pf->sentence_count);
        ss_log_error("WRITE operation", err_buf);
        free_parsed_file(pf);
        const char* error_msg = "ERROR:SENTENCE_INDEX_OUT_OF_RANGE";
        send(client_socket, error_msg, strlen(error_msg), 0);
        if (lock_held) {
            ss_lock_release(filename, sentence_number, client_socket);
        }
        return ERR_INVALID_REQUEST;
    }
    
    if (sentence_number < pf->sentence_count) {
        sentence_signature = sentence_to_string(&pf->sentences[sentence_number]);
    }

    free_parsed_file(pf);
    pf = NULL;
    
    // Receive operations until ETIRW
    while (1) {
        ssize_t len = recv_line(client_socket, line_buffer, sizeof(line_buffer));
        if (len < 0) {
            ss_log_error("WRITE operation", "Client disconnected during write");
            if (ops) {
                for (int i = 0; i < ops_count; i++) {
                    free(ops[i].content);
                }
                free(ops);
            }
            if (lock_held) {
                ss_lock_release(filename, sentence_number, client_socket);
            }
            free_parsed_file(pf);
            if (sentence_signature) {
                free(sentence_signature);
            }
            return ERR_NETWORK_ERROR;
        }

        if (strcmp(line_buffer, "ETIRW") == 0) {
            break;
        }

        char *space = strchr(line_buffer, ' ');
        if (!space) {
            ss_log_warning("Invalid operation format: %s", line_buffer);
            continue;
        }

        *space = '\0';
        int word_index = atoi(line_buffer);
        char *word_content = space + 1;
        if (*word_content == '\0') {
            ss_log_warning("Empty content provided for word index %d", word_index);
            continue;
        }

        if (ops_count >= ops_capacity) {
            int new_cap = ops_capacity == 0 ? 8 : ops_capacity * 2;
            PendingWriteOp *tmp = realloc(ops, new_cap * sizeof(PendingWriteOp));
            if (!tmp) {
                ss_log_error("WRITE operation", "Failed to allocate memory for operations");
                continue;
            }
            ops = tmp;
            ops_capacity = new_cap;
        }

        ops[ops_count].word_index = word_index;
        ops[ops_count].content = strdup(word_content);
        if (!ops[ops_count].content) {
            ss_log_error("WRITE operation", "Failed to duplicate content string");
            continue;
        }
        ops_count++;
    }

    if (ops_count == 0) {
        ss_log_warning("WRITE operation", "No write operations provided before ETIRW");
        const char* error_msg = "ERROR:NO_WRITE_OPERATIONS";
        send(client_socket, error_msg, strlen(error_msg), 0);
        if (lock_held) {
            ss_lock_release(filename, sentence_number, client_socket);
        }
        if (ops) {
            for (int i = 0; i < ops_count; i++) {
                free(ops[i].content);
            }
            free(ops);
        }
        if (sentence_signature) {
            free(sentence_signature);
        }
        return ERR_INVALID_REQUEST;
    }

    // Reload latest file content to merge concurrent writes
    load_rc = load_file_content(filepath, &content, &file_size);
    if (load_rc != ERR_OK) {
        char err_buf[128];
        snprintf(err_buf, sizeof(err_buf), "Failed to reload file for commit (%d)", load_rc);
        ss_log_error("WRITE operation", err_buf);
        const char* error_msg = "ERROR:CANNOT_OPEN_FILE";
        send(client_socket, error_msg, strlen(error_msg), 0);
        write_result = load_rc;
        goto write_cleanup;
    }

    pf = parse_content(content, file_size);
    if (!pf) {
        free(content);
        content = NULL;
        const char* error_msg = "ERROR:PARSE_FAILED";
        send(client_socket, error_msg, strlen(error_msg), 0);
        write_result = ERR_INTERNAL_ERROR;
        goto write_cleanup;
    }

    if (ss_undo_save_state(filename, content, file_size) != 0) {
        ss_log_warning("WRITE operation", "Failed to snapshot latest state for undo (%s)", filename);
    }

    free(content);
    content = NULL;

    int target_index = sentence_number;
    if (sentence_signature) {
        int found = find_sentence_index_by_signature(pf, sentence_signature);
        if (found >= 0) {
            target_index = found;
        } else if (target_index >= pf->sentence_count) {
            target_index = pf->sentence_count > 0 ? pf->sentence_count - 1 : 0;
        }
    } else if (target_index > pf->sentence_count) {
        target_index = pf->sentence_count;
    }

    if (target_index < 0) {
        target_index = 0;
    }

    if (target_index >= pf->sentence_count) {
        if (pf->sentence_count >= pf->capacity) {
            pf->capacity *= 2;
            pf->sentences = realloc(pf->sentences, pf->capacity * sizeof(Sentence));
        }
        Sentence *new_sent = &pf->sentences[pf->sentence_count];
        new_sent->capacity = 16;
        new_sent->words = calloc(16, sizeof(Word));
        new_sent->word_count = 0;
        new_sent->delimiter = 0;
        target_index = pf->sentence_count;
        pf->sentence_count++;
    }

    for (int i = 0; i < ops_count; i++) {
        Sentence *sent = &pf->sentences[target_index];
        
        // If the sentence has a delimiter, we need to re-insert it as a word
        // so it gets processed along with new delimiters
        if (sent->delimiter != 0) {
            // Add the delimiter as a word at the end
            if (sent->word_count >= sent->capacity) {
                sent->capacity *= 2;
                sent->words = realloc(sent->words, sent->capacity * sizeof(Word));
            }
            char *delim_text = malloc(2);
            if (delim_text) {
                delim_text[0] = sent->delimiter;
                delim_text[1] = '\0';
                sent->words[sent->word_count].text = delim_text;
                sent->words[sent->word_count].length = 1;
                sent->word_count++;
                sent->delimiter = 0;  // Clear the delimiter since it's now a word
            }
        }
        
        if (ops[i].word_index < 0 || ops[i].word_index > sent->word_count) {
            ss_log_warning("Word index %d out of range (0-%d)",
                          ops[i].word_index, sent->word_count);
            continue;
        }
        if (insert_word_in_sentence(sent, ops[i].word_index, ops[i].content) < 0) {
            ss_log_error("WRITE operation", "Failed to insert content due to memory error");
            continue;
        }
        split_sentence_on_delimiters(pf, target_index);
    }

write_cleanup:
    for (int i = 0; i < ops_count; i++) {
        free(ops[i].content);
    }
    free(ops);
    ops = NULL;

    if (write_result != ERR_OK) {
        if (pf) {
            free_parsed_file(pf);
        }
        if (sentence_signature) {
            free(sentence_signature);
        }
        if (lock_held) {
            ss_lock_release(filename, sentence_number, client_socket);
        }
        return write_result;
    }
    
    // Serialize back to string
    size_t new_size;
    int final_sentence_count = pf->sentence_count;
    char *new_content = serialize_parsed_file(pf, &new_size);
    free_parsed_file(pf);
    
    if (!new_content) {
        const char* error_msg = "ERROR:SERIALIZE_FAILED";
        send(client_socket, error_msg, strlen(error_msg), 0);
        if (lock_held) {
            ss_lock_release(filename, sentence_number, client_socket);
        }
        return ERR_INTERNAL_ERROR;
    }
    
    // Write to file
    FILE *file = fopen(filepath, "wb");
    if (!file) {
        ss_log_error("WRITE operation", "Cannot write to file");
        free(new_content);
        const char* error_msg = "ERROR:CANNOT_WRITE_FILE";
        send(client_socket, error_msg, strlen(error_msg), 0);
        if (lock_held) {
            ss_lock_release(filename, sentence_number, client_socket);
        }
        return ERR_INTERNAL_ERROR;
    }
    
    fwrite(new_content, 1, new_size, file);
    fclose(file);
    free(new_content);
    
    if (lock_held) {
        ss_lock_update_sentence_count(filename, final_sentence_count);
        ss_lock_release(filename, sentence_number, client_socket);
    }

    if (sentence_signature) {
        free(sentence_signature);
    }
    
    if (ss_persistence_snapshot_file(filename) != ERR_OK) {
        ss_log_warning("WRITE operation", "Failed to snapshot %s", filename);
    }

    ss_log_info("WRITE operation completed successfully");
    const char* success_msg = "SUCCESS:WRITE_COMPLETE";
    send(client_socket, success_msg, strlen(success_msg), 0);
    
    return ERR_OK;
}

// UNDO operation - Restore previous file state
int ss_handle_undo_operation(int client_socket, const char* filename) {
    char filepath[MAX_PATH_LENGTH];
    
    ss_log_info("UNDO operation started for file: %s", filename);
    
    // Build full file path
    snprintf(filepath, sizeof(filepath), "%s/%s", g_config.storage_path, filename);
    
    // Check if file exists
    struct stat file_stat;
    if (stat(filepath, &file_stat) != 0) {
        ss_log_error("UNDO operation", "File not found");
        if (client_socket >= 0) {
            const char* error_msg = "ERROR:FILE_NOT_FOUND";
            send(client_socket, error_msg, strlen(error_msg), 0);
        }
        return ERR_FILE_NOT_FOUND;
    }
    
    // Check if undo is available
    if (!ss_undo_has_state(filename)) {
        ss_log_error("UNDO operation", "No undo history available");
        if (client_socket >= 0) {
            const char* error_msg = "ERROR:NO_UNDO_AVAILABLE";
            send(client_socket, error_msg, strlen(error_msg), 0);
        }
        return ERR_INVALID_REQUEST;
    }
    
    // Restore previous state
    char *previous_content = NULL;
    size_t content_size = 0;
    
    if (ss_undo_restore_state(filename, &previous_content, &content_size) != 0) {
        ss_log_error("UNDO operation", "Failed to restore state");
        if (client_socket >= 0) {
            const char* error_msg = "ERROR:UNDO_FAILED";
            send(client_socket, error_msg, strlen(error_msg), 0);
        }
        return ERR_INTERNAL_ERROR;
    }
    
    // Write restored content to file
    FILE *file = fopen(filepath, "wb");
    if (!file) {
        ss_log_error("UNDO operation", "Cannot write to file");
        free(previous_content);
        if (client_socket >= 0) {
            const char* error_msg = "ERROR:CANNOT_WRITE_FILE";
            send(client_socket, error_msg, strlen(error_msg), 0);
        }
        return ERR_INTERNAL_ERROR;
    }
    
    fwrite(previous_content, 1, content_size, file);
    fclose(file);
    free(previous_content);

    if (ss_persistence_snapshot_file(filename) != ERR_OK) {
        ss_log_warning("UNDO operation", "Failed to snapshot %s", filename);
    }
    
    ss_log_info("UNDO operation completed successfully");
    
    if (client_socket >= 0) {
        const char* success_msg = "SUCCESS:UNDO_COMPLETE";
        send(client_socket, success_msg, strlen(success_msg), 0);
    }
    
    return ERR_OK;
}

// STREAM operation - Send file word by word with delay using duplicate file
int ss_handle_stream_operation(int client_socket, const char* filename) {
    char filepath[MAX_PATH_LENGTH];
    char duplicate_filepath[MAX_PATH_LENGTH];
    
    ss_log_info("STREAM operation started for file: %s", filename);
    
    // Build full file path
    snprintf(filepath, sizeof(filepath), "%s/%s", g_config.storage_path, filename);
    
    // Check if file exists
    struct stat file_stat;
    if (stat(filepath, &file_stat) != 0) {
        ss_log_error("STREAM operation", "File not found");
        const char* error_msg = "ERROR:FILE_NOT_FOUND";
        send(client_socket, error_msg, strlen(error_msg), 0);
        return ERR_FILE_NOT_FOUND;
    }
    
    // Create duplicate file path with timestamp to ensure uniqueness
    time_t current_time = time(NULL);
    snprintf(duplicate_filepath, sizeof(duplicate_filepath), "%s/.stream_%s_%ld", 
             g_config.storage_path, filename, (long)current_time);
    
    ss_log_info("Creating duplicate file for streaming: %s", duplicate_filepath);
    
    // Copy original file to duplicate
    FILE *original_file = fopen(filepath, "rb");
    if (!original_file) {
        ss_log_error("STREAM operation", "Cannot open original file");
        const char* error_msg = "ERROR:CANNOT_OPEN_FILE";
        send(client_socket, error_msg, strlen(error_msg), 0);
        return ERR_INTERNAL_ERROR;
    }
    
    FILE *duplicate_file = fopen(duplicate_filepath, "wb");
    if (!duplicate_file) {
        fclose(original_file);
        ss_log_error("STREAM operation", "Cannot create duplicate file");
        const char* error_msg = "ERROR:CANNOT_CREATE_DUPLICATE";
        send(client_socket, error_msg, strlen(error_msg), 0);
        return ERR_INTERNAL_ERROR;
    }
    
    // Copy content
    char copy_buffer[BUFFER_SIZE];
    size_t bytes_read;
    while ((bytes_read = fread(copy_buffer, 1, BUFFER_SIZE, original_file)) > 0) {
        if (fwrite(copy_buffer, 1, bytes_read, duplicate_file) != bytes_read) {
            fclose(original_file);
            fclose(duplicate_file);
            unlink(duplicate_filepath);  // Clean up partial duplicate
            ss_log_error("STREAM operation", "Failed to write to duplicate file");
            const char* error_msg = "ERROR:COPY_FAILED";
            send(client_socket, error_msg, strlen(error_msg), 0);
            return ERR_INTERNAL_ERROR;
        }
    }
    
    fclose(original_file);
    fclose(duplicate_file);
    
    ss_log_info("Duplicate file created successfully");
    
    // Now read and stream from the duplicate file
    FILE *stream_file = fopen(duplicate_filepath, "rb");
    if (!stream_file) {
        unlink(duplicate_filepath);
        ss_log_error("STREAM operation", "Cannot open duplicate file for streaming");
        const char* error_msg = "ERROR:CANNOT_OPEN_DUPLICATE";
        send(client_socket, error_msg, strlen(error_msg), 0);
        return ERR_INTERNAL_ERROR;
    }
    
    long file_size = file_stat.st_size;
    char *content = malloc(file_size + 1);
    if (!content) {
        fclose(stream_file);
        unlink(duplicate_filepath);
        const char* error_msg = "ERROR:OUT_OF_MEMORY";
        send(client_socket, error_msg, strlen(error_msg), 0);
        return ERR_INTERNAL_ERROR;
    }
    
    fread(content, 1, file_size, stream_file);
    content[file_size] = '\0';
    fclose(stream_file);
    
    // Parse into words
    ParsedFile *pf = parse_content(content, file_size);
    free(content);
    
    if (!pf) {
        unlink(duplicate_filepath);
        const char* error_msg = "ERROR:PARSE_FAILED";
        send(client_socket, error_msg, strlen(error_msg), 0);
        return ERR_INTERNAL_ERROR;
    }
    
    // Send START marker
    const char *start_msg = "STREAM_START\n";
    send(client_socket, start_msg, strlen(start_msg), 0);
    
    ss_log_info("Starting word-by-word streaming with 0.1s delay");
    
    // Send each word with 0.1s delay
    struct timespec delay;
    delay.tv_sec = 0;
    delay.tv_nsec = 100000000;  // 0.1 seconds
    
    int total_words = 0;
    for (int i = 0; i < pf->sentence_count; i++) {
        for (int j = 0; j < pf->sentences[i].word_count; j++) {
            // Send word
            char word_msg[4096];
            snprintf(word_msg, sizeof(word_msg), "%s ", pf->sentences[i].words[j].text);
            
            ssize_t sent = send(client_socket, word_msg, strlen(word_msg), 0);
            if (sent <= 0) {
                ss_log_warning("Client disconnected during streaming");
                free_parsed_file(pf);
                unlink(duplicate_filepath);
                return ERR_NETWORK_ERROR;
            }
            
            total_words++;
            
            // Delay
            nanosleep(&delay, NULL);
        }
        
        // Send delimiter if exists
        if (pf->sentences[i].delimiter) {
            char delim_msg[4];
            snprintf(delim_msg, sizeof(delim_msg), "%c", pf->sentences[i].delimiter);
            send(client_socket, delim_msg, strlen(delim_msg), 0);
            
            if (i < pf->sentence_count - 1) {
                send(client_socket, " ", 1, 0);
            }
            
            nanosleep(&delay, NULL);
        }
    }
    
    free_parsed_file(pf);
    
    // Send END marker
    const char *end_msg = "\nSTREAM_END";
    send(client_socket, end_msg, strlen(end_msg), 0);
    
    ss_log_info("Streamed %d words successfully", total_words);
    
    // Delete the duplicate file
    if (unlink(duplicate_filepath) == 0) {
        ss_log_info("Duplicate file deleted: %s", duplicate_filepath);
    } else {
        ss_log_warning("Failed to delete duplicate file: %s", duplicate_filepath);
    }
    
    ss_log_info("STREAM operation completed successfully");
    return ERR_OK;
}
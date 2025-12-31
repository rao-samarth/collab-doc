#ifndef BASIC_H
#define BASIC_H

// All basic headers, which are common to all the files in the project

// Standard C library headers
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>
#include <time.h>
#include <errno.h>
#include <limits.h>
#include <assert.h>

// POSIX and system headers
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

// Threading headers
#include <pthread.h>

// Directory and file system headers
#include <dirent.h>
#include <sys/mman.h>

// Common constants and macros
#define MAX_PATH_LENGTH 4096
#define MAX_FILENAME_LENGTH 256
#define MAX_USERNAME_LENGTH 64
#define MAX_IP_LENGTH 64
#define MAX_MESSAGE_LENGTH 8192
#define MAX_BUFFER_SIZE 65536
#define MAX_FILES 1024

// Utility macros
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

// Safe string operations
#define SAFE_STRNCPY(dest, src, size) do { \
    strncpy(dest, src, size - 1); \
    dest[size - 1] = '\0'; \
} while(0)

// Utility functions
void normalize_username(char *dest, const char *src, size_t dest_size);
int username_equals(const char *user1, const char *user2);

#endif // BASIC_H
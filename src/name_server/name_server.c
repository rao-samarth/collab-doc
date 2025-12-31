// This is the main file for the name server functionality.
/** The name server does each of the following:
* Initialises and shuts down the entire name server
* Creates a TCP listening socket on the specified port (by default, we use port 8080)
* Creates worker threads to handle each of the incoming client connections.
* It handles graceful shutdown on SIGINT / SIGTERM.
* creates the necessary directories and handles the server state.
*/


#include "../../include/basic.h"
#include "../../include/protocol.h"
#include "../../include/error.h"
#include "../../include/logger.h"
#include "../../include/hashmap.h"
#include "../../include/filemeta.h"
#include "../../include/access.h"
#include "../../include/name_server.h"

// Forward declarations
void *ns_worker(void *arg);
void signal_handler(int sig);
int nm_init(const char *state_dir, int port);
void nm_shutdown(void);
static int server_port = DEFAULT_NM_PORT;
static char *state_directory = NULL;
static int server_socket = -1;
static volatile sig_atomic_t stop_server = 0;
static pthread_mutex_t worker_count_mutex = PTHREAD_MUTEX_INITIALIZER;
static int active_workers = 0;

// External function declarations (implemented in other files)
extern int registry_init(void);
extern void registry_cleanup(void);
extern int cache_init(size_t capacity);
extern void cache_cleanup(void);
extern int access_init(AccessManager **manager);
extern void access_cleanup(AccessManager *manager);
extern int handle_connection(int client_fd, struct sockaddr_in *client_addr);

// Global components (defined in utils.c)
extern AccessManager *access_manager;

int main(int argc, char **argv) {
    // Parse command line arguments

    // A, we ensure the validity in the port
    if (argc > 1) {
        server_port = atoi(argv[1]);
        if (server_port <= 0 || server_port > 65535) {
            fprintf(stderr, "Invalid port number: %s\n", argv[1]);
            exit(EXIT_FAILURE);
        }
    }

    // B, we ensure the validity of the state directory
    if (argc > 2) {
        state_directory = strdup(argv[2]);
    } else {
        state_directory = strdup("./data/ns_data");
    }
    
    // Initialize Name Server
    // We are calling the nm_init function to initialize the name server with the specified state directory and port.
    if (nm_init(state_directory /*defined in B above*/, server_port /*defined in A above*/) != ERR_OK) {
        fprintf(stderr, "Failed to initialize Name Server\n");
        exit(EXIT_FAILURE);
    }
    
    // Set up signal handlers
    // SIGINT and SIGTERM are needed for graceful shutdown
    // What we meaan by this is, we want to ensure that the clients are allowed to finish (with timeout)
    // and also that the server socket is closed properly.
    // and that the memory is properly cached and stored for future changes
    
    /* At any point, there would be a single instance of the Name Server running, to which multiple instances of Storage Servers and User Clients can connect. The User Clients and Storage Servers can disconnect and reconnect at any time, and the system should handle these events gracefully. */
    
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    signal(SIGPIPE, SIG_IGN); // Ignore broken pipe signals
    
    printf("Name Server started on port %d\n", server_port);
    printf("State directory: %s\n", state_directory);
    
    // Main accept loop
    while (!stop_server) {
        // This while loop is for da clients
        // When a client wants to connect, we need to create a thread and accept that connection
        // the reason we need to create a thread is so that we can handle multiple people simultaneously joining the server
        struct sockaddr_in client_addr;
        socklen_t client_addr_len = sizeof(client_addr);
        

        // The below line accepts the incoming connection from the client
        // it blocks waiting for a client to connect
        // it the returns a new file descriptor for communicating with the client
        // and it fills client_addr with the clients IP address and port information
        // It returns -1 on error and sets errno to indicate the error type
        int client_fd = accept(server_socket, (struct sockaddr*)&client_addr, &client_addr_len);
        
        if (client_fd < 0/*error handling logic*/) {
            if (errno == EINTR && stop_server) {
                break; // Interrupted by signal SIGINT / SIGTERM, graceful shutdown
            }
            if (errno != EINTR) { // handles all other signal interrupts by just acknowledging them and sending them to stderr
                perror("accept");
            }
            continue;
        }
        
        // Below we create worker thread to handle this connection
        // We need a different thread for each client because we want them to be able to concurrently access the files
        
        // We use heap memory to store the client file descriptor
        // We do this because the thread may outlive the scope of this function
        // It copies the client_fd (file descriptor) into the heap memory (which is allocated below)
        pthread_t worker_thread;
        int *client_fd_ptr = malloc(sizeof(int));
        if (!client_fd_ptr) 
        {
            fprintf(stderr, "Memory allocation failed\n");
            close(client_fd);
            continue;
        }
        *client_fd_ptr = client_fd;
        
        
        // here is where we're actually creating the thread
        // the client file descriptor is passed as an argument to the ns_worker function
        // if the thread creation fails, then we:
        // 1. free the allocated memory (to prevent leaking)
        // 2. close the client connection
        // 3. continue to the next iteration of the loop to search for the next client
        if (pthread_create(&worker_thread, NULL, ns_worker, client_fd_ptr) != 0) {
            perror("pthread_create");
            free(client_fd_ptr);
            close(client_fd);
            continue;
        }
        
        // Detach thread so it cleans up automatically
        pthread_detach(worker_thread);
        
        // Track active workers
        pthread_mutex_lock(&worker_count_mutex);
        active_workers++;
        pthread_mutex_unlock(&worker_count_mutex);
    }
    
    printf("Shutting down Name Server...\n");
    
    // Wait for active workers to finish (with timeout)
    int wait_count = 0;
    while (active_workers > 0 && wait_count < 30) { // 3 second timeout
        sleep(0.1); // 100ms
        wait_count++;
    }
    
    nm_shutdown();
    free(state_directory);
    
    printf("Name Server shutdown complete\n");
    return 0;
}


// nm_init. The guy who initialises the name server
// it does the complete name server initialisation by setting up all of the required subsystem and network components
// without this function, nothing would happen
int nm_init(const char *state_dir, int port) {
    // First, we initialise the logging system.
    // It records the initialisation process starting with the port number
    char log_file[512];
    snprintf(log_file, sizeof(log_file), "%s/logs/nameserver.log", state_dir);
    if (logger_init(log_file) != 0) {
        fprintf(stderr, "Failed to initialize logger\n");
        return ERR_INTERNAL_ERROR;
    }
    
    logger_log(LOG_INFO, "Initializing Name Server on port %d", port);
    
    // Create state directory if it doesn't exist
    char mkdir_cmd[512];
    snprintf(mkdir_cmd, sizeof(mkdir_cmd), "mkdir -p %s/logs %s/metadata", state_dir, state_dir);
    system(mkdir_cmd);

    registry_set_state_directory(state_dir);
    
    // Initialize registry system
    // It does this by calling the registry_init function
    // this is in ns_registry.c
    if (registry_init() != ERR_OK) {
        logger_log(LOG_ERROR, "Failed to initialize registry system");
        return ERR_INTERNAL_ERROR;
    }

    if (registry_load_metadata(state_dir) != ERR_OK) {
        logger_log(LOG_WARN, "Registry metadata load failed, continuing with empty state");
    }
    
    // Initialize cache system
    // The LRU cache is initialised with a capacity of 10K entries
    // this avoids registry searches for the 10k most frequently accessed files
    if (cache_init(10000) != ERR_OK) { // 10K entry cache
        logger_log(LOG_ERROR, "Failed to initialize cache system");
        return ERR_INTERNAL_ERROR;
    }
    
    // Initialize access control system
    // This creates an access manager instance
    // calls access_init function from access.c
    // this also sets up an "ACL" (access control list) for managing user permissions
    // We allow access_init to set the global access_manager pointer
    if (access_init(&access_manager) != ERR_OK) {
        logger_log(LOG_ERROR, "Failed to initialize access control system");
        return ERR_INTERNAL_ERROR;
    }

    if (access_load_state(access_manager, state_dir) != ERR_OK) {
        logger_log(LOG_WARN, "ACL state load failed, continuing with empty ACLs");
    }
    
    // Create and bind server socket
    // We create an IPv4 TCP socket for client/storage server connections
    // The protocol we use is TCP (SOCK_STREAM)
    server_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (server_socket < 0) {
        perror("socket");
        return ERR_NETWORK_ERROR; // we have a network error if the socket connection itself fails
    }
    
    // Set socket options
    int opt = 1;
    if (setsockopt(server_socket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        perror("setsockopt");
        close(server_socket);
        return ERR_NETWORK_ERROR;
    }
    
    // Bind to port
    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(port);
    
    if (bind(server_socket, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        perror("bind");
        close(server_socket);
        return ERR_NETWORK_ERROR;
    }
    
    // Start listening
    if (listen(server_socket, 50) < 0) { // Backlog of 50 connections, ie we can queue up to 50 connections.
        perror("listen");
        close(server_socket);
        return ERR_NETWORK_ERROR;
    }
    
    logger_log(LOG_INFO, "Name Server initialized successfully");
    return ERR_OK;
}

void nm_shutdown(void) {
    logger_log(LOG_INFO, "Starting Name Server shutdown");

    const char *state_dir = ns_get_state_directory();
    if (state_dir) {
        if (access_manager) {
            access_save_state(access_manager, state_dir);
        }
        registry_save_metadata(state_dir);
    }
    
    // Close server socket
    if (server_socket >= 0) {
        close(server_socket);
        server_socket = -1;
    }
    
    // Cleanup subsystems
    if (access_manager) {
        access_cleanup(access_manager);
        access_manager = NULL;
    }
    
    cache_cleanup();
    registry_cleanup();
    
    // Close logger
    logger_cleanup();
}

const char* ns_get_state_directory(void) {
    return state_directory ? state_directory : "./data/ns_data";
}

void *ns_worker(void *arg) {
    int client_fd = *(int*)arg;
    free(arg);
    
    struct sockaddr_in client_addr;
    socklen_t addr_len = sizeof(client_addr);
    
    // Get client address for logging
    if (getpeername(client_fd, (struct sockaddr*)&client_addr, &addr_len) == 0) {
        logger_log(LOG_INFO, "New connection from %s:%d", 
                  inet_ntoa(client_addr.sin_addr), ntohs(client_addr.sin_port));
    }
    
    // Handle the connection (implemented in ns_handlers.c)
    // This will return 1 if it's a storage server (needs persistent connection)
    // or 0 for regular clients (one-shot request)
    int is_storage_server = handle_connection(client_fd, &client_addr);
    
    // If this is a storage server, keep the connection open for further requests
    if (is_storage_server) {
        logger_log(LOG_INFO, "Maintaining persistent connection with Storage Server %s:%d",
                  inet_ntoa(client_addr.sin_addr), ntohs(client_addr.sin_port));
        
        // Keep connection alive - storage server will listen for client requests
        // The connection stays open until the storage server disconnects
        char heartbeat;
        while (recv(client_fd, &heartbeat, 1, 0) > 0) {
            // Just consume heartbeat messages
            logger_log(LOG_DEBUG, "Received heartbeat from Storage Server %s:%d",
                      inet_ntoa(client_addr.sin_addr), ntohs(client_addr.sin_port));
        }
        
        logger_log(LOG_INFO, "Storage Server %s:%d disconnected",
                  inet_ntoa(client_addr.sin_addr), ntohs(client_addr.sin_port));
    }
    
    // Close connection
    close(client_fd);
    
    // Update worker count
    pthread_mutex_lock(&worker_count_mutex);
    active_workers--;
    pthread_mutex_unlock(&worker_count_mutex);
    
    return NULL;
}

void signal_handler(int sig) {
    switch (sig) {
        case SIGINT:
        case SIGTERM:
            printf("\nReceived signal %d, initiating graceful shutdown...\n", sig);
            stop_server = 1;
            // Close server socket to break accept() loop
            if (server_socket >= 0) {
                close(server_socket);
            }
            break;
        default:
            break;
    }
}
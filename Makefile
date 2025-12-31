# OSN Course Project Makefile
# Distributed File System Implementation

# Compiler and flags
CC = gcc
CFLAGS = -Wall -Wextra -std=c99 -g -O2 -D_POSIX_C_SOURCE=200809L -fPIE
LDFLAGS = -pthread -pie

# Directories
SRCDIR = src
INCDIR = include
OBJDIR = obj
BINDIR = bin
DATADIR = data

# Include directory
INCLUDES = -I$(INCDIR)

# Source files for different components
COMMON_SRCS = $(SRCDIR)/common/error.c \
              $(SRCDIR)/common/protocol.c \
              $(SRCDIR)/common/filemeta.c \
			  $(SRCDIR)/common/persistence.c \
              $(SRCDIR)/common/utils.c \
              $(SRCDIR)/common/trie.c

NS_SRCS = $(SRCDIR)/name_server/name_server.c \
          $(SRCDIR)/name_server/ns_handlers.c \
          $(SRCDIR)/name_server/ns_registry.c \
          $(SRCDIR)/name_server/ns_cache.c \
          $(SRCDIR)/name_server/ns_access.c \
          $(SRCDIR)/name_server/ns_exec.c \
          $(SRCDIR)/name_server/ns_logger.c

SS_SRCS = $(SRCDIR)/storage_server/storage_server.c \
          $(SRCDIR)/storage_server/ss_comm.c \
          $(SRCDIR)/storage_server/ss_file_ops.c \
          $(SRCDIR)/storage_server/ss_lock.c \
          $(SRCDIR)/storage_server/ss_logger.c \
          $(SRCDIR)/storage_server/ss_persistence.c \
          $(SRCDIR)/storage_server/ss_undo.c

CLIENT_SRCS = $(SRCDIR)/client/client.c \
              $(SRCDIR)/client/client_handlers.c \
              $(SRCDIR)/client/client_parser.c \
              $(SRCDIR)/client/client_display.c \
              $(SRCDIR)/client/client_logger.c

# Object files
COMMON_OBJS = $(COMMON_SRCS:$(SRCDIR)/%.c=$(OBJDIR)/%.o)
NS_OBJS = $(NS_SRCS:$(SRCDIR)/%.c=$(OBJDIR)/%.o)
SS_OBJS = $(SS_SRCS:$(SRCDIR)/%.c=$(OBJDIR)/%.o)
CLIENT_OBJS = $(CLIENT_SRCS:$(SRCDIR)/%.c=$(OBJDIR)/%.o)

# Binaries
NS_BIN = $(BINDIR)/name_server
SS_BIN = $(BINDIR)/storage_server
CLIENT_BIN = $(BINDIR)/client

# Default target - build all components
.PHONY: all clean install test run-ns run-ss setup dirs

all: dirs $(NS_BIN) $(SS_BIN) $(CLIENT_BIN)

# Name server (currently implemented)
$(NS_BIN): $(COMMON_OBJS) $(NS_OBJS)
	@echo "Linking name server..."
	@mkdir -p $(BINDIR)
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)
	@echo "Name server built successfully: $@"

# Storage server
$(SS_BIN): $(COMMON_OBJS) $(SS_OBJS)
	@echo "Linking storage server..."
	@mkdir -p $(BINDIR)
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)
	@echo "Storage server built successfully: $@"

# Client
$(CLIENT_BIN): $(COMMON_OBJS) $(CLIENT_OBJS)
	@echo "Linking client..."
	@mkdir -p $(BINDIR)
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)
	@echo "Client built successfully: $@"

# Object file compilation
$(OBJDIR)/%.o: $(SRCDIR)/%.c
	@echo "Compiling $<..."
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INCLUDES) -c $< -o $@

# Create necessary directories
dirs:
	@mkdir -p $(OBJDIR)/common $(OBJDIR)/name_server $(OBJDIR)/storage_server $(OBJDIR)/client
	@mkdir -p $(BINDIR)
	@mkdir -p $(DATADIR)/ns_data/logs $(DATADIR)/ns_data/metadata
	@mkdir -p $(DATADIR)/logs
	@mkdir -p logs

# Setup data directories and initial files
setup: dirs
	@echo "Setting up project directories and initial data..."
	@touch $(DATADIR)/ns_data/logs/nameserver.log
	@touch $(DATADIR)/logs/client.log
	@echo "Setup complete"

# Build all components (when storage server and client are implemented)
complete: dirs $(NS_BIN) $(SS_BIN) $(CLIENT_BIN)

# Run name server with default settings
run-ns: $(NS_BIN)
	@echo "Starting Name Server on port 8080..."
	@echo "Logs will be written to $(DATADIR)/ns_data/logs/"
	./$(NS_BIN) 8080 $(DATADIR)/ns_data

# Run storage server with default settings
run-ss: $(SS_BIN)
	@echo "Starting Storage Server..."
	@echo "Will connect to Name Server at 127.0.0.1:8080"
	@echo "Storage Server ports: nm_port=9000, client_port=9001"
	@echo "Server name: ss_data (data stored under $(DATADIR)/ss_data)"
	@echo "Per-server directories: files/, logs/, metadata/ will be created automatically"
	./$(SS_BIN) 127.0.0.1 8080 9000 9001 ss_data

# Run storage server with custom configuration
run-ss-custom: $(SS_BIN)
	@if [ -z "$(NM_IP)" ] || [ -z "$(NM_PORT)" ]; then \
		echo "Usage: make run-ss-custom NM_IP=<ip> NM_PORT=<port> [SS_NM_PORT=<port>] [SS_CLIENT_PORT=<port>] [SS_NAME=<name>|STORAGE_PATH=<path>]"; \
		exit 1; \
	fi
	@echo "Starting Storage Server with custom configuration..."
	@if [ -n "$(SS_NAME)" ]; then \
		echo "Server name: $(SS_NAME) (data/$(SS_NAME) will be used)"; \
	elif [ -n "$(STORAGE_PATH)" ]; then \
		echo "Legacy storage path supplied: $(STORAGE_PATH)"; \
	else \
		echo "Default server name 'ss_data' will be used"; \
	fi
	./$(SS_BIN) $(NM_IP) $(NM_PORT) $(or $(SS_NM_PORT),9000) $(or $(SS_CLIENT_PORT),9001) $(or $(SS_NAME),$(or $(STORAGE_PATH),ss_data))

# Run client with default settings
run-client: $(CLIENT_BIN)
	@echo "Starting Client..."
	@echo "Will connect to Name Server at 127.0.0.1:8080"
	@echo "You will be prompted for your username"
	./$(CLIENT_BIN)

# Run client with custom Name Server
run-client-custom: $(CLIENT_BIN)
	@if [ -z "$(NM_IP)" ] || [ -z "$(NM_PORT)" ]; then \
		echo "Usage: make run-client-custom NM_IP=<ip> NM_PORT=<port>"; \
		exit 1; \
	fi
	@echo "Starting Client..."
	@echo "Will connect to Name Server at $(NM_IP):$(NM_PORT)"
	./$(CLIENT_BIN) $(NM_IP) $(NM_PORT)

# Run name server with custom port
run-ns-port: $(NS_BIN)
	@if [ -z "$(PORT)" ]; then \
		echo "Usage: make run-ns-port PORT=<port_number>"; \
		exit 1; \
	fi
	@echo "Starting Name Server on port $(PORT)..."
	./$(NS_BIN) $(PORT) $(DATADIR)/ns_data

# Test build (compile only, don't run)
test-build: all
	@echo "Build test completed successfully"

# Install (copy binaries to system location - optional)
install: all
	@echo "Installing binaries to /usr/local/bin (requires sudo)..."
	sudo cp $(NS_BIN) /usr/local/bin/osn_name_server
	@if [ -f $(SS_BIN) ]; then sudo cp $(SS_BIN) /usr/local/bin/osn_storage_server; fi
	@if [ -f $(CLIENT_BIN) ]; then sudo cp $(CLIENT_BIN) /usr/local/bin/osn_client; fi
	@echo "Installation complete"

# Clean build artifacts
clean:
	@echo "Cleaning build artifacts..."
	rm -rf $(OBJDIR) $(BINDIR)
	@if [ -d $(DATADIR) ]; then \
		echo "Removing storage server directories under $(DATADIR) (excluding ns_data and logs)..."; \
		find $(DATADIR) -mindepth 1 -maxdepth 1 -type d ! -name ns_data ! -name logs -exec rm -rf {} +; \
	fi
	@echo "Clean complete"

# Deep clean (including data and logs)
distclean: clean
	@echo "Performing deep clean..."
	rm -rf $(DATADIR) logs
	@echo "Deep clean complete"

# Debug build with additional flags
debug: CFLAGS += -DDEBUG -fsanitize=address -fsanitize=undefined
debug: LDFLAGS += -fsanitize=address -fsanitize=undefined
debug: all

# Release build with optimizations
release: CFLAGS += -DNDEBUG -O3
release: all

# Help target
help:
	@echo "OSN Course Project - Distributed File System"
	@echo ""
	@echo "Available targets:"
	@echo "  all         - Build name server and storage server (default)"
	@echo "  complete    - Build all components (name server, storage server, client)"
	@echo "  setup       - Create directories and initial files"
	@echo "  run-ns      - Run name server on port 8080"
	@echo "  run-ns-port - Run name server on custom port (use PORT=<num>)"
	@echo "  run-ss      - Run storage server with default settings"
	@echo "  run-ss-custom - Run storage server with custom config"
	@echo "  run-client  - Run client (connects to 127.0.0.1:8080)"
	@echo "  run-client-custom - Run client with custom NS (use NM_IP=<ip> NM_PORT=<port>)"
	@echo "  test-build  - Test compilation without running"
	@echo "  debug       - Build with debug flags and sanitizers"
	@echo "  release     - Build optimized release version"
	@echo "  install     - Install binaries to system (requires sudo)"
	@echo "  clean       - Remove build artifacts"
	@echo "  distclean   - Remove build artifacts and data"
	@echo "  help        - Show this help"
	@echo ""
	@echo "Current implementation status:"
	@echo "  ✓ Name Server - Fully implemented"
	@echo "  ✓ Storage Server - Fully implemented"
	@echo "  ✓ Client - Fully implemented"
	@echo ""
	@echo "Example usage:"
	@echo "  make setup          # Initial setup"
	@echo "  make                # Build name server and storage server"
	@echo "  make run-ns         # Run name server on default port 8080"
	@echo "  make run-ns-port PORT=9000  # Run name server on port 9000"
	@echo "  make run-ss         # Run storage server with defaults"
	@echo "  make run-ss-custom NM_IP=192.168.1.100 NM_PORT=8080  # Custom config"

# Dependencies for headers
$(OBJDIR)/name_server/%.o: $(INCDIR)/basic.h $(INCDIR)/protocol.h $(INCDIR)/error.h $(INCDIR)/logger.h $(INCDIR)/hashmap.h $(INCDIR)/filemeta.h $(INCDIR)/access.h
$(OBJDIR)/common/%.o: $(INCDIR)/basic.h $(INCDIR)/error.h
$(OBJDIR)/storage_server/%.o: $(INCDIR)/basic.h $(INCDIR)/protocol.h $(INCDIR)/error.h
$(OBJDIR)/client/%.o: $(INCDIR)/basic.h $(INCDIR)/protocol.h $(INCDIR)/error.h

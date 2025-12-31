# A Collaborative Document Editor

## Introduction

This is a distributed shared document system built as the course project of CS3.301 Operating Systems and Networks, at IIIT-Hyderabad.

## Contributors

- [Joshua Koilpillai](https://github.com/koilpillai)
- Samarth Rao

## Features

- **Concurrent file operations**: View, create, read, write with sentence-level locks across multiple clients
- **Name Server coordination**: Maps files to storage servers, manages file registry and caching
- **Access control**: read/write permissions and ownership management of files
- **Storage Server Persistence**
- **Multi-client support**


## Architecture

### Components

1. **Name Server**: Central coordinator maintaining file registry, access control, and routing to storage servers.
2. **Storage Server**: Handles actual file operations, persistence, and sentence-level locking.
3. **Client**: Interactive CLI for file operations and access management.


## Building and Running

```bash
make
./bin/name_server <ns_listener_port>
./bin/storage_server <ns_ip> <ns_listener_port> <ns_comm_port> <client_port>
./bin/client <ns_ip> <ns_listener_port>
```

## Project Structure

- `src/`: Source code for client, name server, storage server, and common utilities
- `include/`: Header files with protocol definitions, data structures, and APIs
- `bin/`: Compiled binaries
- `data/`: Server metadata and logs directory 
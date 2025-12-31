#include "../../include/basic.h"
#include "../../include/protocol.h"
#include "../../include/error.h"

// Implementation of message serialization/deserialization for socket communication

int protocol_parse_header(const char *buffer, MessageHeader *header) {
    if (!buffer || !header) {
        return ERR_INVALID_REQUEST;
    }
    
    // Copy and convert from network byte order
    memcpy(header, buffer, sizeof(MessageHeader));
    header->opcode = ntohs(header->opcode);
    header->payload_len = ntohl(header->payload_len);
    header->sequence_id = ntohl(header->sequence_id);
    
    return ERR_OK;
}

int protocol_build_header(char *buffer, uint16_t opcode, uint32_t payload_len, uint32_t seq_id) {
    if (!buffer) {
        return ERR_INVALID_REQUEST;
    }
    
    MessageHeader header;
    header.opcode = htons(opcode);
    header.payload_len = htonl(payload_len);
    header.sequence_id = htonl(seq_id);
    
    memcpy(buffer, &header, sizeof(MessageHeader));
    return ERR_OK;
}

int protocol_send_message(int fd, uint16_t opcode, const void *payload, uint32_t payload_len) {
    if (fd < 0) {
        return ERR_INVALID_REQUEST;
    }
    
    if (payload_len > MAX_MESSAGE_SIZE - sizeof(MessageHeader)) {
        return ERR_MESSAGE_TOO_LARGE;
    }
    
    // Build header
    char header_buffer[sizeof(MessageHeader)];
    static uint32_t sequence_counter = 0;
    sequence_counter++;
    
    if (protocol_build_header(header_buffer, opcode, payload_len, sequence_counter) != ERR_OK) {
        return ERR_INTERNAL_ERROR;
    }
    
    // Send header
    ssize_t sent = send(fd, header_buffer, sizeof(MessageHeader), MSG_NOSIGNAL);
    if (sent != sizeof(MessageHeader)) {
        return ERR_NETWORK_ERROR;
    }
    
    // Send payload if present
    if (payload_len > 0 && payload) {
        sent = send(fd, payload, payload_len, MSG_NOSIGNAL);
        if (sent != payload_len) {
            return ERR_NETWORK_ERROR;
        }
    }
    
    return ERR_OK;
}

int protocol_recv_message(int fd, MessageHeader *header, char *payload, uint32_t max_payload_len) {
    if (fd < 0 || !header) {
        return ERR_INVALID_REQUEST;
    }
    
    // Receive header
    char header_buffer[sizeof(MessageHeader)];
    ssize_t received = recv(fd, header_buffer, sizeof(MessageHeader), MSG_WAITALL);
    if (received != sizeof(MessageHeader)) {
        if (received == 0) {
            return ERR_NETWORK_ERROR; // Connection closed
        } else if (received < 0) {
            return ERR_NETWORK_ERROR; // Socket error
        } else {
            return ERR_INVALID_PAYLOAD; // Partial header
        }
    }
    
    // Parse header
    if (protocol_parse_header(header_buffer, header) != ERR_OK) {
        return ERR_INVALID_PAYLOAD;
    }
    
    // Validate payload length
    if (header->payload_len > max_payload_len) {
        return ERR_MESSAGE_TOO_LARGE;
    }
    
    // Receive payload if present
    if (header->payload_len > 0 && payload) {
        received = recv(fd, payload, header->payload_len, MSG_WAITALL);
        if (received != header->payload_len) {
            return ERR_NETWORK_ERROR;
        }
    }
    
    return ERR_OK;
}
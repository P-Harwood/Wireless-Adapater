#ifndef ADAPTER_PROTOCOL_H
#define ADAPTER_PROTOCOL_H


/** @brief Definitions of the GBA wireless adapter commands, Which numbers means each commands
 *  Size limits and helper functions for building words
 *
 *  Command structure:
 *      Command prefix:     0x9966u
 *      Data bytes:         0x00u
 *
 *      Reading from the connection: 0x800000u
 *          When the Gameboy sends a command, e.g. 0x9966001C,
 *          it will recieve 0x800000u in response, the connection
 *          has not yet decipher the request from the GBA
 *
 *          The GBA then sends 0x800000 and waits for the response
 *          from the board
 *
 *  Command reply:
 *      Command byte is 0x80 + request command.
 *      Example Conversation:
 *          Search Request      0x9966 0x00 0x1C
 *          Response request:   0x9966 0x07 0x9D
 */

/* This command language is called STWI in librfu.
 * Sources are afska/gba-link-connection (its docs and LinkRawWireless.hpp) and pret/pokefirered include/librfu.h */

#include <stdbool.h>
#include <stdint.h>

#define COMMAND_PREFIX    0x9966u       /* Command prefix for both tx and rx */
#define DATA_REQUEST_WORD 0x80000000u   /* what is Listening to the connections request */
#define ACK_ID_OFFSET     0x80u         /* for the reply command add this to the request command */
#define ERROR_ACK_ID      0xEEu         /* Acknowledgement error, response is 0x9966 0x01 0xEE (error status e.g. 0x0) */

/** Acknowledgement error codes */
#define ERROR_OTHER           0u
#define ERROR_WRONG_STATE     1u /* The command is not allowed in the state the adapter is in */
#define ERROR_UNKNOWN_COMMAND 2u /* The adapter does not know the command */
/** Acknowledgement error codes */

#define ADAPTER_ID       0x8001u /* The adapter's ID, the last part of the login */
#define LOGIN_PART_COUNT 5       /* The login has five parts, NI NT EN DO then the adapter's ID */

/* Build a command word. 0x9966, then how many words follow, then the command id */
#define COMMAND_WORD(id, word_count) (((uint32_t)COMMAND_PREFIX << 16) | ((uint32_t)(word_count) << 8) | ((uint32_t)(id) & 0xFFu))

/* Build the acknowledgement of a command. Its id is the command's id + 0x80 */
#define ACK_WORD(id, response_count) COMMAND_WORD(((id) + ACK_ID_OFFSET) & 0xFFu, (response_count))

/* Build the error acknowledgement, 0x996601EE. One word with the error code follows it */
#define ERROR_ACK_WORD() COMMAND_WORD(ERROR_ACK_ID, 1)

/* Commands the GBA sends to the adapter. The comment on each is librfu's name for it, which is also what the log prints */
#define CMD_RESET                      0x10 /* RESET */
#define CMD_LINK_STATUS                0x11 /* LINK_STATUS */
#define CMD_VERSION_STATUS             0x12 /* VERSION_STATUS */
#define CMD_SYSTEM_STATUS              0x13 /* SYSTEM_STATUS */
#define CMD_SLOT_STATUS                0x14 /* SLOT_STATUS */
#define CMD_CONFIG_STATUS              0x15 /* CONFIG_STATUS */
#define CMD_GAME_CONFIG                0x16 /* GAME_CONFIG, the GBA's own beacon */
#define CMD_SYSTEM_CONFIG              0x17 /* SYSTEM_CONFIG, the slots and the wait timeout */
#define CMD_HOST_START                 0x19 /* SC_START */
#define CMD_HOST_POLL                  0x1A /* SC_POLL */
#define CMD_HOST_END                   0x1B /* SC_END */
#define CMD_SEARCH_START               0x1C /* SP_START */
#define CMD_SEARCH_POLL                0x1D /* SP_POLL */
#define CMD_SEARCH_END                 0x1E /* SP_END */
#define CMD_CONNECT_START              0x1F /* CP_START */
#define CMD_CONNECT_POLL               0x20 /* CP_POLL */
#define CMD_CONNECT_END                0x21 /* CP_END */
#define CMD_SEND_DATA                  0x24 /* DATA_TX */
#define CMD_SEND_DATA_AND_WAIT         0x25 /* DATA_TX_AND_CHANGE, send data then hand the clock to the adapter */
#define CMD_RECEIVE_DATA               0x26 /* DATA_RX */
#define CMD_WAIT                       0x27 /* MS_CHANGE, hand the clock to the adapter without sending */
#define CMD_DISCONNECT                 0x30 /* DISCONNECT */
#define CMD_RESUME_RETRANSMIT_AND_WAIT 0x37 /* RESUME_RETRANSMIT_AND_CHANGE */
#define CMD_STOP_MODE                  0x3D /* STOP_MODE */

/* Events the adapter sends to the GBA, only while the adapter has the clock */
#define EVENT_WAIT_TIMEOUT   0x27  /* Nothing arrived within the wait timeout */
#define EVENT_DATA_AVAILABLE 0x28  /* There is data for the GBA to read */
#define EVENT_DATA_PARTIAL   0x128 /* One more word follows it, with the received flags in bits 0-4 and the inactive flags in bits 8-11 */
#define EVENT_DISCONNECTED   0x29  /* One more word follows it, bit 8 is 0 for a manual disconnect and 1 for a lost link */

#define VERSION_STATUS_ANSWER 8585495u /* 0x830117, the answer afska's adapter gives to VERSION_STATUS */
#define FRAME_TENTHS_OF_MS    167u     /* One GBA frame lasts 16.7 ms */

/* What SYSTEM_STATUS reports the adapter is doing */
enum {
    SYSTEM_STATUS_IDLE,
    SYSTEM_STATUS_HOST_CLOSED,
    SYSTEM_STATUS_HOST_OPEN,
    SYSTEM_STATUS_SEARCHING,
    SYSTEM_STATUS_CONNECTING,
    SYSTEM_STATUS_CONNECTED
};

#define MAX_CLIENTS           4  /* A host has four client slots */
#define MAX_HOST_SEND_BYTES   87 /* Most bytes a host sends at once */
#define MAX_CLIENT_SEND_BYTES 16 /* Most bytes a client sends at once */
#define MAX_RESPONSE_WORDS    30 /* Room for the response words that follow an acknowledgement */
#define MAX_PARAMETER_WORDS   24 /* Room for the words that follow a command, a header word then 87 bytes */

/** @brief Split a command word into its word count and command id. Returns false if the word is not a command word */
static inline bool parse_command_word(uint32_t word, uint8_t *word_count, uint8_t *id) {
    if ((word >> 16) != COMMAND_PREFIX) {
        return false; /* No 0x9966 at the top, not a command word */
    }
    *word_count = (uint8_t)((word >> 8) & 0xFFu);
    *id = (uint8_t)(word & 0xFFu);
    return true;
}

/** @brief Check if a command hands the clock to the adapter once it has been acknowledged */
static inline bool command_hands_clock_to_adapter(uint8_t id) {
    return id == 0x25 || id == 0x27 || id == 0x35 || id == 0x37;
}

/** @brief Check if a command is one a real adapter acknowledges but this adapter does not act on */
static inline bool is_undocumented_command(uint8_t id) {
    return id == 0x18 || id == 0x32 || id == 0x33 || id == 0x34 || id == 0x35 || id == 0x36 || id == 0x38 || id == 0x39;
}

/** @brief Build the first word of data sent by a client. It holds the byte count, at a bit position that depends on the client number */
static inline uint32_t client_send_header(uint8_t byte_count, uint8_t client_number) {
    return (uint32_t)byte_count << (3 + (1 + client_number) * 5);
}

/** @brief Build the first word of received data. The host's byte count is in bits 0-6, each client's is in a 5 bit field from bit 8 up */
static inline uint32_t receive_header(uint8_t host_byte_count, const uint8_t client_byte_counts[4]) {
    uint32_t word = host_byte_count & 0x7Fu;
    for (int i = 0; i < 4; i++) {
        word |= ((uint32_t)client_byte_counts[i] & 0x1Fu) << (8 + 5 * i);
    }
    return word;
}

const char *command_name(uint8_t id); /* "RESET", "SP_POLL" and so on, or "UNKNOWN_xx" */
const char *event_name(uint16_t id);  /* "DATA_AVAILABLE" and so on, or "EVENT_xx" */

#endif

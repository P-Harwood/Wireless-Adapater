#include <stdio.h>
#include "adapter_protocol.h"

/** @brief Get the name of a command to print in the log. The names are the ones librfu uses
 *
 * @param id The command id
 * @return The name, or "UNKNOWN_xx" for an id with no name
 */
const char *command_name(uint8_t id) {
    static char unknown[12]; /* Holds the text for an id with no name */
    switch (id) {
    case CMD_RESET:
        return "RESET";
    case CMD_LINK_STATUS:
        return "LINK_STATUS";
    case CMD_VERSION_STATUS:
        return "VERSION_STATUS";
    case CMD_SYSTEM_STATUS:
        return "SYSTEM_STATUS";
    case CMD_SLOT_STATUS:
        return "SLOT_STATUS";
    case CMD_CONFIG_STATUS:
        return "CONFIG_STATUS";
    case CMD_GAME_CONFIG:
        return "GAME_CONFIG";
    case CMD_SYSTEM_CONFIG:
        return "SYSTEM_CONFIG";
    case CMD_HOST_START:
        return "SC_START";
    case CMD_HOST_POLL:
        return "SC_POLL";
    case CMD_HOST_END:
        return "SC_END";
    case CMD_SEARCH_START:
        return "SP_START";
    case CMD_SEARCH_POLL:
        return "SP_POLL";
    case CMD_SEARCH_END:
        return "SP_END";
    case CMD_CONNECT_START:
        return "CP_START";
    case CMD_CONNECT_POLL:
        return "CP_POLL";
    case CMD_CONNECT_END:
        return "CP_END";
    case CMD_SEND_DATA:
        return "DATA_TX";
    case CMD_SEND_DATA_AND_WAIT:
        return "DATA_TX_AND_CHANGE";
    case CMD_RECEIVE_DATA:
        return "DATA_RX";
    case CMD_WAIT:
        return "MS_CHANGE";
    case CMD_DISCONNECT:
        return "DISCONNECT";

    /* The next six have no define, they are only named so the log can print them */
    case 0x31:
        return "TEST_MODE";
    case 0x32:
        return "CPR_START";
    case 0x33:
        return "CPR_POLL";
    case 0x34:
        return "CPR_END";
    case 0x35:
        return "UNK35";
    case 0x36:
        return "UNK36";

    case CMD_RESUME_RETRANSMIT_AND_WAIT:
        return "RESUME_RETRANSMIT_AND_CHANGE";
    case CMD_STOP_MODE:
        return "STOP_MODE";
    default:
        snprintf(unknown, sizeof unknown, "UNKNOWN_%02X", id); /* Print the id itself */
        return unknown;
    }
}

/** @brief Get the name of an event to print in the log
 *
 * @param id The event id
 * @return The name, or "EVENT_xx" for an id with no name
 */
const char *event_name(uint16_t id) {
    static char unknown[12]; /* Holds the text for an id with no name */
    switch (id) {
    case EVENT_WAIT_TIMEOUT:
        return "WAIT_TIMEOUT";
    case EVENT_DATA_AVAILABLE:
        return "DATA_AVAILABLE";
    case EVENT_DATA_PARTIAL:
        return "DATA_PARTIAL";
    case EVENT_DISCONNECTED:
        return "DISCONNECTED";
    default:
        snprintf(unknown, sizeof unknown, "EVENT_%X", id); /* Print the id itself */
        return unknown;
    }
}

/** @brief The station, the pretend second player the adapter hears on the radio
 *
 *  It builds the beacons the GBA finds in a search, accepts the join, acknowledges the GBA's name, sends its verdict,
 *  then sends one 70 byte packet every frame. The packets carry the player exchange, blocks and messages, the
 *  Mystery Gift server steps or the trade (trade_board.c).
 *
 *  In the names in this file the GBA is the child and the station is the parent.
 */
#include <stdio.h>
#include <string.h>
#include "adapter.h"
#include "station.h"
#include "trade_board.h"

/** @brief Write a 16 bit value as two bytes, low byte first */
static void write_u16(uint8_t *at, uint16_t value) {
    at[0] = (uint8_t)value;
    at[1] = (uint8_t)(value >> 8);
}

/** @brief Read a 16 bit value from two bytes, low byte first */
static uint16_t read_u16(const uint8_t *at) {
    return (uint16_t)(at[0] | at[1] << 8);
}

/** @brief Work out the CRC16 that every Mystery Gift message header carries, the same as CalcCRC16WithTable in FireRed's util.c
 *
 *  The CRC starts at 0x1121, uses the reflected polynomial 0x8408 and is inverted at the end.
 *
 * @param data The bytes of the message
 * @param size How many bytes
 * @return The CRC16
 */
static uint16_t mystery_gift_crc16(const uint8_t *data, uint32_t size) {
    uint16_t crc = 0x1121; /* Start value */
    for (uint32_t i = 0; i < size; i++) {
        crc ^= data[i]; /* Take in the next byte */
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0x8408) : (uint16_t)(crc >> 1); /* Shift one bit out, use the polynomial if it was a 1 */
        }
    }
    return (uint16_t)~crc; /* Inverted at the end */
}

/** @brief Pack the game data fields into the 13 bytes of FireRed's RfuGameData, which go inside every beacon
 *
 * @param out The 13 bytes to fill
 * @param game The fields to pack
 */
void build_rfu_game_data(uint8_t out[13], const beacon_game_data_t *game) {

    /* The first two bytes hold the language, the news and card flags, the unlock flags and the version */
    uint16_t compatibility = (uint16_t)((game->language & 0xF) | (game->has_news & 1) << 4 | (game->has_card & 1) << 5
                                        | (game->can_link_nationally & 1) << 7 | (game->has_national_dex & 1) << 8
                                        | (game->game_clear & 1) << 9 | (game->version & 0xF) << 10);
    memset(out, 0, 13);
    write_u16(&out[0], compatibility);
    write_u16(&out[2], game->trainer_id);

    /* Bytes 4 to 7 (partnerInfo) stay 0, nobody is in the station's group. Bytes 8 and 9 are tradeSpecies in 10 bits then tradeType in 6 bits */
    write_u16(&out[8], (uint16_t)((game->trade_species & 0x3FF) | (game->trade_type & 0x3F) << 10));
    out[10] = (uint8_t)((game->activity & 0x7F) | (game->started_activity & 1) << 7); /* The activity in 7 bits then the started flag */
    out[11] = (uint8_t)((game->player_gender & 1) | (game->trade_level & 0x7F) << 1); /* One bit of playerGender then 7 bits of tradeLevel */
}

/** @brief Build the six words of a beacon, laid out the way librfu's rfu_REQ_configGameData lays out the GAME_CONFIG words
 *
 *  The 24 bytes are the serial, the 13 byte game name, a checksum byte and the 8 byte user name.
 *  Bit 15 of the serial is the multiboot flag. The checksum is the sum of the first 8 bytes of both names, inverted.
 *
 * @param out The six words to fill
 * @param serial The serial the beacon carries
 * @param game_name The 13 bytes of RfuGameData
 * @param user_name The player's name, 8 bytes of Gen 3 text
 * @param multiboot true to set the multiboot flag
 */
void build_beacon_words(uint32_t out[6], uint16_t serial, const uint8_t game_name[13], const uint8_t user_name[8], bool multiboot) {
    uint8_t bytes[24];                                            /* The six words as 24 bytes */
    bytes[0] = (uint8_t)serial;                                   /* Low byte of the serial */
    bytes[1] = (uint8_t)((serial >> 8) | (multiboot ? 0x80 : 0)); /* High byte of the serial, its top bit is the multiboot flag */
    memcpy(&bytes[2], game_name, 13);                             /* The game name */

    /* The checksum byte, the sum of the first 8 bytes of both names then inverted */
    uint8_t sum = 0;
    for (int i = 0; i < 8; i++) {
        sum = (uint8_t)(sum + user_name[i] + game_name[i]);
    }
    bytes[15] = (uint8_t)~sum;
    if (multiboot) {
        bytes[14] = 0; /* A multiboot beacon has the last byte of the game name cleared */
    }
    memcpy(&bytes[16], user_name, 8); /* The user name */

    /* Pack the bytes into the six words, 4 bytes to a word with the low byte first */
    for (int i = 0; i < 6; i++) {
        out[i] = (uint32_t)bytes[4 * i] | (uint32_t)bytes[4 * i + 1] << 8 | (uint32_t)bytes[4 * i + 2] << 16 | (uint32_t)bytes[4 * i + 3] << 24;
    }
}

/** @brief Build the beacon of the station's player in the Union Room
 *
 *  It has an ordinary game's serial, the player is standing in the room and the offer is on the Trading Board.
 */
static void build_trade_beacon(station_t *station) {
    beacon_game_data_t game = station->config.game; /* Start from the configured game data */
    uint8_t game_name[13];

    /* Standing in the room. With any other activity the GBA will not join, see IsPartnerActivityIncompatible in link_rfu_2.c */
    game.activity = ACTIVITY_NONE | IN_UNION_ROOM;
    game.has_card = 0;                             /* An ordinary game has no Wonder Card to hand out */
    game.has_news = 0;                             /* And no Wonder News */
    game.trainer_id = station->trainer.trainer_id; /* Who the station is in the Union Room */
    game.player_gender = station->trainer.gender;
    game.trade_species = station->offer.species;   /* What the Trading Board shows about the offer */
    game.trade_type = station->offer.wanted_type;
    game.trade_level = station->offer.level;
    build_rfu_game_data(game_name, &game);
    build_beacon_words(station->trade_beacon_words, RFU_SERIAL_GAME, game_name, station->trainer.name, false); /* An ordinary game's serial */
}

/** @brief Split the 2 byte header of a subframe from the GBA into its fields (librfu's LLSF)
 *
 * @param bytes The two header bytes
 * @return The fields of the header
 */
child_subframe_header_t read_child_subframe_header(const uint8_t bytes[2]) {
    uint16_t value = read_u16(bytes);
    child_subframe_header_t header;
    header.payload_size = (uint8_t)(value & 0x1F);      /* Bits 0 to 4, how many bytes follow the header */
    header.phase = (uint8_t)((value >> 5) & 3);         /* Bits 5 and 6 */
    header.sequence = (uint8_t)((value >> 7) & 3);      /* Bits 7 and 8, the sequence number */
    header.is_ack = (uint8_t)((value >> 9) & 1);        /* Bit 9, set if the subframe is an acknowledgement */
    header.comm_state = (uint8_t)((value >> 10) & 0xF); /* Bits 10 to 13, one of the LCOM_ values */
    return header;
}

/** @brief Pack the fields of a subframe header from the station into its 3 bytes
 *
 * @param out The three header bytes to fill
 * @param payload_size How many bytes follow the header
 * @param sequence The sequence number
 * @param phase The phase
 * @param is_ack true if the subframe is an acknowledgement
 * @param comm_state One of the LCOM_ values
 * @param target_slots Which child slots the subframe is for, one bit each
 */
void write_parent_subframe_header(uint8_t out[3], uint8_t payload_size, uint8_t sequence, uint8_t phase, bool is_ack,
                                  uint8_t comm_state, uint8_t target_slots) {

    /* Bits 0 to 6 are the size, 9 and 10 the phase, 11 and 12 the sequence, 13 the ack flag, 14 to 17 the state and 18 to 21 the slots */
    uint32_t value = (payload_size & 0x7Fu) | (uint32_t)(phase & 3) << 9 | (uint32_t)(sequence & 3) << 11 | (uint32_t)(is_ack ? 1 : 0) << 13
                     | (uint32_t)(comm_state & 0xF) << 14 | (uint32_t)(target_slots & 0xF) << 18;
    out[0] = (uint8_t)value;
    out[1] = (uint8_t)(value >> 8);
    out[2] = (uint8_t)(value >> 16);
}

/** @brief Get the name of a kind of subframe to print in the log
 *
 * @param comm_state One of the LCOM_ values
 * @return "NULL", "NI_START", "NI", "NI_END" or "UNI", and "?" for anything else
 */
static const char *subframe_kind_name(uint8_t comm_state) {
    static const char *names[] = { "NULL", "NI_START", "NI", "NI_END", "UNI" };
    return comm_state < 5 ? names[comm_state] : "?";
}

/** @brief set the station configuration to be be a default station */
void station_default_config(station_config_t *config) {

    memset(config, 0, sizeof *config);  /* Ensure the data is wiped */

    config->serial = RFU_SERIAL_WONDER_DISTRIBUTOR; /* Serial id for a wonder card, only other option is player seriail of 0x002*/
    config->station_id = 0x2A5C;    /*random value*/
    config->trade_station_id = 0x2A5D; /* The Union Room beacon, one up from the Mystery Gift one */
    config->connect_polls_needed = 3; /* imitate a delay before accepting the connection */
    config->player_name = "STATION";

    config->game.activity = ACTIVITY_WONDER_CARD;
    config->game.language = LANGUAGE_ENGLISH;
    config->game.version = VERSION_FIRE_RED;
    config->game.has_card = 1;      /* Default distributes a wonder card so set this truthy*/
    config->game.has_news = 0;  /* Default is not distrivuting wonder news, only wonder card */
    config->game.can_link_nationally = 1;
    config->game.has_national_dex = 1;
    config->game.game_clear = 1;
    config->game.trainer_id = 0x1234; /* Arbitary id the station poses as */
}

/** @brief Start a librfu NI transfer, parent side. The station only uses it for the join verdict
 *
 *  The 7 info bytes go out first in NI_START subframes, then the data in NI subframes, then one NI_END and one NULL.
 *
 * @param transfer The transfer to set up
 * @param data The bytes to send
 * @param size How many bytes, the transfer keeps up to 8
 * @param subframe_size Size of one subframe with its 3 byte header
 */
static void ni_transfer_start(ni_transfer_t *transfer, const uint8_t *data, uint8_t size, uint8_t subframe_size) {
    memset(transfer, 0, sizeof *transfer);
    transfer->active = true;
    transfer->payload_size = (uint8_t)(subframe_size - 3); /* What is left of a subframe after its 3 byte header */
    transfer->info[0] = 0;                                 /* The dataType, 0 is user data and 1 would be a game name */
    transfer->info[1] = transfer->payload_size;            /* The payloadSize, a 16 bit value */
    transfer->info[3] = size;                              /* The dataSize, a 32 bit value */
    memcpy(transfer->data, data, size);                    /* Keep a copy of the data */
    transfer->data_size = size;
    transfer->comm_state = LCOM_NI_START;                  /* The first subframes are NI_START */
    transfer->sequence = 1;                                /* The first one has sequence number 1 */
    transfer->remaining = 7;                               /* The 7 info bytes go first */
}

/** @brief Write the subframe of the transfer that is due now. librfu sends the same subframe every frame until the GBA acknowledges it
 *
 * @param transfer The transfer being sent
 * @param out Where to write the subframe, a 3 byte header then the payload
 * @return How many bytes were written
 */
static uint8_t ni_transfer_next_subframe(const ni_transfer_t *transfer, uint8_t *out) {
    bool sending_info = transfer->comm_state == LCOM_NI_START; /* NI_START subframes carry the info bytes */
    bool sending_data = transfer->comm_state == LCOM_NI;       /* NI subframes carry the data bytes */
    const uint8_t *payload = sending_info ? &transfer->info[transfer->offset] : &transfer->data[transfer->offset];

    /* The payload is as many bytes as one subframe holds, or what is left. NI_END and NULL subframes have no payload */
    uint8_t size = 0;
    if (sending_info || sending_data) {
        size = (uint8_t)(transfer->remaining < transfer->payload_size ? transfer->remaining : transfer->payload_size);
    }
    write_parent_subframe_header(out, size, transfer->sequence, 0, false, transfer->comm_state, 1u << 0); /* Phase 0, not an ack, child slot 0 */
    memcpy(&out[3], payload, size);
    return (uint8_t)(3 + size);
}

/** @brief Move the transfer on once the GBA has acknowledged a subframe, the way librfu's rfu_STC_NI_receive_Sender does
 *
 * @param transfer The transfer being sent
 * @param ack Header of the GBA's acknowledgement
 */
static void ni_transfer_acknowledged(ni_transfer_t *transfer, const child_subframe_header_t *ack) {

    /* The ack has to name the subframe that is being sent */
    bool matches = ack->comm_state == transfer->comm_state && ack->sequence == transfer->sequence && ack->phase == 0;
    if (!transfer->active || transfer->comm_state == LCOM_NULL || !matches) {
        return; /* Not an ack this transfer is waiting for */
    }

    transfer->sequence = (uint8_t)((transfer->sequence + 1) & 3); /* The next sequence number, it wraps after 3 */
    if (transfer->comm_state == LCOM_NI_END) {
        transfer->comm_state = LCOM_NULL; /* The NI_END is through, the closing NULL is next. The sequence is 1 now, as in librfu */
        return;
    }

    /* Count off the bytes the GBA has now got */
    transfer->offset = (uint8_t)(transfer->offset + transfer->payload_size);
    transfer->remaining = (int16_t)(transfer->remaining - transfer->payload_size);
    if (transfer->remaining > 0) {
        return; /* There is more of the info or the data to send */
    }

    if (transfer->comm_state == LCOM_NI_START) { /* The info is through, the data is next */
        transfer->comm_state = LCOM_NI;
        transfer->sequence = 1;
        transfer->offset = 0;
        transfer->remaining = transfer->data_size;
    } else { /* The data is through, the NI_END is next */
        transfer->comm_state = LCOM_NI_END;
        transfer->sequence = 0;
    }
}

/** @brief Start sending the join verdict, the one byte RFU_STATUS_JOIN_GROUP_OK
 *
 *  The child in FireRed's link_rfu_2.c waits for this byte after it has sent its name. This does what the librfu
 *  call rfu_NI_setSendData(1 << slot, 8, &status, 1) does.
 */
static void start_join_verdict(station_t *station, uart_log_t *log) {
    const uint8_t join_group_ok = RFU_STATUS_JOIN_GROUP_OK;
    ni_transfer_start(&station->join_verdict, &join_group_ok, 1, 8); /* One byte of data in subframes of 8 bytes */
    station->join_verdict_started = true;                            /* So that it is only started once in a session */
    uart_log_message(log, LOG_INFO, "station: child's name received, sending RFU_STATUS_JOIN_GROUP_OK");
}

/** @brief Build the ack for a data subframe from the GBA. It goes out at the start of the station's next frame
 *
 * @param station The station
 * @param header Header of the subframe to acknowledge
 * @param log The log to write to
 */
static void queue_ack_for_child(station_t *station, const child_subframe_header_t *header, uart_log_t *log) {

    /* An ack is a header with no payload, it repeats the sequence, phase and state of the subframe it answers */
    write_parent_subframe_header(station->ack_for_child, 0, header->sequence, header->phase, true, header->comm_state, 1u << 0);
    station->ack_for_child_waiting = true; /* Picked up by send_next_frame() for the next frame */
    uart_log_message(log, LOG_INFO, "station acks child packet n=%u phase=%u commState=%u with %02x%02x%02x", header->sequence, header->phase,
                     header->comm_state, station->ack_for_child[0], station->ack_for_child[1], station->ack_for_child[2]);
}

/** @brief Start sending a block to the GBA, the way a parent's link.c sends one. The Mystery Gift server and trade_board.c both use it
 *
 * @param block The block to set up
 * @param data The bytes to send, only the pointer is kept
 * @param size How many bytes
 */
void outgoing_block_start(outgoing_block_t *block, const uint8_t *data, uint16_t size) {
    block->data = data;
    block->size = size;
    block->pieces = (uint8_t)((size + 11) / 12); /* Each piece is 12 bytes, rounded up */
    block->packets_sent = 0;
    block->active = true;
}

/** @brief Fill player slot 0 of this frame's packet with the next part of the block
 *
 *  A block goes out as SEND_BLOCK_INIT three times, as a real parent does, then one SEND_BLOCK for each piece.
 *  After that comes a gap of packets with slot 0 left empty, FireRed has to take the block before the next one is announced.
 *
 * @param block The block being sent
 * @param slot0 Player slot 0 of the packet
 * @return true once the block and the gap after it are over
 */
bool outgoing_block_next_packet(outgoing_block_t *block, uint8_t *slot0) {
    if (block->packets_sent >= SEND_BLOCK_INIT_REPEATS + block->pieces + BLOCK_GAP_PACKETS) {
        block->active = false; /* The block and the gap after it are over */
        return true;
    }
    if (block->packets_sent < SEND_BLOCK_INIT_REPEATS) { /* The first packets announce the block */
        write_u16(&slot0[0], RFUCMD_SEND_BLOCK_INIT);
        slot0[2] = block->pieces; /* How many pieces follow */
        slot0[4] = 0x80;          /* The owner of the block, player 0 plus 0x80 */
    } else if (block->packets_sent < SEND_BLOCK_INIT_REPEATS + block->pieces) { /* Then one piece in each packet */
        uint8_t piece = (uint8_t)(block->packets_sent - SEND_BLOCK_INIT_REPEATS);
        write_u16(&slot0[0], (uint16_t)(RFUCMD_SEND_BLOCK | piece)); /* The piece number is the low byte of the command */
        for (uint8_t i = 0; i < 12; i++) {
            uint16_t at = (uint16_t)(piece * 12 + i);
            slot0[2 + i] = at < block->size ? block->data[at] : 0; /* The last piece is filled up with zeros */
        }
    }
    block->packets_sent++; /* A packet in the gap is only counted, slot 0 stays empty */
    return false;
}

/** @brief Start sending a Mystery Gift message to the GBA, as mystery_gift_link.c in FireRed sends one
 *
 *  A message is a 6 byte header block (ident, CRC16 and size), then the data in blocks of up to 252 bytes.
 *
 * @param message The message to set up
 * @param ident One of the MG_LINKID_ values, it says what the message is
 * @param data The bytes of the message, only the pointer is kept
 * @param size How many bytes
 */
static void outgoing_message_start(outgoing_message_t *message, uint16_t ident, const uint8_t *data, uint16_t size) {
    write_u16(&message->header[0], ident);
    write_u16(&message->header[2], mystery_gift_crc16(data, size)); /* The CRC16 of the whole message */
    write_u16(&message->header[4], size);
    message->data = data;
    message->size = size;
    message->offset = 0; /* None of the data has gone out yet */
    message->active = true;
    outgoing_block_start(&message->block, message->header, 6); /* The header goes first, as a block of its own */
}

/** @brief Fill player slot 0 with the next part of the message. When a block is over, the next block of the message is started
 *
 * @param message The message being sent
 * @param slot0 Player slot 0 of the packet
 * @return true once the whole message has gone out
 */
static bool outgoing_message_next_packet(outgoing_message_t *message, uint8_t *slot0) {
    if (!outgoing_block_next_packet(&message->block, slot0)) {
        return false; /* The current block is still going out */
    }
    if (message->offset >= message->size) {
        message->active = false; /* That was the last block */
        return true;
    }

    /* Start the next block with up to 252 bytes of the data */
    uint16_t size = (uint16_t)(message->size - message->offset > 252 ? 252 : message->size - message->offset);
    outgoing_block_start(&message->block, message->data + message->offset, size);
    message->offset = (uint16_t)(message->offset + size);
    return false;
}

/** @brief A block from the GBA is complete, add it to the Mystery Gift message it belongs to
 *
 *  The first block of a message is its header, the blocks after it are the data. When all the data is in, the CRC16
 *  is checked and the ident of the message is kept in last_complete_ident for the server.
 *
 * @param incoming The GBA's blocks and messages
 * @param block_size How many bytes the block holds
 * @param log The log to write to
 */
static void incoming_block_complete(incoming_messages_t *incoming, uint16_t block_size, uart_log_t *log) {

    /* The header block, it holds the ident, the CRC16 and the size of the message */
    if (!incoming->header_received) {
        incoming->ident = read_u16(&incoming->block[0]);
        incoming->crc = read_u16(&incoming->block[2]);
        incoming->size = read_u16(&incoming->block[4]);
        incoming->received = 0;
        if (incoming->size == 0 || incoming->size > sizeof incoming->message) {
            uart_log_message(log, LOG_WARNING, "child message %u: bad size %u", incoming->ident, incoming->size);
            return; /* The message cannot be kept, the next block is taken as a header again */
        }
        incoming->header_received = true; /* The blocks that follow are the data */
        return;
    }

    /* A data block. Only the bytes that still belong to the message are copied, a block can hold more than that */
    uint16_t size = (uint16_t)(incoming->size - incoming->received < block_size ? incoming->size - incoming->received : block_size);
    memcpy(&incoming->message[incoming->received], incoming->block, size);
    incoming->received = (uint16_t)(incoming->received + size);
    if (incoming->received < incoming->size) {
        return; /* More data blocks to come */
    }

    /* The whole message is in, check its CRC16 */
    incoming->header_received = false; /* The next block is a header again */
    bool crc_ok = mystery_gift_crc16(incoming->message, incoming->size) == incoming->crc;
    uart_log_message(log, LOG_INFO, "child message ident %u, %u bytes, crc %s", incoming->ident, incoming->size, crc_ok ? "ok" : "BAD");
    if (crc_ok) {
        incoming->last_complete_ident = incoming->ident; /* The server looks here for the message it is waiting for */
    }
}

/** @brief Handle a SEND_BLOCK_INIT or SEND_BLOCK command from the GBA and put the pieces back together into a block
 *
 * @param station The station
 * @param command The command in the GBA's packet
 * @param log The log to write to
 */
static void child_block_piece(station_t *station, const uint8_t *command, uart_log_t *log) {
    incoming_messages_t *incoming = &station->from_child;
    uint16_t word = read_u16(command); /* The command word */

    /* SEND_BLOCK_INIT announces a block and says how many pieces it has */
    if (word == RFUCMD_SEND_BLOCK_INIT) {
        if (incoming->receiving_block) {
            return; /* Already receiving this block, the GBA repeats SEND_BLOCK_INIT until it sees its own echo */
        }
        incoming->pieces = command[2];
        incoming->pieces_received = 0;
        incoming->receiving_block = true;
        if (station->session == SESSION_TRADE) {
            trade_board_block_started(station); /* The trade counts the blocks the GBA has started */
        }
        return;
    }

    if ((word & 0xFF00) != RFUCMD_SEND_BLOCK || !incoming->receiving_block) {
        return; /* Not a piece of a block, or no block has been announced */
    }

    uint8_t piece = (uint8_t)(word & 0xFF); /* The piece number is the low byte of the command word */
    if (piece >= 21 || piece >= incoming->pieces) {
        return; /* Not a piece of this block. 21 pieces of 12 bytes is all the 252 byte buffer holds */
    }
    memcpy(&incoming->block[piece * 12], &command[2], 12); /* Each piece is 12 bytes */
    incoming->pieces_received |= 1u << piece;              /* One bit for each piece that has come in */
    if (incoming->pieces_received != (1u << incoming->pieces) - 1) {
        return; /* Some pieces are still missing */
    }

    /* Every piece is in, the block is complete */
    incoming->receiving_block = false;
    if (station->session == SESSION_TRADE) {
        trade_board_block_received(station, incoming->block, incoming->pieces, log); /* The trade uses the blocks as they are */
    } else {
        incoming_block_complete(incoming, (uint16_t)(incoming->pieces * 12), log); /* In a Mystery Gift session the blocks make up messages */
    }
}

/** @brief Start sending a Mystery Gift message from the server and log it
 *
 * @param station The station
 * @param ident One of the MG_LINKID_ values
 * @param data The bytes of the message
 * @param size How many bytes
 * @param what What the log calls the message
 * @param log The log to write to
 */
static void server_send_message(station_t *station, uint16_t ident, const uint8_t *data, uint16_t size, const char *what, uart_log_t *log) {
    outgoing_message_start(&station->server.message, ident, data, size);
    uart_log_message(log, LOG_INFO, "server: sending %s (ident %u, %u bytes)", what, ident, size);
}

/** @brief Run the Mystery Gift server for one packet, anything it sends goes into player slot 0
 *
 *  The steps follow FireRed's gMysteryGiftServerScript_SendWonderCard, the branch for a client that has no card yet.
 *  A SENDING step is followed by the next step in the list (station.h) once its message is out.
 *
 * @param station The station
 * @param slot0 Player slot 0 of this frame's packet
 * @param log The log to write to
 */
static void mystery_gift_server_fill_slot(station_t *station, uint8_t *slot0, uart_log_t *log) {
    mystery_gift_server_t *server = &station->server;
    if (server->packets_to_wait) {
        server->packets_to_wait--; /* Still waiting, slot 0 stays empty in this packet */
        return;
    }
    if (server->message.active) {
        if (outgoing_message_next_packet(&server->message, slot0)) {
            server->packets_to_wait = MESSAGE_GAP_PACKETS; /* The message is out, wait while the client script moves on to its next receive */
            server->step++;                                /* On to the step after the SENDING step */
        }
        return;
    }
    switch (server->step) {
    case SERVER_SENDING_GAME_DATA_SCRIPT: /* The first client script makes FireRed send its game data */
        server_send_message(station, MG_LINKID_CLIENT_SCRIPT, client_script_send_game_data, sizeof client_script_send_game_data,
                            "client script: send your game data", log);
        break;
    case SERVER_WAITING_FOR_GAME_DATA:
        if (station->from_child.last_complete_ident != MG_LINKID_GAME_DATA) {
            break; /* The game data has not come in yet */
        }
        station->from_child.last_complete_ident = 0; /* The message has been dealt with */
        server->step++;
        uart_log_message(log, LOG_INFO, "server: game data received, sending the card \"%s\"", station->gift.name);
        break;
    case SERVER_SENDING_SAVE_CARD_SCRIPT: /* The second client script makes FireRed save the card and the RAM script that follow */
        server_send_message(station, MG_LINKID_CLIENT_SCRIPT, client_script_save_card, sizeof client_script_save_card,
                            "client script: save the card", log);
        break;
    case SERVER_SENDING_CARD:
        server_send_message(station, MG_LINKID_CARD, station->gift.card, WONDER_CARD_SIZE, "the Wonder Card", log);
        break;
    case SERVER_SENDING_RAM_SCRIPT:
        server_send_message(station, MG_LINKID_RAM_SCRIPT, station->gift.ram_script, station->gift.ram_script_size, "the RAM script", log);
        break;
    case SERVER_WAITING_FOR_READY_END:
        if (station->from_child.last_complete_ident != MG_LINKID_READY_END) {
            break; /* FireRed has not sent READY_END yet */
        }
        station->from_child.last_complete_ident = 0; /* The message has been dealt with */
        server->step++;                              /* The step is now SERVER_DONE */
        uart_log_message(log, LOG_INFO, "server: READY_END from the client: Wonder Card delivered");
        break;
    default: /* SERVER_WAITING_FOR_STANDBY and SERVER_DONE send nothing */
        break;
    }
}

/** @brief Build the station's player block, laid out as LocalLinkPlayerToBlock in FireRed's link.c does
 *
 *  The block is the text "GameFreak inc.", a LinkPlayer record, then "GameFreak inc." again. The receiver checks both texts.
 *
 * @param station The station
 * @param name The player's name, 8 bytes of Gen 3 text
 * @param trainer_id The 32 bit trainer id, the secret id is its high half
 * @param gender 0 male, 1 female
 */
static void build_player_block(station_t *station, const uint8_t name[8], uint32_t trainer_id, uint8_t gender) {
    uint8_t *block = station->player_block;
    memset(block, 0, sizeof station->player_block);
    memcpy(&block[0], "GameFreak inc.", 15);             /* The text with its terminating zero */
    write_u16(&block[16], 0x4000 + VERSION_FIRE_RED);    /* The version field */
    write_u16(&block[18], 0x8000);                       /* The field lp_field_2 */
    write_u16(&block[20], (uint16_t)trainer_id);         /* Low half of trainerId */
    write_u16(&block[22], (uint16_t)(trainer_id >> 16)); /* High half of trainerId */
    memcpy(&block[24], name, 8);                         /* The name, 7 characters and a terminator */
    block[32] = 0x11;                                    /* The progressFlags, national dex and can link */
    block[34] = 0x11;                                    /* The copy of progressFlags */
    block[35] = gender;                                  /* The gender */
    write_u16(&block[42], LANGUAGE_ENGLISH);             /* The language */
    memcpy(&block[44], "GameFreak inc.", 15);            /* The same text again after the record */
}

/** @brief Queue a command that goes out in player slot 0 for a number of packets, used for the reply to a standby or close request
 *
 * @param station The station
 * @param word The command word
 * @param argument The 16 bit value after the command word
 * @param repeats How many packets carry the command
 */
static void queue_one_off_command(station_t *station, uint16_t word, uint16_t argument, uint8_t repeats) {
    memset(station->one_off_command, 0, sizeof station->one_off_command);
    write_u16(&station->one_off_command[0], word);
    write_u16(&station->one_off_command[2], argument);
    station->one_off_command_repeats = repeats;
}

/** @brief Fill player slot 0 of this frame's packet with the station's own command
 *
 *  First comes the parent's side of FireRed's Task_PlayerExchange. player_exchange_step counts the packets
 *      0 to 5    Nothing. For about 100 ms the GBA's exchange task starts and prepares its block
 *      6 to 8    SEND_PLAYER_IDS
 *      9         SEND_BLOCK_REQ, asks everyone for their player block
 *      10 to 12  SEND_BLOCK_INIT for the station's player block
 *      13 to 29  SEND_BLOCK, the 17 pieces of the station's player block
 *  After that a one-off reply goes out if one is queued, otherwise the trade or the Mystery Gift server fills the slot.
 *
 * @param station The station
 * @param slot0 Player slot 0 of the packet, all zeros when this is called
 * @param log The log to write to
 */
static void fill_parent_command(station_t *station, uint8_t *slot0, uart_log_t *log) {
    uint8_t step = station->player_exchange_step;
    if (step < 6) {
        return; /* Nothing for about 100 ms, the GBA's exchange task starts and prepares its block in that time */
    }
    if (step < 9) {
        write_u16(&slot0[0], RFUCMD_SEND_PLAYER_IDS);
        slot0[2] = 2; /* There are 2 players */
        slot0[4] = 1; /* The GBA in child slot 0 is player 1 */
        if (step == 6) {
            uart_log_message(log, LOG_INFO, "station: player IDs (2 players, the child is player 1)");
        }
    } else if (step == 9) {
        write_u16(&slot0[0], RFUCMD_SEND_BLOCK_REQ); /* A request of type 0 asks for everyone's 200 byte player block */
        uart_log_message(log, LOG_INFO, "station: requesting everyone's player block");
    } else if (step < 13) {
        write_u16(&slot0[0], RFUCMD_SEND_BLOCK_INIT);
        slot0[2] = PLAYER_BLOCK_PIECES; /* How many pieces follow */
        slot0[4] = 0x80;                /* The owner of the block, player 0 plus 0x80 */
        if (step == 10) {
            uart_log_message(log, LOG_INFO, "station: sending its player block (%u packets)", PLAYER_BLOCK_PIECES);
        }
    } else if (step < 13 + PLAYER_BLOCK_PIECES) {
        uint8_t piece = (uint8_t)(step - 13); /* Which piece of the player block this packet carries */
        write_u16(&slot0[0], (uint16_t)(RFUCMD_SEND_BLOCK | piece));
        memcpy(&slot0[2], &station->player_block[piece * 12], 12); /* Each piece is 12 bytes */
        if (piece == PLAYER_BLOCK_PIECES - 1) {
            uart_log_message(log, LOG_INFO, "station: player block sent");
        }
    } else if (station->one_off_command_repeats) { /* A reply to a standby or close request is waiting */
        memcpy(slot0, station->one_off_command, RFU_CHILD_PACKET_SIZE);
        station->one_off_command_repeats--;
    } else if (station->session == SESSION_TRADE) {
        trade_board_fill_slot(station, slot0, log);
    } else {
        mystery_gift_server_fill_slot(station, slot0, log);
    }
}

/** @brief Build the station's packet for this frame, a UNI subframe with 70 bytes after its header
 *
 *  The 70 bytes are laid out as FireRed's gRfu.recvCmds, 5 player slots of 7 words (14 bytes) each. Slot 0 is the
 *  station's own command. Slot 1 is the GBA's, it echoes the packet the GBA sent last and does so only once, as
 *  RfuMain2_Parent in link_rfu_2.c does.
 *
 * @param station The station
 * @param out Where to write the subframe
 * @param log The log to write to
 * @return How many bytes were written
 */
static uint8_t build_parent_packet(station_t *station, uint8_t *out, uart_log_t *log) {
    uint8_t *packet = &out[3]; /* The 70 bytes start after the 3 byte header */
    memset(packet, 0, RFU_PARENT_PACKET_SIZE);

    /* Echo the GBA's last packet in player slot 1, then wipe it so it is only echoed once */
    memcpy(&packet[1 * RFU_CHILD_PACKET_SIZE], station->child_packet, RFU_CHILD_PACKET_SIZE);
    memset(station->child_packet, 0, sizeof station->child_packet);

    fill_parent_command(station, &packet[0], log); /* The station's own command goes in player slot 0 */
    write_parent_subframe_header(out, RFU_PARENT_PACKET_SIZE, 0, 0, false, LCOM_UNI, 1u << 0); /* A UNI subframe has no sequence number and no ack */
    if (station->player_exchange_step < 255) {
        station->player_exchange_step++; /* Count the packets for the player exchange, stopping at 255 */
    }
    station->packets_sent++;
    return (uint8_t)(3 + RFU_PARENT_PACKET_SIZE);
}

/** @brief Log the bytes of a packet from the GBA as hex */
static void log_child_packet(const uint8_t *packet, uint8_t size, uart_log_t *log) {
    char hex[3 * RFU_CHILD_PACKET_SIZE + 1] = ""; /* Three characters for each byte and a terminating zero */
    for (uint8_t i = 0; i < size; i++) {
        snprintf(&hex[3 * i], 4, " %02X", packet[i]); /* A space and two hex digits */
    }
    uart_log_message(log, LOG_INFO, "child UNI:%s", hex);
}

/** @brief Handle the command in the GBA's packet, once the GBA has joined
 *
 * @param station The station
 * @param command The GBA's packet, the command word then its arguments
 * @param log The log to write to
 */
static void child_command_received(station_t *station, const uint8_t *command, uart_log_t *log) {
    uint16_t word = read_u16(command);         /* The command word */
    uint16_t argument = read_u16(&command[2]); /* The 16 bit value after it */
    if (word == RFUCMD_READY_EXIT_STANDBY) {

        /* A standby, Rfu_LinkStandby in FireRed. Every player says it is ready and the counts have to be in step */
        if (argument != station->standby_count) {
            return; /* Not the count the station is at */
        }
        queue_one_off_command(station, RFUCMD_READY_EXIT_STANDBY, station->standby_count, 2); /* Say ready with the same count, in 2 packets */
        station->standby_count++; /* The next standby has the next count */

        /* The first standby of a Mystery Gift session starts the server, after a wait while FireRed's Mystery Gift client is being created */
        if (station->session == SESSION_MYSTERY_GIFT && station->server.step == SERVER_WAITING_FOR_STANDBY) {
            station->server.step = SERVER_SENDING_GAME_DATA_SCRIPT;
            station->server.packets_to_wait = SERVER_START_PACKETS;
        }
        uart_log_message(log, LOG_INFO, "station: standby %u answered", argument);
    } else if (word == RFUCMD_READY_CLOSE_LINK) {

        /* The client is done. Everyone says ready, then the GBA disconnects */
        queue_one_off_command(station, RFUCMD_READY_CLOSE_LINK, station->standby_count, 2);
        uart_log_message(log, LOG_INFO, "station: the child is closing the link");
        if (station->session == SESSION_TRADE) {
            trade_board_link_closing(station, log); /* The trade is complete if the GBA closes the link after saving */
        }
    } else if (station->session == SESSION_TRADE && (word & 0xFF00) == RFUCMD_SEND_PACKET) {
        trade_board_activity_request(station, command, log); /* In the Union Room a SEND_PACKET says what the GBA wants to do */
    } else if (station->session == SESSION_TRADE || station->server.step != SERVER_WAITING_FOR_STANDBY) {

        /* Anything else may be a piece of a block. In a Mystery Gift session the blocks before the standby are the player exchange, so skip them */
        child_block_piece(station, command, log);
    }
}

/** @brief Handle one subframe of a frame from the GBA
 *
 *  A UNI subframe is the GBA's packet, it comes once per frame after the GBA has joined. An ack is for a subframe of
 *  the join verdict. A NULL is the end of the GBA's name transfer. Anything else is a data subframe of the name
 *  transfer and gets an ack.
 *
 * @param station The station
 * @param header Header of the subframe
 * @param payload The bytes after the header
 * @param log The log to write to
 */
static void child_subframe_received(station_t *station, const child_subframe_header_t *header, const uint8_t *payload, uart_log_t *log) {

    /* The GBA's packet, once per frame after it has joined */
    if (header->comm_state == LCOM_UNI) {
        uint8_t size = header->payload_size < RFU_CHILD_PACKET_SIZE ? header->payload_size : RFU_CHILD_PACKET_SIZE; /* At most 14 bytes */
        station->packets_received++;

        /* The top 3 bits of the first byte are a sequence number. Only packets with a command carry one */
        if (payload[1] != 0) {
            uint8_t sequence = (uint8_t)(payload[0] >> 5);
            if (station->child_packet_seen && sequence != ((station->child_sequence + 1) & 7)) {
                uart_log_message(log, LOG_WARNING, "child packet sequence %u after %u", sequence, station->child_sequence);
            }
            station->child_sequence = sequence;
        }
        memcpy(station->child_packet, payload, size); /* Keep the packet, the station's next packet echoes it */
        station->child_packet[0] &= 0x1F;             /* Strip the sequence number, a parent does that before echoing (RfuMain2_Parent) */

        /* Log the first packet, after that only a packet that has changed as one comes every frame */
        if (!station->child_packet_seen || memcmp(station->child_packet_logged, station->child_packet, size) != 0) {
            log_child_packet(station->child_packet, size, log);
        }
        memcpy(station->child_packet_logged, station->child_packet, size);
        child_command_received(station, station->child_packet, log); /* Act on the command in the packet */
        station->child_packet_seen = true;
        return;
    }

    /* The GBA acknowledges a subframe of the join verdict */
    if (header->is_ack) {
        ni_transfer_acknowledged(&station->join_verdict, header);
        return;
    }

    /* A NULL is the end of the GBA's name transfer */
    if (header->comm_state == LCOM_NULL) {
        if (station->session == SESSION_TRADE && !station->sending_every_frame) {
            station->sending_every_frame = true; /* The Union Room has no verdict, so the packets start now */
            station->empty_read_due = true;      /* After one empty read, the GBA's first read after its NULL has to hold nothing */
            uart_log_message(log, LOG_INFO, "station: child joined the Union Room player: one empty read, then the parent's packet every frame");
        } else if (station->session == SESSION_MYSTERY_GIFT && !station->join_verdict_started) {
            start_join_verdict(station, log); /* In a Mystery Gift session the GBA waits for the verdict */
        }
        return;
    }

    queue_ack_for_child(station, header, log); /* A data subframe of the GBA's name transfer, acknowledge it */
}

/** @brief Build the station's frame for this exchange and give it to the adapter for the GBA to read
 *
 *  An ack that is waiting goes first. After it comes one of these
 *      1. The next subframe of the join verdict, while that transfer is active
 *      2. Nothing at all, when an empty read is due
 *      3. The station's packet, once the GBA has joined and a frame has passed since the last packet
 *
 *  The empty read is the GBA's first read after the NULL that ends its name transfer, in the Union Room where there is
 *  no verdict. librfu sets the child's packet buffer in the callback of that read, so the station's packets start at
 *  the read after it.
 *
 * @param station The station
 * @param adapter The adapter, it keeps the frame until the GBA reads it
 */
static void send_next_frame(station_t *station, adapter_t *adapter) {
    uint8_t frame[MAX_HOST_SEND_BYTES] = { 0 };
    uint8_t length = 0;      /* How many bytes of the frame are used */
    bool empty_read = false; /* True if the GBA should read and get nothing */

    /* An ack for the GBA's last data subframe goes first */
    if (station->ack_for_child_waiting) {
        memcpy(frame, station->ack_for_child, 3);
        length = 3;
        station->ack_for_child_waiting = false;
    }

    if (station->join_verdict.active) {

        /* The next subframe of the join verdict. The same one goes out until the GBA acknowledges it */
        uint8_t subframe_length = ni_transfer_next_subframe(&station->join_verdict, &frame[length]);
        uart_log_message(adapter->log, LOG_INFO, "station sends %s n=%u (%u data bytes)", subframe_kind_name(station->join_verdict.comm_state),
                         station->join_verdict.sequence, subframe_length - 3u);
        length = (uint8_t)(length + subframe_length);

        /* The closing NULL only goes out once, after it the station sends its packet every frame */
        if (station->join_verdict.comm_state == LCOM_NULL) {
            station->join_verdict.active = false;
            station->sending_every_frame = true;
            uart_log_message(adapter->log, LOG_INFO, "station: child joined, sending the parent's packet every frame");
        }
    } else if (station->empty_read_due) {

        /* This read holds nothing. librfu sets the child's packet buffer in its callback, so the station's packets start at the next read */
        station->empty_read_due = false;
        empty_read = true;
    } else if (station->sending_every_frame && adapter->now_ms - station->last_packet_ms >= PARENT_FRAME_MS) {

        /* The station's packet, no more than one per GBA frame. FireRed only takes one per frame and its queue must not fill up */
        station->last_packet_ms = adapter->now_ms;
        length = (uint8_t)(length + build_parent_packet(station, &frame[length], adapter->log));
        if (station->packets_sent % 300 == 0) { /* A line in the log every 300 packets shows the link is alive */
            uart_log_message(adapter->log, LOG_INFO, "station: %u packets sent, %u received from the child",
                             station->packets_sent, station->packets_received);
        }
    }

    if ((length || empty_read) && adapter->role == ROLE_CLIENT) {
        adapter_give_data_to_gba(adapter, frame, length); /* For an empty read the length is 0, the GBA is told to read and gets nothing */
    }
}

/** @brief Radio function, called when the adapter is reset. Ends the session and takes over a gift or an offer uploaded during it
 *
 * @param adapter Not used
 * @param radio The station's radio
 */
static void on_adapter_reset(adapter_t *adapter, radio_t *radio) {
    (void)adapter;
    station_t *station = radio->station;

    /* The gift */
    if (station->server.step == SERVER_DONE && !station->stay_armed) {
        station->gift.loaded = false; /* One card per upload, the delivered gift is used up */
    }
    if (station->next_gift.loaded) { /* A gift uploaded during the last session takes over now */
        station->gift = station->next_gift;
        station->next_gift.loaded = false;
    }

    /* The offer */
    if (station->session == SESSION_TRADE && trade_board_done(station) && !station->stay_on_board) {
        station->offer.loaded = false; /* One trade per upload */
    }
    if (station->next_offer.loaded) { /* An offer uploaded during the last session goes on the board now */
        station->offer = station->next_offer;
        station->next_offer.loaded = false;
        build_trade_beacon(station); /* The beacon has to show the new offer */
    }

    /* Forget everything about the last session */
    station->client_joined = false;
    station->session = SESSION_NONE;
    station->ack_for_child_waiting = false;
    memset(&station->join_verdict, 0, sizeof station->join_verdict);
    station->join_verdict_started = false;
    station->sending_every_frame = false;
    station->empty_read_due = false;
    station->last_packet_ms = 0;
    station->packets_sent = 0;
    station->packets_received = 0;
    memset(station->child_packet, 0, sizeof station->child_packet);
    memset(station->child_packet_logged, 0, sizeof station->child_packet_logged);
    station->child_packet_seen = false;
    station->child_sequence = 7; /* The GBA's counter starts at 0, as if 7 came before it */
    station->player_exchange_step = 0;
    station->one_off_command_repeats = 0;
    station->standby_count = 0;
    memset(&station->from_child, 0, sizeof station->from_child);
    memset(&station->server, 0, sizeof station->server); /* The server is back at SERVER_WAITING_FOR_STANDBY */
    memset(&station->trade, 0, sizeof station->trade);
}

/** @brief Radio function, called while the GBA waits for the board. Sends the station's next packet if the GBA has nothing left to read */
static void on_gba_waiting(adapter_t *adapter, radio_t *radio) {
    station_t *station = radio->station;

    /* Only once the packets have started, and only when no earlier frame is still waiting to be read */
    if (station->sending_every_frame && !adapter->data_for_gba_is_new && adapter->data_for_gba_size == 0) {
        send_next_frame(station, adapter);
    }
}

/** @brief Add one beacon to a search result
 *
 * @param entry The entry of the search result to fill
 * @param id The id of the beacon
 * @param words The six beacon words
 * @param slot_free true while no GBA has joined
 */
static void add_broadcast(broadcast_t *entry, uint16_t id, const uint32_t words[6], bool slot_free) {
    entry->id = id;
    entry->next_free_slot = slot_free ? 0 : 0xFF; /* Slot 0 is the free one, 0xFF when there is none */
    memcpy(entry->words, words, sizeof entry->words);
}

/** @brief Radio function, lists the beacons the GBA finds in a search. One for the gift and one for the offer, each only if it is loaded
 *
 * @param adapter Not used
 * @param radio The station's radio
 * @param list The search result to fill
 * @return How many beacons were added
 */
static int list_broadcasts(adapter_t *adapter, radio_t *radio, broadcast_t list[4]) {
    (void)adapter;
    station_t *station = radio->station;
    int count = 0;

    /* The beacon FireRed's Mystery Gift search finds */
    if (station->gift.loaded) {
        add_broadcast(&list[count++], station->config.station_id, station->beacon_words, !station->client_joined);
    }

    /* The beacon the Union Room finds */
    if (station->offer.loaded) {
        add_broadcast(&list[count++], station->config.trade_station_id, station->trade_beacon_words, !station->client_joined);
    }
    return count; /* 0 when unarmed, with no beacon FireRed's search finds nothing */
}

/** @brief Radio function, the GBA connects to one of the station's beacons. Which one decides what the session is and who the station is in it
 *
 * @param adapter Not used
 * @param radio The station's radio
 * @param target_id The id of the beacon the GBA connects to
 * @return The GBA's client number, which is 0, or -1 if the join is refused
 */
static int on_join_request(adapter_t *adapter, radio_t *radio, uint16_t target_id) {
    (void)adapter;
    station_t *station = radio->station;
    station->session = SESSION_NONE; /* A refused join leaves no session, so join_progress() turns it down */

    /* The Mystery Gift beacon */
    if (target_id == station->config.station_id && station->gift.loaded) {
        station->session = SESSION_MYSTERY_GIFT;
        build_player_block(station, station->user_name, 0x12345678, 0); /* The configured name with a fixed trainer id, male */
        return 0;
    }

    /* The Union Room beacon, the station is the trainer set with station_set_trainer() */
    if (target_id == station->config.trade_station_id && station->offer.loaded) {
        station->session = SESSION_TRADE;
        build_player_block(station, station->trainer.name, station->trainer.trainer_id | (uint32_t)station->trainer.secret_id << 16,
                           station->trainer.gender);
        trade_board_start(station); /* Build the trade's blocks and start at its first step */
        return 0;
    }
    return -1; /* Not one of the station's beacons, or nothing is loaded for it */
}

/** @brief Radio function, called each time the GBA polls the connection it asked for
 *
 * @param adapter The adapter, it counts the polls
 * @param radio The station's radio
 * @return -2 if the join was refused, -1 while still connecting, otherwise the GBA's client number which is 0
 */
static int join_progress(adapter_t *adapter, radio_t *radio) {
    station_t *station = radio->station;
    if (station->session == SESSION_NONE) {
        return -2; /* The join was turned down in on_join_request() */
    }
    if (adapter->connect_polls < station->config.connect_polls_needed) {
        return -1; /* Not enough polls yet, this is the delay the station imitates */
    }
    station->client_joined = true;
    return 0;
}

/** @brief Radio function, the GBA has sent a frame with a 0x24 or 0x25 command. Handles each subframe in it then sends the station's frame
 *
 * @param adapter The adapter
 * @param radio The station's radio
 * @param data The bytes of the frame
 * @param size How many bytes
 * @param then_wait Not used
 */
static void on_gba_sent_data(adapter_t *adapter, radio_t *radio, const uint8_t *data, uint8_t size, bool then_wait) {
    (void)then_wait;
    station_t *station = radio->station;

    /* A frame can hold several subframes, each one is a 2 byte header then its payload */
    for (uint8_t position = 0; position + 2 <= size;) {
        child_subframe_header_t header = read_child_subframe_header(&data[position]);
        if (header.payload_size > size - position - 2) {
            header.payload_size = (uint8_t)(size - position - 2); /* The payload cannot run past the end of the frame */
        }
        child_subframe_received(station, &header, &data[position + 2], adapter->log);
        position = (uint8_t)(position + 2 + header.payload_size); /* On to the next subframe */
    }
    send_next_frame(station, adapter); /* Answer with the station's own frame */
}

/** @brief Set up the station from its configuration and fill in the radio functions the adapter calls
 *
 * @param station The station to set up
 * @param config The configuration, the station keeps a copy
 * @return The radio to give to adapter_init()
 */
radio_t *station_init(station_t *station, const station_config_t *config) {
    const char *name = config->player_name ? config->player_name : "STATION"; /* The name is STATION if the configuration has none */
    memset(station, 0, sizeof *station);
    station->config = *config;
    build_rfu_game_data(station->game_name, &config->game); /* The game data of the Mystery Gift beacon */
    gen3_text(station->user_name, 8, name);                 /* The name as Gen 3 text */
    build_beacon_words(station->beacon_words, config->serial, station->game_name, station->user_name, false); /* The Mystery Gift beacon */
    build_player_block(station, station->user_name, 0x12345678, 0);
    station_set_trainer(station, name, config->game.trainer_id, 0x5678, 0); /* The trainer in the Union Room, this builds the trade beacon too */

    /* The functions the adapter calls */
    station->radio.on_adapter_reset = on_adapter_reset;
    station->radio.on_gba_waiting = on_gba_waiting;
    station->radio.list_broadcasts = list_broadcasts;
    station->radio.on_join_request = on_join_request;
    station->radio.join_progress = join_progress;
    station->radio.on_gba_sent_data = on_gba_sent_data;
    station->radio.list_new_clients = NULL; /* The station never has clients of its own */
    station->radio.station = station;       /* How the radio functions find the station again */
    return &station->radio;
}

/** @brief Work out the phase from the station's state, the LED and the status line follow it
 *
 * @param station The station
 * @return The phase the station is in
 */
station_phase_t station_phase(const station_t *station) {
    if (!station->gift.loaded && !station->offer.loaded) {
        return STATION_UNARMED; /* Nothing to hand out */
    }
    if (!station->client_joined) {
        return STATION_ARMED; /* Waiting for a GBA */
    }
    bool done = station->session == SESSION_TRADE ? trade_board_done(station) : station->server.step == SERVER_DONE;
    return done ? STATION_DELIVERED : STATION_DELIVERING; /* Delivering while the server script or the trade is still running */
}

/** @brief Get the name of a phase for the status line
 *
 * @param phase The phase
 * @return "unarmed", "armed", "delivering" or "delivered"
 */
const char *station_phase_name(station_phase_t phase) {
    static const char *names[] = { "unarmed", "armed", "delivering", "delivered" };
    return names[phase];
}

/** @brief Get the name of a kind of session for the status line
 *
 * @param session The kind of session
 * @return "-" when there is no session, "gift" or "trade"
 */
const char *station_session_name(session_kind_t session) {
    static const char *names[] = { "-", "gift", "trade" };
    return names[session];
}

/** @brief Start an upload into next_gift, the card and script chunks follow
 *
 * @param station The station
 * @param name What the status line and the log call the gift
 * @param ram_script_size How many bytes the RAM script has
 */
void station_gift_begin(station_t *station, const char *name, uint16_t ram_script_size) {
    gift_t *gift = &station->next_gift;
    gift->loaded = false; /* Done first, an SD reset in the middle of the upload must not copy a half written gift */
    memset(gift, 0, sizeof *gift);
    strncpy(gift->name, name, GIFT_NAME_LENGTH - 1); /* The last byte stays 0 so the name always ends */
    gift->ram_script_size = ram_script_size < RAM_SCRIPT_MAX_SIZE ? ram_script_size : RAM_SCRIPT_MAX_SIZE; /* No more than the buffer holds */
}

/** @brief Copy one chunk of the upload into the card or the RAM script of next_gift
 *
 * @param station The station
 * @param to_script true for the RAM script, false for the card
 * @param offset Where in the card or the script the chunk goes
 * @param bytes The bytes of the chunk
 * @param count How many bytes
 * @return false if the chunk would run past the end, nothing is copied then
 */
bool station_gift_write(station_t *station, bool to_script, uint16_t offset, const uint8_t *bytes, uint16_t count) {
    gift_t *gift = &station->next_gift;
    uint8_t *destination = to_script ? gift->ram_script : gift->card;
    uint16_t size = to_script ? gift->ram_script_size : WONDER_CARD_SIZE; /* The size of the script was given to station_gift_begin() */
    if (offset + count > size) {
        return false; /* The chunk would run past the end */
    }
    memcpy(destination + offset, bytes, count);
    return true;
}

/** @brief The upload is complete. Arm it now if no GBA has joined or is connecting, otherwise it waits for the next SD reset
 *
 * @param station The station
 * @return true if the gift is armed now, false if it waits
 */
bool station_gift_commit(station_t *station) {
    if (station->session != SESSION_NONE) { /* A GBA is being served from its CONNECT_START on, the live gift must not be replaced */
        station->next_gift.loaded = true;   /* Picked up by on_adapter_reset() */
        return false;
    }
    station->gift = station->next_gift;
    station->gift.loaded = true;
    return true;
}

/** @brief Forget the gift and anything waiting behind it, back to unarmed
 *
 * @param station The station
 */
void station_gift_drop(station_t *station) {
    station->gift.loaded = false;
    station->next_gift.loaded = false;
}

/** @brief Start an upload into next_offer, the Pokemon's chunks follow
 *
 * @param station The station
 * @param name What the status line and the log call the offer
 * @param species The species the Trading Board shows
 * @param level The level the Trading Board shows
 * @param wanted_type The type the GBA has to give in return
 */
void station_offer_begin(station_t *station, const char *name, uint16_t species, uint8_t level, uint8_t wanted_type) {
    offer_t *offer = &station->next_offer;
    offer->loaded = false; /* Done first, an SD reset in the middle of the upload must not copy a half written offer */
    memset(offer, 0, sizeof *offer);
    strncpy(offer->name, name, GIFT_NAME_LENGTH - 1); /* The last byte stays 0 so the name always ends */
    offer->species = species;
    offer->level = level;
    offer->wanted_type = wanted_type;
}

/** @brief Copy one chunk of the Pokemon into next_offer
 *
 * @param station The station
 * @param offset Where in the Pokemon the chunk goes
 * @param bytes The bytes of the chunk
 * @param count How many bytes
 * @return false if the chunk would run past the end, nothing is copied then
 */
bool station_offer_write(station_t *station, uint16_t offset, const uint8_t *bytes, uint16_t count) {
    if (offset + count > POKEMON_SIZE) {
        return false; /* The chunk would run past the end */
    }
    memcpy(station->next_offer.pokemon + offset, bytes, count);
    return true;
}

/** @brief The upload is complete. On the board now if no GBA has joined or is connecting, otherwise it waits for the next SD reset
 *
 * @param station The station
 * @return true if the offer is on the board now, false if it waits
 */
bool station_offer_commit(station_t *station) {
    if (station->session != SESSION_NONE) {  /* A GBA is being served from its CONNECT_START on, the live offer must not be replaced */
        station->next_offer.loaded = true;   /* Picked up by on_adapter_reset() */
        return false;
    }
    station->offer = station->next_offer;
    station->offer.loaded = true;
    build_trade_beacon(station); /* The board shows the new species and level */
    return true;
}

/** @brief Take the offer off the board, and anything waiting behind it
 *
 * @param station The station
 */
void station_offer_drop(station_t *station) {
    station->offer.loaded = false;
    station->next_offer.loaded = false;
}

/** @brief Set who the station is in the Union Room. The beacon, the trainer card and the link player follow it
 *
 * @param station The station
 * @param name The trainer's name in ASCII, 7 characters at most are used
 * @param trainer_id The ID number players see
 * @param secret_id The hidden half of the trainer id
 * @param gender 0 male, anything else female
 */
void station_set_trainer(station_t *station, const char *name, uint16_t trainer_id, uint16_t secret_id, uint8_t gender) {
    gen3_text(station->trainer.name, 7, name); /* The name as Gen 3 text */
    station->trainer.name[7] = 0xFF;           /* 7 characters at most, then the terminator */
    station->trainer.trainer_id = trainer_id;
    station->trainer.secret_id = secret_id;
    station->trainer.gender = gender ? 1 : 0;
    build_trade_beacon(station); /* The beacon carries the name, the ID and the gender */
}

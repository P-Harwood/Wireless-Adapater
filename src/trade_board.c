#include <string.h>
#include "trade_board.h"

/** @brief Write a 16 bit value into a byte buffer, low byte first */
static void write_u16(uint8_t *at, uint16_t value) {
    at[0] = (uint8_t)value;
    at[1] = (uint8_t)(value >> 8);
}

/** @brief Read a 16 bit value from a byte buffer, low byte first */
static uint16_t read_u16(const uint8_t *at) {
    return (uint16_t)(at[0] | at[1] << 8);
}

/* The trainer class whose picture goes on a link player's trainer card, this is sLinkTrainerPicFacilityClasses in FireRed's trainer_card.c.
 * The row is the gender (male first) and the column is the trainer ID % 8.
 * The avatar the Union Room draws for that player uses the same classes */
static const uint8_t link_trainer_pic_classes[2][8] = {
    { 116, 111, 92, 88, 106, 89, 109, 108 }, /* COOLTRAINER_M, BLACK_BELT, CAMPER, YOUNGSTER, PSYCHIC_M, BUG_CATCHER, TAMER, JUGGLER */
    { 117, 125, 93, 90, 22, 48, 65, 104 }    /* COOLTRAINER_F, CHANNELER, PICNICKER, LASS, RS_PSYCHIC_F, BATTLE_GIRL, RS_PKMN_BREEDER_F, BEAUTY */
};

/** @brief Build the station's trainer card, the block it sends when the trainer cards are exchanged (FireRed's Task_ExchangeCards)
 *
 *  The block is struct TrainerCard (trainer_card.h, 96 bytes) then a 16 bit Wonder Card flag id.
 *  The names in brackets are the fields of struct TrainerCard.
 *
 * @param card Where the card is built
 * @param trainer Who the station is in the Union Room
 * @param offered_species Species of the Pokemon the station has on offer
 */
static void build_trainer_card(uint8_t card[TRAINER_CARD_BLOCK_SIZE], const union_room_trainer_t *trainer, uint16_t offered_species) {
    memset(card, 0, TRAINER_CARD_BLOCK_SIZE); /* Clear the card. The flag id at byte 96 is left at 0, the station has no Wonder Card stats */

    card[0] = trainer->gender;                 /* Gender (rse.gender) */
    card[2] = 1;                               /* Has a Pokedex (rse.hasPokedex) */
    write_u16(&card[14], trainer->trainer_id); /* Trainer ID (rse.trainerId) */
    for (int i = 0; i < 4; i++) {
        write_u16(&card[40 + 2 * i], 0xFFFF); /* No words in the easy chat profile (rse.easyChatProfile) */
    }
    memcpy(&card[48], trainer->name, 8); /* Player name (rse.playerName) */
    card[56] = VERSION_FIRE_RED;         /* Game version, the GBA overwrites it with the link player's */

    /* The trainer class of the picture on the card (facilityClass), a class of 0 would draw Archie */
    card[79] = link_trainer_pic_classes[trainer->gender ? 1 : 0][trainer->trainer_id % 8];
    write_u16(&card[84], offered_species); /* The Pokemon on offer is the first icon on the card (monSpecies[0]) */
}

/** @brief Build the station's mail block. Six cleared letters, as ClearMailStruct in FireRed's mail_data.c leaves them, and the 4 bytes after them
 *
 * @param mail Where the mail block is built
 */
static void build_empty_mail(uint8_t mail[MAIL_BLOCK_SIZE]) {
    memset(mail, 0xFF, MAIL_BLOCK_SIZE); /* Fill with 0xFF, so every word of a letter is 0xFFFF and the name is all terminators */

    /* Set the other fields of each letter */
    for (int letter = 0; letter < 6; letter++) {
        uint8_t *at = &mail[letter * MAIL_SIZE]; /* Where this letter starts */
        memset(&at[26], 0, 4);                   /* Trainer ID (trainerId) */
        write_u16(&at[30], 1);                   /* Species, 1 is SPECIES_BULBASAUR */
        write_u16(&at[32], 0);                   /* Item (itemId), 0 is ITEM_NONE */
        write_u16(&at[34], 0);                   /* The padding */
    }
}

/** @brief Start sending one of the station's blocks and move the trade on by one step
 *
 *  The new step is the one after the step that started the block. The trade stays in it until the block has gone out.
 *
 * @param station Pointer to the station object
 * @param data The bytes of the block
 * @param size Size of the block in bytes
 * @param what Name of the block for the log
 * @param log Pointer to the log
 */
static void send_block(station_t *station, const uint8_t *data, uint16_t size, const char *what, uart_log_t *log) {
    outgoing_block_start(&station->trade.block, data, size); /* The block goes out a packet at a time from trade_board_fill_slot() */
    station->trade.step++;
    uart_log_message(log, LOG_INFO, "trade: sending %s (%u bytes)", what, size);
}

/** @brief Set up the answer to the GBA's request. It goes out after a short pause, then the trade carries on at next_step
 *
 * @param trade Pointer to the trade object
 * @param activity The answer, ACTIVITY_ACCEPT or ACTIVITY_DECLINE
 * @param next_step The step to carry on with once the answer has been sent
 */
static void answer_request(trade_board_t *trade, uint8_t activity, uint8_t next_step) {
    trade->answer = (uint8_t)(activity | IN_UNION_ROOM); /* An answer has IN_UNION_ROOM added, like every activity in the Union Room */
    trade->answer_repeats = ANSWER_REPEATS;              /* How many packets carry the answer */
    trade->step_after_answer = next_step;                /* Where the trade carries on afterwards */
    trade->step = TRADE_ANSWERING;
    trade->packets_to_wait = ANSWER_DELAY_PACKETS;       /* Pause first, like a player taking a moment to press A */
}

/** @brief Get the trade ready when a GBA has joined the trade beacon. Builds the blocks the station sends and starts at the first step
 *
 * @param station Pointer to the station object
 */
void trade_board_start(station_t *station) {
    trade_board_t *trade = &station->trade;
    memset(trade, 0, sizeof *trade); /* Clear the trade, this also puts it at the first step */

    build_trainer_card(trade->card, &station->trainer, station->offer.species); /* The trainer card, with the offer as its first icon */
    build_empty_mail(trade->mail);                                              /* The mail block, six empty letters */
    write_u16(&trade->finish[0], LINKCMD_CONFIRM_FINISH_TRADE);                 /* The finish block, CONFIRM_FINISH_TRADE then zeros */
}

/** @brief Fill in the station's command for this frame's packet, one step of the trade per packet
 *
 * @param station Pointer to the station object
 * @param slot0 Player slot 0 of the packet, where the station's command goes
 * @param log Pointer to the log
 */
void trade_board_fill_slot(station_t *station, uint8_t *slot0, uart_log_t *log) {
    trade_board_t *trade = &station->trade;

    /* A pause is running, so nothing is sent in this packet */
    if (trade->packets_to_wait) {
        trade->packets_to_wait--;
        return;
    }

    /* One of the station's blocks is going out, so this packet carries the next part of it */
    if (trade->block.active) {
        if (outgoing_block_next_packet(&trade->block, slot0)) {
            trade->step++; /* The block and the gap after it are over, leave the sending step */
        }
        return;
    }

    switch (trade->step) {
    case TRADE_WAITING_FOR_PLAYER_BLOCK: /* Once the GBA's player block is in, pause then ask for the cards */
        if (trade->blocks_received < BLOCK_PLAYER) {
            break;
        }
        trade->step = TRADE_ASKING_FOR_CARDS;
        trade->packets_to_wait = CARD_REQUEST_DELAY_PACKETS;
        break;

    case TRADE_ASKING_FOR_CARDS: /* The request goes out in this packet, the station's card from the next packet */
        write_u16(&slot0[0], RFUCMD_SEND_BLOCK_REQ);
        slot0[2] = BLOCK_REQ_SIZE_100;
        send_block(station, trade->card, TRAINER_CARD_BLOCK_SIZE, "our trainer card", log);
        break;

    case TRADE_ANSWERING: /* The answer to the GBA's request goes out in ANSWER_REPEATS packets */
        write_u16(&slot0[0], RFUCMD_SEND_PACKET);
        slot0[2] = trade->answer;
        if (--trade->answer_repeats == 0) {
            trade->step = trade->step_after_answer; /* That was the last one, carry on with the step the answer leads to */
        }
        break;

    case TRADE_WAITING_FOR_POKEMON: /* Once the GBA has started its Pokemon block it is ready for the station's */
        if (trade->blocks_started < BLOCK_POKEMON) {
            break;
        }
        send_block(station, station->offer.pokemon, POKEMON_SIZE, "our Pokemon", log);
        break;

    case TRADE_WAITING_FOR_MAIL: /* The same for the mail */
        if (trade->blocks_started < BLOCK_MAIL) {
            break;
        }
        send_block(station, trade->mail, MAIL_BLOCK_SIZE, "our mail", log);
        break;

    default: /* In every other step the station has nothing to send, it waits for the GBA */
        break;
    }
}

/** @brief The GBA has started sending a block. Count it, the steps that wait for the GBA's Pokemon and mail go by this count
 *
 * @param station Pointer to the station object
 */
void trade_board_block_started(station_t *station) {
    station->trade.blocks_started++;
}

/** @brief Handle a whole block that has come in from the GBA
 *
 * @param station Pointer to the station object
 * @param block The bytes of the block
 * @param pieces How many 12 byte pieces the block came in
 * @param log Pointer to the log
 */
void trade_board_block_received(station_t *station, const uint8_t *block, uint8_t pieces, uart_log_t *log) {
    trade_board_t *trade = &station->trade;
    char name[9];
    trade->blocks_received++; /* The GBA's blocks always come in the same order, so the count says which block this is */

    switch (trade->blocks_received) {
    case BLOCK_CARD: /* The GBA's trainer card, log the name and trainer ID on it */
        gen3_to_ascii(name, &block[48], 8);
        uart_log_message(log, LOG_INFO, "trade: the GBA's trainer card: %s, ID %05u", name, read_u16(&block[14]));
        break;

    case BLOCK_POKEMON: /* The GBA's Pokemon. It is kept for the PC companion, the main loop prints it */
        memcpy(trade->their_pokemon, block, POKEMON_SIZE);
        trade->their_pokemon_ready = true;
        uart_log_message(log, LOG_INFO, "trade: the GBA's Pokemon is in (%u pieces)", pieces);
        break;

    case BLOCK_FINISH: /* The trade animation is over on the GBA (CB2_UpdateLinkTrade) */
        if (read_u16(block) != LINKCMD_READY_FINISH_TRADE || trade->step != TRADE_WAITING_FOR_FINISH) {
            uart_log_message(log, LOG_WARNING, "trade: block %u is not READY_FINISH_TRADE", trade->blocks_received);
            break;
        }
        send_block(station, trade->finish, FINISH_BLOCK_SIZE, "CONFIRM_FINISH_TRADE", log); /* Confirm, the GBA saves next */
        break;

    default: /* The player block and the mail are only logged */
        uart_log_message(log, LOG_INFO, "trade: the GBA's block %u is in (%u pieces)", trade->blocks_received, pieces);
        break;
    }
}

/** @brief Handle the SEND_PACKET the GBA sends to ask for an activity. A trade or Greetings is accepted, a battle or a chat is declined
 *
 * @param station Pointer to the station object
 * @param command The GBA's command. The activity is at byte 2, the species the GBA offers at byte 4 and its level at byte 6
 * @param log Pointer to the log
 */
void trade_board_activity_request(station_t *station, const uint8_t *command, uart_log_t *log) {
    trade_board_t *trade = &station->trade;
    uint16_t activity = read_u16(&command[2]);

    if (trade->step != TRADE_WAITING_FOR_REQUEST) {
        return; /* Ignore a request at any other time, the GBA only asks once it has both cards */
    }

    if (activity == (ACTIVITY_TRADE | IN_UNION_ROOM)) {
        /* A trade request from the Trading Board (UR_STATE_SEND_TRADE_REQUST in FireRed). Keep what the GBA offers, then accept */
        trade->their_species = read_u16(&command[4]);
        trade->their_level = command[6];
        answer_request(trade, ACTIVITY_ACCEPT, TRADE_WAITING_FOR_POKEMON);
        uart_log_message(log, LOG_INFO, "trade: the GBA offers species %u, level %u, for our %s: accepting",
                         trade->their_species, trade->their_level, station->offer.name);
    } else if (activity == (ACTIVITY_CARD | IN_UNION_ROOM)) {
        /* Greetings. Accept, the GBA reads the station's trainer card then asks again */
        answer_request(trade, ACTIVITY_ACCEPT, TRADE_WAITING_FOR_REQUEST);
        uart_log_message(log, LOG_INFO, "trade: the GBA wants to see our trainer card: accepting");
    } else if (activity == (ACTIVITY_NONE | IN_UNION_ROOM)) {
        /* Exit. There is nothing to answer, the GBA closes the link itself */
        uart_log_message(log, LOG_INFO, "trade: the GBA said goodbye");
    } else {
        /* A battle or a chat. The station cannot do those, so decline */
        answer_request(trade, ACTIVITY_DECLINE, TRADE_WAITING_FOR_REQUEST);
        uart_log_message(log, LOG_INFO, "trade: the GBA asks for activity 0x%02X: declining", activity);
    }
}

/** @brief The GBA is closing the link. If it was saving then the trade is complete
 *
 * @param station Pointer to the station object
 * @param log Pointer to the log
 */
void trade_board_link_closing(station_t *station, uart_log_t *log) {
    trade_board_t *trade = &station->trade;
    if (trade->step == TRADE_SAVING) {
        trade->step = TRADE_DONE; /* The GBA closes the link once it has saved, so the trade went through */
        uart_log_message(log, LOG_INFO, "trade: the GBA has saved and closes the link: trade complete");
    }
}

/** @brief Check if the trade has finished
 *
 * @param station Pointer to the station object
 * @return true once the GBA has saved and closed the link
 */
bool trade_board_done(const station_t *station) {
    return station->trade.step == TRADE_DONE;
}

/** @brief Get a short name for the step the trade is at, shown as trade= in the status line
 *
 * @param station Pointer to the station object
 * @return The name of the step, "?" if the step is not one from the enum
 */
const char *trade_board_step_name(const station_t *station) {
    /* One name for each step in the order of the enum. Some neighbouring steps share a name */
    static const char *names[] = { "players", "cards", "cards", "request", "answer", "pokemon", "pokemon", "mail", "mail",
                                   "animation", "confirm", "saving", "done" };
    return station->trade.step <= TRADE_DONE ? names[station->trade.step] : "?";
}

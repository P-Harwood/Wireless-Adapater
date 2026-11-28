#include <string.h>
#include "adapter.h"

/* The login phrase in 16 bit parts, "NI" "NT" "EN" "DO", then the adapter's id */
static const uint16_t login_parts[LOGIN_PART_COUNT] = { 0x494E, 0x544E, 0x4E45, 0x4F44, 0x8001 };

/* The ids the adapter gives itself. They are what Python's random.Random(1234).randrange(0x100, 0xFFFF) gives, so the logs match the Python model */
static const uint16_t device_id_table[4] = { 0xF869, 0xC835, 0x71D3, 0x1EE9 };

static radio_t radio_that_hears_nothing; /* A radio with none of its functions set */

/** @brief Get a radio that hears nothing, the adapter uses it when it is given no radio
 *
 * @return Pointer to the radio that hears nothing
 */
radio_t *empty_radio(void) {
    return &radio_that_hears_nothing;
}

/** @brief Get the next device id from the table */
static uint16_t next_device_id(adapter_t *adapter) {
    uint16_t id = device_id_table[adapter->device_ids_given & 3]; /* The table has 4 ids, after the fourth it starts at the first again */
    adapter->device_ids_given++;                                  /* Count the ids given out */
    return id;
}

/** @brief Check if the board has the clock. It has it from the ack of a 0x25 or 0x27 until the GBA has acked the board's event
 *
 * @param adapter Pointer to the adapter object
 * @return true while the board has the clock
 */
bool adapter_holds_clock(const adapter_t *adapter) {
    return adapter->step == STEP_WAITING_TO_REPORT || adapter->step == STEP_SENDING_EVENT || adapter->step == STEP_WAITING_FOR_EVENT_ACK;
}

/** @brief Pack data bytes into the 32 bit words they travel in. The first byte goes in the lowest 8 bits of a word (little endian)
 *
 * @param words Where the words are written, a last word that is not full is padded with zeros
 * @param bytes The bytes to pack
 * @param byte_count How many bytes to pack
 */
static void bytes_to_words(uint32_t *words, const uint8_t *bytes, uint8_t byte_count) {
    uint8_t word_count = (uint8_t)((byte_count + 3) / 4); /* How many words the bytes need, rounded up */
    for (uint8_t i = 0; i < word_count; i++) {
        uint32_t word = 0;
        for (uint8_t k = 0; k < 4; k++) {
            uint8_t index = (uint8_t)(i * 4 + k); /* The byte that goes in place k of this word */
            if (index < byte_count) {
                word |= (uint32_t)bytes[index] << (8 * k); /* Each byte sits 8 bits higher than the one before it */
            }
        }
        words[i] = word;
    }
}

/** @brief Unpack 32 bit words into data bytes, the opposite of bytes_to_words()
 *
 * @param bytes Where the bytes are written
 * @param words The words to unpack
 * @param byte_count How many bytes to take out of the words
 */
static void words_to_bytes(uint8_t *bytes, const uint32_t *words, uint8_t byte_count) {
    for (uint8_t i = 0; i < byte_count; i++) {
        bytes[i] = (uint8_t)(words[i / 4] >> (8 * (i % 4))); /* Byte i is in word i / 4, shifted down to the lowest 8 bits */
    }
}

/** @brief Set up the adapter object then reset it, so it starts by waiting for the login
 *
 * @param adapter Pointer to the adapter object
 * @param radio Pointer to the radio API, which is the station in this firmware. NULL gives the adapter a radio that hears nothing
 * @param log Pointer to the uart log
 * @param ignore_commands_before_login true to ignore a command word that arrives before the login has finished, as a real adapter does
 */
void adapter_init(adapter_t *adapter, radio_t *radio, uart_log_t *log, bool ignore_commands_before_login) {
    memset(adapter, 0, sizeof *adapter);            /* Wipe the whole adapter object */
    adapter->radio = radio ? radio : empty_radio(); /* With no radio given, use the one that hears nothing */
    adapter->log = log;
    adapter->ignore_commands_before_login = ignore_commands_before_login;
    adapter_reset(adapter); /* Start in the login state */
}

/** @brief Tell the adapter what the time is. The wait timeout is measured with it
 *
 * @param adapter Pointer to the adapter object
 * @param now_ms The time now in milliseconds
 */
void adapter_set_time(adapter_t *adapter, uint32_t now_ms) {
    adapter->now_ms = now_ms;
}

/* Reset back to default adapater state */
void adapter_reset(adapter_t *adapter) {

    /* Back to the start of the login */
    adapter->state = ADAPTER_LOGGING_IN;
    adapter->step = STEP_WAITING_FOR_COMMAND;
    adapter->login_phrase_index = 0;
    adapter->login_has_previous_word = false;
    adapter->login_previous_low_half = 0;

    /* The handshake starts from its first step with the GBA having the clock */
    adapter->so_level = 1; /* SO is taken to be high */
    adapter->si_level = 0;
    adapter->handshake_step = 0;
    adapter->handshake_reversed = false;

    /* Clear the command in progress, its ack and responses, and any events */
    adapter->command_id = 0;
    adapter->command_word_count = 0;
    adapter->words_received = 0;
    adapter->ack_word = 0;
    adapter->response_count = 0;
    adapter->responses_sent = 0;
    adapter->hands_clock_to_adapter = false;
    adapter->sleep_after_ack = false;
    adapter->event_word_count = 0;
    adapter->event_words_sent = 0;
    adapter->event_id = 0;
    adapter->last_word_loaded_valid = false;
    adapter->events_first = 0;
    adapter->events_count = 0;
    adapter->wait_started_ms = 0;

    /* Clear what the GBA set with SYSTEM_CONFIG and GAME_CONFIG */
    adapter->system_config_word = 0;
    adapter->available_slots = 0;
    adapter->max_mframe = 0;
    adapter->wait_timeout_frames = 0;
    memset(adapter->own_beacon, 0, sizeof adapter->own_beacon);

    /* The adapter is not a host or a client and has no id */
    adapter->role = ROLE_NONE;
    adapter->device_id = 0;
    adapter->host_open = false;
    adapter->searching = false;
    adapter->connected = false;
    adapter->client_count = 0;
    adapter->client_number = -1; /* No slot at a host */
    adapter->connect_target = 0;
    adapter->connect_polls = 0;

    /* Drop any data waiting to be read or sent again */
    adapter->data_for_gba_size = 0;
    adapter->data_for_gba_is_new = false;
    memset(adapter->data_from_clients_size, 0, sizeof adapter->data_from_clients_size);
    adapter->last_data_sent_size = 0;

    uart_log_message(adapter->log, LOG_STATE, "adapter reset: login state, expect the NINTENDO exchange at 256 kHz");
    if (adapter->radio->on_adapter_reset) {
        adapter->radio->on_adapter_reset(adapter, adapter->radio); /* Tell the station the adapter has been reset */
    }
}

/** @brief Change on sd_line, log the change and */
void adapter_sd_line_changed(adapter_t *adapter, uint8_t level) {
    level = level ? 1 : 0;                                                        /* Anything that is not 0 counts as high */
    uart_log_line_level(adapter->log, LOG_SD_LEVEL, level, level ? "reset" : ""); /* Log the new level of SD */

    bool sd_raised = (level == 1 && adapter->sd_level == 0); /* A rising edge, SD was low and is now high */
    if (sd_raised) {
        adapter_reset(adapter); /* The rising edge of SD resets the adapter */
    }

    adapter->sd_level = level; /* Remember the level for the next change */
}

/** @brief Tell the adapter the level SO is at now, without it counting as a step of the handshake
 *
 * @param adapter Pointer to the adapter object
 * @param level Level of SO, 0 is low and anything else is high
 */
void adapter_so_line_is(adapter_t *adapter, uint8_t level) {
    adapter->so_level = level ? 1 : 0;
}

/** @brief Start the handshake again from its first step with the GBA having the clock, used after a word was aborted
 *
 * @param adapter Pointer to the adapter object
 */
void adapter_restart_handshake(adapter_t *adapter) {
    adapter->handshake_reversed = false; /* The GBA has the clock */
    adapter->handshake_step = 0;         /* Back to the first step */
    adapter->si_level = 0;               /* SI low */

    /* SO is already low, so the GBA has made the first step. Answer it with SI high */
    if (adapter->so_level == 0) {
        adapter->si_level = 1;
        adapter->handshake_step = 1;
    }
}

/** @brief SO has changed level. Move the handshake on a step and work out the level SI should be driven to
 *
 *  librfu runs this handshake around every word, one SO edge at a time
 *
 *  Normal handshake, after a word the GBA clocked
 *      1. SO goes low, SI goes high to show the adapter is busy
 *      2. SO goes high, SI goes low to show the adapter is ready
 *      3. SO goes low, the GBA clocks the next word
 *
 *  Reversed handshake, after a word the board clocked
 *      1. SO goes high, SI goes high
 *      2. SO goes low, SI goes low to show the adapter is ready, then the board clocks again
 *
 *  The notes for the log are the Python model's word for word, so the two logs can be compared
 *
 * @param adapter Pointer to the adapter object
 * @param level New level of SO, 0 is low and anything else is high
 * @return The level SI should be driven to, 0 or 1
 */
uint8_t adapter_so_line_changed(adapter_t *adapter, uint8_t level) {
    level = level ? 1 : 0;                           /* Anything that is not 0 counts as high */
    adapter->so_level = level;                       /* Remember the new level of SO */
    bool holds_clock = adapter_holds_clock(adapter); /* Does the board have the clock */
    const char *note;                                /* The note the log prints with this edge */

    if (adapter->handshake_reversed) {
        /* Reversed handshake, the board clocked the last word */
        if (level == 1 && adapter->handshake_step == 0) {
            adapter->si_level = 1; /* Step 1, SO went high so SI goes high */
            adapter->handshake_step = 1;
            note = "inverted 2/3: GBA high, adapter high";
        } else if (level == 0 && adapter->handshake_step == 1) {
            adapter->si_level = 0;       /* Step 2, SO went low so SI goes low to show the adapter is ready */
            adapter->handshake_step = 0; /* The handshake is finished */
            note = "inverted 4/5: GBA low (>= 40 us later), adapter low = ready";
            if (!holds_clock) {
                adapter->handshake_reversed = false; /* The GBA has acked the board's event, so the GBA has the clock from here */
                note = "inverted 4/5: GBA low (>= 40 us later), adapter low = ready; GBA is clock master from here";
            }
        } else {
            adapter->si_level = 0; /* Any other edge, SI is kept low */
            note = "inverted 1: adapter low";
        }
    } else {
        /* Normal handshake, the GBA clocked the last word */
        if (level == 0 && adapter->handshake_step == 0) {
            adapter->si_level = 1; /* Step 1, SO went low so SI goes high to show the adapter is busy */
            adapter->handshake_step = 1;
            note = "normal 1/2: GBA low, adapter high";
        } else if (level == 1 && adapter->handshake_step == 1) {
            adapter->si_level = 0; /* Step 2, SO went high so SI goes low to show the adapter is ready */
            adapter->handshake_step = 2;
            note = "normal 3/4: GBA high, adapter low = ready";
        } else if (level == 0 && adapter->handshake_step == 2) {
            adapter->handshake_step = 0; /* Step 3, SO went low and the handshake is finished */
            note = "normal 5: GBA low = ready, GBA may clock";
            if (holds_clock) {
                adapter->handshake_reversed = true; /* The ack of a 0x25 or 0x27 has gone out, so the board has the clock from here */
                adapter->si_level = 0;
                note = "normal 5: GBA low = ready, GBA may clock; adapter is clock master from here";
            }
        } else {
            note = "no phase change"; /* Any other edge changes nothing */
        }
    }

    uart_log_line_level(adapter->log, LOG_SO_LEVEL, level, note);           /* Log the SO edge with its note */
    uart_log_line_level(adapter->log, LOG_SI_LEVEL, adapter->si_level, ""); /* Log the level SI should be at */
    return adapter->si_level;
}

/** @brief Get the handshake ready for the next word. It runs normal after a word the GBA clocked and reversed after a word the board clocked
 *
 * @param adapter Pointer to the adapter object
 * @param gba_clocked true if the GBA clocked the word that has just finished
 */
static void prepare_next_handshake(adapter_t *adapter, bool gba_clocked) {
    adapter->handshake_reversed = !gba_clocked; /* Reversed if the board clocked the word */
    adapter->handshake_step = 0;                /* Start at the first step */
    if (adapter->handshake_reversed) {
        adapter->si_level = 0; /* The reversed handshake starts with SI low */
    } else if (adapter->so_level == 0) {
        /* SO is already low, so the GBA has made the first step. Answer it with SI high */
        adapter->si_level = 1;
        adapter->handshake_step = 1;
    }
}

/** @brief Add an event to the queue. It is reported to the GBA the next time the board has the clock
 *
 * @param adapter Pointer to the adapter object
 * @param id The event id, e.g. EVENT_DISCONNECTED
 * @param word Pointer to the extra word some events carry, not read if word_count is 0
 * @param word_count 0 for an event with no extra word. Anything else and word[0] is sent after the event word
 */
void adapter_queue_event(adapter_t *adapter, uint16_t id, const uint32_t *word, uint8_t word_count) {
    if (adapter->events_count >= 8) {
        return; /* The queue is full, the event is dropped */
    }

    /* The next free place in the queue, the queue wraps round after 8 */
    adapter_event_t *event = &adapter->events[(adapter->events_first + adapter->events_count) % 8];
    event->id = id;
    event->has_word = word_count > 0;
    event->word = word_count > 0 ? word[0] : 0; /* Only one extra word is kept */
    adapter->events_count++;
}

/** @brief Take the oldest event out of the queue
 *
 * @param adapter Pointer to the adapter object
 * @param event Where the event is copied to
 * @return false if the queue is empty
 */
static bool take_queued_event(adapter_t *adapter, adapter_event_t *event) {
    if (!adapter->events_count) {
        return false; /* Nothing in the queue */
    }
    *event = adapter->events[adapter->events_first];                    /* Copy the oldest event out */
    adapter->events_first = (uint8_t)((adapter->events_first + 1) % 8); /* The one after it is now the oldest, wrapping round after 8 */
    adapter->events_count--;
    return true;
}

/** @brief Decide what the board reports to the GBA while it has the clock
 *
 *  The first of these that applies is reported
 *      1. An event waiting in the queue
 *      2. Data available (0x28), when new data has arrived for the GBA
 *      3. Wait timeout (0x27), when the GBA has waited for as long as it set with SYSTEM_CONFIG
 *
 * @param adapter Pointer to the adapter object
 * @param event Where the event to report is written
 * @return false if there is nothing to report yet
 */
static bool next_event_to_report(adapter_t *adapter, adapter_event_t *event) {
    if (adapter->radio->on_gba_waiting) {
        adapter->radio->on_gba_waiting(adapter, adapter->radio); /* Tell the station the GBA is waiting, so it can hand over its next data */
    }

    if (take_queued_event(adapter, event)) {
        return true; /* A queued event goes first */
    }

    /* New data has arrived that the GBA has not been told about. Only reported while the GBA is a client */
    if (adapter->data_for_gba_is_new && adapter->role == ROLE_CLIENT) {
        adapter->data_for_gba_is_new = false; /* The same data is only reported once */
        event->id = EVENT_DATA_AVAILABLE;
        event->has_word = false;
        return true;
    }

    /* The timeout was set in frames, one frame is 16.7 ms. With a timeout of 0 frames the wait never times out */
    uint32_t timeout_ms = (uint32_t)adapter->wait_timeout_frames * FRAME_TENTHS_OF_MS / 10;
    if (adapter->wait_timeout_frames && adapter->now_ms - adapter->wait_started_ms >= timeout_ms) {
        uart_log_message(adapter->log, LOG_INFO, "wait timed out after mcTimer=%u frames (%u ms)",
                         adapter->wait_timeout_frames, (unsigned)timeout_ms);
        event->id = EVENT_WAIT_TIMEOUT;
        event->has_word = false;
        return true;
    }

    return false; /* Nothing to report yet */
}

/** @brief Give the adapter data that has arrived for the GBA from its host (the station). The GBA reads it with 0x26
 *
 * @param adapter Pointer to the adapter object
 * @param data The data bytes
 * @param size How many bytes, anything over MAX_HOST_SEND_BYTES is cut off
 */
void adapter_give_data_to_gba(adapter_t *adapter, const uint8_t *data, uint8_t size) {
    if (size > MAX_HOST_SEND_BYTES) {
        size = MAX_HOST_SEND_BYTES; /* A host cannot send more than this at once */
    }
    memcpy(adapter->data_for_gba, data, size); /* Keep the data until the GBA reads it */
    adapter->data_for_gba_size = size;
    adapter->data_for_gba_is_new = true; /* The GBA has not been told about this data yet */
}

/** @brief Give the adapter data that has arrived from one of the GBA's clients, for when the GBA is the host. The GBA reads it with 0x26
 *
 * @param adapter Pointer to the adapter object
 * @param client_number Which client the data is from, 0 to 3
 * @param data The data bytes
 * @param size How many bytes, anything over MAX_CLIENT_SEND_BYTES is cut off
 */
void adapter_data_from_client(adapter_t *adapter, uint8_t client_number, const uint8_t *data, uint8_t size) {
    if (client_number >= MAX_CLIENTS) {
        return; /* There is no such client */
    }
    if (size > MAX_CLIENT_SEND_BYTES) {
        size = MAX_CLIENT_SEND_BYTES; /* A client cannot send more than this at once */
    }
    memcpy(adapter->data_from_clients[client_number], data, size); /* Keep the data until the GBA reads it */
    adapter->data_from_clients_size[client_number] = size;
}

/** @brief Get how many clients can join while the GBA hosts. It is 4 less the number in bits 16 and 17 of the SYSTEM_CONFIG word */
static uint8_t clients_allowed(const adapter_t *adapter) {
    return (uint8_t)(MAX_CLIENTS - ((adapter->system_config_word >> 16) & 3));
}

/** @brief Find the lowest slot that no client has taken, for when the GBA hosts
 *
 * @param adapter Pointer to the adapter object
 * @return The slot number, or 0xFF if no slot is free
 */
static uint32_t next_free_slot(const adapter_t *adapter) {
    if (adapter->role != ROLE_HOST || !adapter->host_open) {
        return 0xFF; /* Not a host or not taking clients any more, so there is no free slot */
    }
    for (uint8_t slot = 0; slot < clients_allowed(adapter); slot++) {
        bool used = false;
        for (uint8_t k = 0; k < adapter->client_count; k++) {
            if (adapter->clients[k].client_number == slot) {
                used = true; /* A client already has this slot */
            }
        }
        if (!used) {
            return slot;
        }
    }
    return 0xFF; /* Every slot is taken */
}

/** @brief Add one word to the response words that follow the ack. A word past MAX_RESPONSE_WORDS is dropped */
static void add_response(adapter_t *adapter, uint32_t word) {
    if (adapter->response_count < MAX_RESPONSE_WORDS) {
        adapter->responses[adapter->response_count++] = word;
    }
}

/** @brief Add one response word for each client that has joined. The client's slot is in the upper half and its id in the lower half */
static void add_joined_clients_as_responses(adapter_t *adapter) {
    for (uint8_t k = 0; k < adapter->client_count; k++) {
        add_response(adapter, ((uint32_t)adapter->clients[k].client_number << 16) | adapter->clients[k].id);
    }
}

/** @brief Add every beacon the radio hears to the response words, 7 words for each beacon
 *
 *  The first word has the beacon's next free slot in the upper half and its id in the lower half. After it come the six beacon words
 */
static void add_broadcasts_as_responses(adapter_t *adapter) {
    broadcast_t list[4]; /* Room for 4 beacons */

    /* Ask the radio for the beacons it hears. With no function set there are none */
    int count = adapter->radio->list_broadcasts ? adapter->radio->list_broadcasts(adapter, adapter->radio, list) : 0;
    if (count > 4) {
        count = 4; /* The list only holds 4 */
    }
    for (int i = 0; i < count; i++) {
        add_response(adapter, ((uint32_t)list[i].next_free_slot << 16) | list[i].id);
        for (int k = 0; k < 6; k++) {
            add_response(adapter, list[i].words[k]);
        }
    }
}

/** @brief Run a send command, 0x24 or 0x25. The GBA's first word is a send header with the byte count, the words after it are the data
 *
 * @param adapter Pointer to the adapter object
 * @param then_wait true for 0x25, where the GBA hands the clock over after the ack
 * @return COMMAND_WRONG_STATE if the GBA is not a host or a connected client or sent no words, otherwise COMMAND_OK
 */
static command_result_t gba_sends_data(adapter_t *adapter, bool then_wait) {

    /* Only a host or a connected client can send, and the command needs at least the header word */
    bool may_send = adapter->role == ROLE_HOST || (adapter->role == ROLE_CLIENT && adapter->connected);
    if (!may_send || adapter->words_received == 0) {
        return COMMAND_WRONG_STATE;
    }

    /* Get the byte count out of the header. A host has it in bits 0 to 6, a client has it in 5 bits whose place depends on its slot */
    uint32_t header = adapter->words[0];
    uint8_t byte_count;
    bool header_valid; /* The header is only valid if nothing but the byte count is set and the count is not too big */
    if (adapter->role == ROLE_HOST) {
        byte_count = (uint8_t)(header & 0x7F);
        header_valid = header == byte_count && byte_count <= MAX_HOST_SEND_BYTES;
    } else {
        uint8_t shift = (uint8_t)(3 + (1 + adapter->client_number) * 5); /* Where this client's byte count sits in the header */
        byte_count = (uint8_t)((header >> shift) & 0x1F);
        header_valid = header == ((uint32_t)byte_count << shift) && byte_count <= MAX_CLIENT_SEND_BYTES;
    }

    if (!header_valid) {
        uart_log_message(adapter->log, LOG_WARNING, "bad send header 0x%08X for role %s: data ignored (adapter still acks)", (unsigned)header,
                         adapter->role == ROLE_HOST ? "host" : "client");
        return COMMAND_OK; /* The data is ignored but the command is still acked */
    }

    /* Get the data bytes out of the words after the header */
    uint8_t data[MAX_HOST_SEND_BYTES];
    if (adapter->words_received > 1) {
        words_to_bytes(data, &adapter->words[1], byte_count);
    } else {
        /* Only the header was sent with no data words. A real adapter sends the last data again */
        if (byte_count > adapter->last_data_sent_size) {
            byte_count = adapter->last_data_sent_size; /* No more than was sent last time */
        }
        memcpy(data, adapter->last_data_sent, byte_count);
    }
    memcpy(adapter->last_data_sent, data, byte_count); /* Remember the data in case the next send has no data words */
    adapter->last_data_sent_size = byte_count;

    uart_log_message(adapter->log, LOG_LINK_INFO, "%s sends %u bytes", adapter->role == ROLE_HOST ? "host" : "client", byte_count);
    if (adapter->radio->on_gba_sent_data) {
        adapter->radio->on_gba_sent_data(adapter, adapter->radio, data, byte_count, then_wait); /* Pass the data on to the station */
    }
    if (then_wait && adapter->role == ROLE_HOST) {
        adapter_queue_event(adapter, EVENT_DATA_AVAILABLE, NULL, 0); /* A host that waits is sent a data available event */
    }
    return COMMAND_OK;
}

/** @brief Run the receive command 0x26. The response is a receive header with the byte counts, then the data that has arrived for the GBA
 *
 * @param adapter Pointer to the adapter object
 * @return COMMAND_WRONG_STATE if the GBA is not a host or a connected client, otherwise COMMAND_OK
 */
static command_result_t gba_reads_data(adapter_t *adapter) {

    /* Only a host or a connected client can read */
    bool may_read = adapter->role == ROLE_HOST || (adapter->role == ROLE_CLIENT && adapter->connected);
    if (!may_read) {
        return COMMAND_WRONG_STATE;
    }

    /* Room for the data of 4 clients or of one host, whichever is bigger */
    uint8_t data[MAX_CLIENTS * MAX_CLIENT_SEND_BYTES > MAX_HOST_SEND_BYTES ? MAX_CLIENTS * MAX_CLIENT_SEND_BYTES : MAX_HOST_SEND_BYTES];
    uint8_t size = 0;
    uint32_t header;
    if (adapter->role == ROLE_HOST) {
        /* The GBA is the host, so it reads the data of every client one after the other */
        uint8_t client_sizes[MAX_CLIENTS];
        for (uint8_t k = 0; k < MAX_CLIENTS; k++) {
            client_sizes[k] = adapter->data_from_clients_size[k];
            memcpy(&data[size], adapter->data_from_clients[k], client_sizes[k]); /* Add this client's data on the end */
            size = (uint8_t)(size + client_sizes[k]);
            adapter->data_from_clients_size[k] = 0; /* This client's data has been read */
        }
        header = receive_header(0, client_sizes); /* The header has a byte count for each client */
    } else {
        /* The GBA is a client, so it reads the data from its host */
        const uint8_t no_client_data[MAX_CLIENTS] = { 0, 0, 0, 0 };
        size = adapter->data_for_gba_size;
        memcpy(data, adapter->data_for_gba, size);
        header = receive_header(size, no_client_data); /* The header has the host's byte count */
        adapter->data_for_gba_size = 0;                /* The data has been read */
        adapter->data_for_gba_is_new = false;          /* No need to report it with 0x28 any more */
    }

    if (!size) {
        return COMMAND_OK; /* Nothing has arrived, so the ack goes out with no response words */
    }

    add_response(adapter, header); /* The header is the first response word */
    uint32_t data_words[22];       /* 22 words is room for the 87 bytes a host can send */
    bytes_to_words(data_words, data, size);
    for (uint8_t k = 0; k < (size + 3) / 4; k++) {
        add_response(adapter, data_words[k]);
    }
    return COMMAND_OK;
}

/** @brief Run the disconnect command 0x30. The GBA's word has a bit for each client to drop, with no word every client is dropped
 *
 * @param adapter Pointer to the adapter object
 * @return Always COMMAND_OK
 */
static command_result_t gba_disconnects(adapter_t *adapter) {
    uint32_t mask = adapter->words_received ? adapter->words[0] : 0xF; /* Bit 0 is slot 0. With no word sent all 4 bits count as set */
    if (adapter->role == ROLE_HOST) {
        /* The GBA is the host. Keep only the clients whose bit is not set */
        uint8_t kept = 0;
        for (uint8_t k = 0; k < adapter->client_count; k++) {
            if (!((mask >> adapter->clients[k].client_number) & 1)) {
                adapter->clients[kept++] = adapter->clients[k]; /* Move the client down the list, over the ones that were dropped */
            }
        }
        adapter->client_count = kept;
    } else if (adapter->role == ROLE_CLIENT) {
        /* The GBA is a client. It leaves its host if the bit of its own slot is set */
        uint8_t our_slot = (uint8_t)(adapter->client_number < 0 ? 0 : adapter->client_number); /* With no slot given yet, slot 0 is used */
        if (mask == 0xF || ((mask >> our_slot) & 1)) {
            adapter->role = ROLE_NONE; /* Not a client any more */
            adapter->connected = false;
            uart_log_message(adapter->log, LOG_STATE, "client disconnected itself");
        }
    }
    return COMMAND_OK;
}

/** @brief Run the command the GBA has sent, now that all of its words are in. Any response words are added here
 *
 * @param adapter Pointer to the adapter object
 * @return COMMAND_OK, COMMAND_WRONG_STATE if the command is not allowed at the moment, COMMAND_UNKNOWN if it is not a command in this list
 */
static command_result_t run_command(adapter_t *adapter) {
    switch (adapter->command_id) {

    /* 0x10, the GBA asks the adapter to reset. Nothing is cleared here, it is only acked */
    case CMD_RESET:
        return COMMAND_OK;

    /* 0x11, the GBA asks for the link status. Answered with one word that has a byte for each slot, 0xFF for every slot in use */
    case CMD_LINK_STATUS: {
        uint32_t status = 0;
        if (adapter->role == ROLE_HOST) {
            for (uint8_t k = 0; k < adapter->client_count; k++) {
                status |= 0xFFu << (8 * adapter->clients[k].client_number); /* The slot of each client that has joined */
            }
        } else if (adapter->role == ROLE_CLIENT && adapter->connected) {
            status = 0xFFu << (8 * adapter->client_number); /* The GBA's own slot at its host */
        }
        add_response(adapter, status);
        return COMMAND_OK;
    }

    /* 0x12, the GBA asks for the adapter's version. Answered with one fixed word */
    case CMD_VERSION_STATUS:
        add_response(adapter, VERSION_STATUS_ANSWER);
        return COMMAND_OK;

    /* 0x13, the GBA asks what the adapter is doing. Answered with one word that has the status, the GBA's slot and the adapter's id */
    case CMD_SYSTEM_STATUS: {
        uint32_t status;
        uint32_t slots = 0;
        if (adapter->role == ROLE_HOST) {
            status = adapter->host_open ? SYSTEM_STATUS_HOST_OPEN : SYSTEM_STATUS_HOST_CLOSED;
        } else if (adapter->role == ROLE_CLIENT) {
            status = adapter->connected ? SYSTEM_STATUS_CONNECTED : SYSTEM_STATUS_CONNECTING;
            slots = adapter->connected ? (1u << adapter->client_number) : 0; /* One bit for the GBA's slot at its host */
        } else {
            status = adapter->searching ? SYSTEM_STATUS_SEARCHING : SYSTEM_STATUS_IDLE;
        }

        /* The status goes in the top byte, the slot bit in the byte below it and the adapter's id in the lower half. The id is 0 with no role */
        add_response(adapter, (status << 24) | (slots << 16) | (adapter->role != ROLE_NONE ? adapter->device_id : 0));
        return COMMAND_OK;
    }

    /* 0x14, the GBA asks which slots are taken. Answered with the next free slot (0xFF for none), then one word for each client that has joined */
    case CMD_SLOT_STATUS:
        add_response(adapter, next_free_slot(adapter));
        add_joined_clients_as_responses(adapter);
        return COMMAND_OK;

    /* 0x15, the GBA asks for its configuration back. Answered with six beacon words, the SYSTEM_CONFIG word if it is a host, then the word 257 */
    case CMD_CONFIG_STATUS:
        for (int k = 0; k < 6; k++) {
            add_response(adapter, adapter->role == ROLE_HOST ? adapter->own_beacon[k] : 0); /* Only a host gets its beacon back, the rest get 0 */
        }
        if (adapter->role == ROLE_HOST) {
            add_response(adapter, adapter->system_config_word);
        }
        add_response(adapter, 257);
        return COMMAND_OK;

    /* 0x16, the GBA gives the six words of its own beacon. They are stored and it is only acked */
    case CMD_GAME_CONFIG:
        if (adapter->words_received != 6) {
            uart_log_message(adapter->log, LOG_WARNING, "broadcast expects 6 words, got %u", adapter->words_received);
        }
        for (int k = 0; k < 6; k++) {
            adapter->own_beacon[k] = k < adapter->words_received ? adapter->words[k] : 0; /* A word the GBA did not send is stored as 0 */
        }
        return COMMAND_OK;

    /* 0x17, the GBA sets its slots, maxMFrame and the wait timeout with one word. It is stored and only acked */
    case CMD_SYSTEM_CONFIG: {
        if (adapter->words_received != 1) {
            return COMMAND_WRONG_STATE; /* The command needs exactly one word */
        }
        uint32_t word = adapter->words[0];
        adapter->system_config_word = word;
        adapter->available_slots = (uint16_t)(word >> 16); /* Upper half, librfu's availSlotFlag */
        adapter->max_mframe = (uint8_t)(word >> 8);        /* Second byte, librfu's maxMFrame */
        adapter->wait_timeout_frames = (uint8_t)word;      /* Lowest byte, librfu's mcTimer. The wait timeout in frames */
        uart_log_message(adapter->log, LOG_INFO, "setup: availSlotFlag=0x%04X maxMFrame=%u mcTimer=%u frames", adapter->available_slots,
                         adapter->max_mframe, adapter->wait_timeout_frames);
        return COMMAND_OK;
    }

    /* 0x19, the GBA starts hosting. The adapter becomes a host that clients can join, only acked */
    case CMD_HOST_START:
        if (adapter->role == ROLE_CLIENT) {
            return COMMAND_WRONG_STATE; /* A client cannot host */
        }
        if (adapter->role != ROLE_HOST) {
            adapter->role = ROLE_HOST;
            if (!adapter->device_id) {
                adapter->device_id = next_device_id(adapter); /* One id per reset, kept across the Union Room's host and search turns */
            }
        }
        adapter->host_open = true;
        uart_log_message(adapter->log, LOG_STATE, "hosting, id=0x%04X", adapter->device_id);
        return COMMAND_OK;

    /* 0x1A, the GBA asks which clients have joined it. New clients from the radio are added, then answered with one word for each client */
    case CMD_HOST_POLL: {
        if (adapter->role != ROLE_HOST || !adapter->host_open) {
            return COMMAND_WRONG_STATE; /* Only a host that is still taking clients can ask */
        }
        client_t joiners[4];

        /* Ask the radio for the clients that want to join. With no function set there are none */
        int count = adapter->radio->list_new_clients ? adapter->radio->list_new_clients(adapter, adapter->radio, joiners) : 0;
        for (int i = 0; i < count && i < 4; i++) {
            bool already_joined = false;
            for (uint8_t k = 0; k < adapter->client_count; k++) {
                if (adapter->clients[k].id == joiners[i].id) {
                    already_joined = true; /* A client with this id is already in the list */
                }
            }
            if (!already_joined && adapter->client_count < clients_allowed(adapter)) {
                adapter->clients[adapter->client_count++] = joiners[i]; /* Add the client while there is room */
                uart_log_message(adapter->log, LOG_STATE, "client %u joined with id 0x%04X", joiners[i].client_number, joiners[i].id);
            }
        }
        add_joined_clients_as_responses(adapter);
        return COMMAND_OK;
    }

    /* 0x1B, the GBA stops taking new clients. Answered with one word for each client that has joined */
    case CMD_HOST_END:
        if (adapter->role != ROLE_HOST) {
            return COMMAND_WRONG_STATE;
        }
        adapter->host_open = false;

        /* Only the clients are sent, the same as for 0x1A. librfu reads every response word as a client (rfu_STC_readChildList) */
        add_joined_clients_as_responses(adapter);
        return COMMAND_OK;

    /* 0x1C, the GBA starts searching for hosts. Only acked, and only allowed while the adapter has no role */
    case CMD_SEARCH_START:
        if (adapter->role == ROLE_HOST && !adapter->host_open && adapter->client_count == 0) {
            adapter->role = ROLE_NONE; /* The Union Room ends a host turn nobody joined, then searches */
        }
        if (adapter->role != ROLE_NONE) {
            return COMMAND_WRONG_STATE;
        }
        adapter->searching = true;
        return COMMAND_OK;

    /* 0x1D, the GBA asks which hosts have been found so far. Answered with 7 words for every beacon the radio hears */
    case CMD_SEARCH_POLL:
        if (!adapter->searching) {
            return COMMAND_WRONG_STATE; /* Only allowed during a search */
        }
        add_broadcasts_as_responses(adapter);
        return COMMAND_OK;

    /* 0x1E, the GBA stops searching. Answered with the beacons once more, the same as for 0x1D */
    case CMD_SEARCH_END:
        if (!adapter->searching) {
            return COMMAND_WRONG_STATE; /* Only allowed during a search */
        }
        adapter->searching = false;
        add_broadcasts_as_responses(adapter);
        return COMMAND_OK;

    /* 0x1F, the GBA asks to connect to a host, its one word is the id of the host. The station is asked to let the GBA join, only acked */
    case CMD_CONNECT_START:
        if (adapter->role == ROLE_HOST || adapter->words_received != 1) {
            return COMMAND_WRONG_STATE; /* A host cannot connect, and the command needs exactly one word */
        }
        adapter->role = ROLE_CLIENT;
        adapter->connected = false;                            /* Not connected until the GBA sends 0x21 */
        adapter->connect_target = (uint16_t)adapter->words[0]; /* The id of the host to connect to */
        adapter->connect_polls = 0;
        adapter->client_number = -1; /* No slot unless the station gives one */
        if (adapter->radio->on_join_request) {
            /* Ask the station to let the GBA join. It answers with the GBA's slot, or -1 if it refuses */
            adapter->client_number = (int8_t)adapter->radio->on_join_request(adapter, adapter->radio, adapter->connect_target);
        }
        if (!adapter->device_id) {
            adapter->device_id = next_device_id(adapter); /* Only if the adapter has no id yet */
        }
        uart_log_message(adapter->log, LOG_STATE, "connecting to 0x%04X (slot %d)", adapter->connect_target, adapter->client_number);
        return COMMAND_OK;

    /* 0x20, the GBA asks how the connection is going. Answered with one word, still connecting, failed, or the GBA's slot and the adapter's id */
    case CMD_CONNECT_POLL: {
        if (adapter->role != ROLE_CLIENT) {
            return COMMAND_WRONG_STATE;
        }
        adapter->connect_polls++; /* Count the polls, the station uses the count to decide when the GBA has joined */

        /* Ask the station how the join is going. -1 is still joining, -2 is failed, anything else is joined. With no function set it has failed */
        int progress = adapter->radio->join_progress ? adapter->radio->join_progress(adapter, adapter->radio) : -2;
        if (progress == -1) {
            add_response(adapter, 0x01000000); /* Still connecting */
        } else if (progress == -2) {
            adapter->role = ROLE_NONE;                              /* The join failed, so the adapter is not a client any more */
            add_response(adapter, (4u << 16) | adapter->device_id); /* Failed */
        } else {
            add_response(adapter, ((uint32_t)adapter->client_number << 16) | adapter->device_id); /* Joined, the GBA's slot then the adapter's id */
        }
        return COMMAND_OK;
    }

    /* 0x21, the GBA finishes connecting. The adapter is a connected client from here. Answered with the GBA's slot and the adapter's id */
    case CMD_CONNECT_END:
        if (adapter->role != ROLE_CLIENT || adapter->client_number < 0) {
            return COMMAND_WRONG_STATE; /* Only a client that was given a slot can finish connecting */
        }
        adapter->connected = true;
        uart_log_message(adapter->log, LOG_STATE, "connected as client %d, id=0x%04X", adapter->client_number, adapter->device_id);
        add_response(adapter, ((uint32_t)adapter->client_number << 16) | adapter->device_id);
        return COMMAND_OK;

    /* 0x24, the GBA sends data. Only acked */
    case CMD_SEND_DATA:
        return gba_sends_data(adapter, false);

    /* 0x25, the GBA sends data then hands the clock over. Only acked, after the ack the board has the clock */
    case CMD_SEND_DATA_AND_WAIT:
        return gba_sends_data(adapter, true);

    /* 0x26, the GBA asks for the data that has arrived for it. Answered with a receive header then the data */
    case CMD_RECEIVE_DATA:
        return gba_reads_data(adapter);

    /* 0x27, the GBA hands the clock over without sending data. Only acked here, the waiting itself starts after the ack */
    case CMD_WAIT:
        if (!(adapter->role == ROLE_HOST || (adapter->role == ROLE_CLIENT && adapter->connected))) {
            return COMMAND_WRONG_STATE; /* Only a host or a connected client can wait */
        }
        return COMMAND_OK;

    /* 0x30, the GBA drops its clients, or leaves its host if it is a client. Only acked */
    case CMD_DISCONNECT:
        return gba_disconnects(adapter);

    /* 0x37, only a host can send it. A data available event is queued and it is acked, after the ack the board has the clock */
    case CMD_RESUME_RETRANSMIT_AND_WAIT:
        if (adapter->role != ROLE_HOST) {
            return COMMAND_WRONG_STATE;
        }
        adapter_queue_event(adapter, EVENT_DATA_AVAILABLE, NULL, 0);
        return COMMAND_OK;

    /* 0x3D, the GBA tells the adapter to go to sleep. It is acked first, then the adapter only sleeps if sleep_after_stop_mode is set */
    case CMD_STOP_MODE:
        adapter->sleep_after_ack = adapter->sleep_after_stop_mode;
        return COMMAND_OK;

    default:
        return COMMAND_UNKNOWN; /* Not one of the commands above */
    }
}

/** @brief Run the command once all of its words have come in, then get the ack and the response words ready to send */
static void finish_command(adapter_t *adapter) {
    uint8_t id = adapter->command_id;
    adapter->response_count = 0; /* Start with no response words */
    adapter->responses_sent = 0;
    adapter->hands_clock_to_adapter = false;
    command_result_t result = run_command(adapter); /* The command adds its own response words */

    /* A command that a real adapter acks but is not implemented here. Ack it with no response words */
    if (result == COMMAND_UNKNOWN && is_undocumented_command(id)) {
        uart_log_message(adapter->log, LOG_INFO, "undocumented but accepted command 0x%02X", id);
        adapter->ack_word = ACK_WORD(id, 0);
        adapter->hands_clock_to_adapter = command_hands_clock_to_adapter(id); /* True for 0x35, the board has the clock after its ack */
        return;
    }

    /* The command is unknown or not allowed at the moment. Send the error ack 0x996601EE with the error code as its one response word */
    if (result != COMMAND_OK) {
        uint32_t code = result == COMMAND_UNKNOWN ? ERROR_UNKNOWN_COMMAND : ERROR_WRONG_STATE;
        uart_log_error(adapter->log, code, result == COMMAND_UNKNOWN ? "unknown command" : "command in wrong state");
        adapter->ack_word = ERROR_ACK_WORD();
        adapter->response_count = 0; /* Drop any response words the command had already added */
        add_response(adapter, code);
        return;
    }

    adapter->ack_word = ACK_WORD(id, adapter->response_count);            /* 0x9966, how many response words follow, then the command id + 0x80 */
    adapter->hands_clock_to_adapter = command_hands_clock_to_adapter(id); /* True for 0x25, 0x27 and 0x37, the board has the clock after the ack */
}

/** @brief Called when the ack of a 0x25 or 0x27 has gone out. The board has the clock from here and waits for something to report */
static void start_waiting(adapter_t *adapter) {
    adapter->step = STEP_WAITING_TO_REPORT;     /* The board has the clock but nothing to report yet */
    adapter->wait_started_ms = adapter->now_ms; /* The wait timeout counts from now */
    uart_log_message(adapter->log, LOG_LINK_STATE, "clock inverted: adapter is master until the GBA acks its command");
    if (adapter->radio->on_gba_waiting) {
        adapter->radio->on_gba_waiting(adapter, adapter->radio); /* Tell the station the GBA is waiting */
    }
}

/** @brief Decide the word the adapter sends in the next exchange. It has to be loaded before the GBA's word is known
 *
 * @param adapter Pointer to the adapter object
 * @param gba_clocks true if the GBA clocks the next word, false if the board does
 * @param word Where the word to send is written
 * @return false if there is no word to send yet, which only happens when the board is the one clocking
 */
bool adapter_word_to_send(adapter_t *adapter, bool gba_clocks, uint32_t *word) {
    adapter->last_word_loaded_valid = false; /* No word decided yet */

    if (adapter->state == ADAPTER_ASLEEP) {
        *word = 0; /* An adapter that is asleep only sends 0 */
    } else if (adapter->state == ADAPTER_LOGGING_IN) {
        /* The first login word is 0. After that the upper half is the next login part and the lower half is the GBA's last lower half inverted */
        *word = 0;
        if (adapter->login_has_previous_word) {
            *word = ((uint32_t)login_parts[adapter->login_phrase_index] << 16) | (~adapter->login_previous_low_half & 0xFFFFu);
        }
    } else if (gba_clocks) {
        /* Command mode and the GBA clocks the word */
        if (adapter->step == STEP_SENDING_ACK) {
            *word = adapter->ack_word; /* The ack of the command */
        } else if (adapter->step == STEP_SENDING_RESPONSES) {
            *word = adapter->responses[adapter->responses_sent]; /* The next response word */
        } else {
            *word = DATA_REQUEST_WORD; /* 0x80000000 while a command or its words are coming in */
        }
    } else {
        /* Command mode and the board clocks the word */
        if (!adapter_holds_clock(adapter)) {
            uart_log_message(adapter->log, LOG_WARNING, "GBA is in slave mode but the adapter did not take the clock (no 0x25/0x27 pending)");
            return false; /* The GBA never handed the clock over, so there is nothing to send */
        }

        /* Nothing is being sent yet, so check for something to report and build its event words */
        if (adapter->step == STEP_WAITING_TO_REPORT) {
            adapter_event_t event;
            if (!next_event_to_report(adapter, &event)) {
                return false; /* Nothing to report yet */
            }

            /* The event word is 0x9966 then the event id. The id keeps all of its lower 16 bits, so the event 0x128 goes out as 0x99660128 */
            adapter->event_words[0] = ((uint32_t)COMMAND_PREFIX << 16) | (event.id & 0xFFFFu);
            adapter->event_word_count = 1;
            if (event.has_word) {
                adapter->event_words[adapter->event_word_count++] = event.word; /* Some events have a second word */
            }
            adapter->event_words_sent = 0;
            adapter->event_id = event.id; /* Remember the id, the GBA's ack is checked against it */
            uart_log_command(adapter->log, event.id, event.has_word ? 1 : 0, true);
            adapter->step = STEP_SENDING_EVENT;
        }

        if (adapter->step == STEP_SENDING_EVENT) {
            *word = adapter->event_words[adapter->event_words_sent]; /* The next word of the event */
        } else {
            *word = DATA_REQUEST_WORD; /* 0x80000000 while the GBA sends its ack of the event */
        }
    }

    adapter->last_word_loaded = *word; /* Remember the word for the log */
    adapter->last_word_loaded_valid = true;
    return true;
}

/** @brief function which handles receiving data during the login handhshake
 *
 *
 * @param adapter pointer to the adapter object
 * @param word Data which has been passed into the spi rx buffer
 */
static void login_word_received(adapter_t *adapter, uint32_t word) {

    /* If application has a previous word then map it to the login phrase, if not then leave it with a value of 0x00000000 */
    uint16_t handshake_section_last_sent = 0;
    if(adapter->login_has_previous_word){
        handshake_section_last_sent = login_parts[adapter->login_phrase_index];
    }

    /* The data will not match when the inverse data is in respect to the previous section's data */
    bool gba_data_matches = (word >> 16) == (~login_parts[adapter->login_phrase_index] & 0xFFFFu);

    /* Proceed to the next section of the data matches and the section index is in range */
    if (gba_data_matches && adapter->login_phrase_index < LOGIN_PART_COUNT - 1){
        adapter->login_phrase_index++;
    };

    /* Save the new data to the adapter object */
    adapter->login_previous_low_half = (uint16_t)word;

    /* logic like adapter_word_to_Send hinges off this to know that this is not the first byte in the handshake, moving from 0x00 to login phrase section */
    adapter->login_has_previous_word = true;

    /* Check to see if the last word was the 0x8001 command indicating that the handshake is complete */
    if (handshake_section_last_sent == ADAPTER_ID) {
        adapter->state = ADAPTER_TAKING_COMMANDS; /* Handshake complete, take commands from now on */
        adapter->step = STEP_WAITING_FOR_COMMAND; /* Wait for commands now */
        uart_log_message(adapter->log, LOG_STATE, "Login handshake completed: Now listening for commands");
    }
}

/** @brief Put the adapter back to the first word of the login without an SD reset. Only the login starts again, nothing else is cleared
 *
 * @param adapter Pointer to the adapter object
 */
void adapter_restart_login(adapter_t *adapter) {
    adapter->state = ADAPTER_LOGGING_IN;
    adapter->step = STEP_WAITING_FOR_COMMAND;
    adapter->login_phrase_index = 0;          /* The login starts at "NI" again */
    adapter->login_has_previous_word = false; /* No login word from the GBA yet */
    adapter->login_previous_low_half = 0;
}

/** @brief Drop the command in progress with its ack and responses, the GBA's next word is taken as a command word
 *
 *  librfu sends the whole command again after giving up on it
 *
 * @param adapter Pointer to the adapter object
 */
void adapter_abandon_command(adapter_t *adapter) {
    adapter->step = STEP_WAITING_FOR_COMMAND; /* The ack is not sent, the next word from the GBA is a command word */
    adapter->response_count = 0;              /* Drop the responses still waiting */
    adapter->responses_sent = 0;
    adapter->hands_clock_to_adapter = false; /* The GBA keeps the clock */
    adapter->sleep_after_ack = false;
    adapter_restart_handshake(adapter); /* Back to the first step of the handshake */
}

/** @brief Handle a word the GBA clocked in command mode. What the word means depends on the step the adapter is at
 *
 * @param adapter Pointer to the adapter object
 * @param word The word received from the GBA
 */
static void word_from_gba_clock(adapter_t *adapter, uint32_t word) {
    uint8_t word_count, id;
    switch (adapter->step) {

    /* The word should be a command word, 0x9966 then how many words follow and the command id */
    case STEP_WAITING_FOR_COMMAND:
        if (!parse_command_word(word, &word_count, &id)) {
            /* Not a command word. librfu has started another ID check (the NINTENDO exchange), which it does without an SD pulse */
            uart_log_message(adapter->log, LOG_STATE, "0x%08X is not a command: the GBA restarted the NINTENDO exchange", (unsigned)word);
            adapter_restart_login(adapter);     /* Back to the first login word */
            login_word_received(adapter, word); /* This word is already the first word of that login */
            return;
        }

        /* A command word. Remember the command id and how many words follow it */
        adapter->command_id = id;
        adapter->command_word_count = word_count;
        adapter->words_received = 0;
        uart_log_command(adapter->log, id, word_count, false);
        if (word_count) {
            adapter->step = STEP_RECEIVING_WORDS; /* The words of the command come next */
        } else {
            finish_command(adapter); /* No words follow, so the command is run straight away */
            adapter->step = STEP_SENDING_ACK;
        }
        return;

    /* The word is one of the words that follow the command word */
    case STEP_RECEIVING_WORDS:
        if (adapter->words_received < MAX_PARAMETER_WORDS) {
            adapter->words[adapter->words_received] = word; /* Words past MAX_PARAMETER_WORDS are counted but not stored */
        }
        adapter->words_received++;
        if (adapter->words_received == adapter->command_word_count) {
            /* That was the last word of the command, so run it */
            if (adapter->words_received > MAX_PARAMETER_WORDS) {
                adapter->words_received = MAX_PARAMETER_WORDS; /* Only count the words that were stored */
            }
            finish_command(adapter);
            adapter->step = STEP_SENDING_ACK;
        }
        return;

    /* The ack has just gone out. The GBA should have sent 0x80000000 with it */
    case STEP_SENDING_ACK:
        if (word != DATA_REQUEST_WORD) {
            uart_log_message(adapter->log, LOG_WARNING, "GBA sent 0x%08X instead of the response request 0x80000000", (unsigned)word);
            if (parse_command_word(word, &word_count, &id)) {
                /* The GBA gave up on this command and sent a new one, so handle the word as a command word */
                adapter->step = STEP_WAITING_FOR_COMMAND;
                word_from_gba_clock(adapter, word);
                return;
            }
        }

        /* A STOP_MODE has been acked and the adapter is set to sleep after it. It sleeps until the next SD reset */
        if (adapter->sleep_after_ack) {
            adapter->sleep_after_ack = false;
            adapter->state = ADAPTER_ASLEEP;
            adapter->step = STEP_WAITING_FOR_COMMAND;
            uart_log_message(adapter->log, LOG_STATE, "STOP_MODE: adapter asleep until SD reset");
            return;
        }

        if (adapter->response_count) {
            adapter->step = STEP_SENDING_RESPONSES; /* The response words go out next */
        } else if (adapter->hands_clock_to_adapter) {
            start_waiting(adapter); /* A 0x25 or 0x27 has been acked, the board has the clock from here */
        } else {
            adapter->step = STEP_WAITING_FOR_COMMAND; /* Nothing more to send, wait for the next command */
        }
        return;

    /* A response word has just gone out. The GBA should have sent 0x80000000 with it */
    case STEP_SENDING_RESPONSES:
        if (word != DATA_REQUEST_WORD) {
            uart_log_message(adapter->log, LOG_WARNING, "GBA sent 0x%08X while reading responses", (unsigned)word);
        }
        adapter->responses_sent++;
        if (adapter->responses_sent >= adapter->response_count) {
            adapter->step = STEP_WAITING_FOR_COMMAND; /* That was the last response word, wait for the next command */
        }
        return;

    default:
        return; /* The other steps are only used while the board has the clock */
    }
}

/** @brief Handle the word the GBA sent while the board clocked one of its own words
 *
 * @param adapter Pointer to the adapter object
 * @param word The word received from the GBA
 */
static void word_from_our_clock(adapter_t *adapter, uint32_t word) {

    /* A word of the event has just gone out. The GBA should have sent 0x80000000 with it */
    if (adapter->step == STEP_SENDING_EVENT) {
        if (word != DATA_REQUEST_WORD) {
            uart_log_message(adapter->log, LOG_WARNING, "GBA sent 0x%08X while the adapter was clocking its command", (unsigned)word);
        }
        adapter->event_words_sent++;
        if (adapter->event_words_sent >= adapter->event_word_count) {
            adapter->step = STEP_WAITING_FOR_EVENT_ACK; /* The whole event has gone out, the next word is for the GBA's ack */
        }
        return;
    }

    /* This word is the GBA's ack of the event. The GBA has the clock again after it */
    if (adapter->step == STEP_WAITING_FOR_EVENT_ACK) {
        uint32_t expected = ACK_WORD(adapter->event_id & 0xFF, 0); /* 0x9966, no words following, then the event id + 0x80 */
        if (word != expected) {
            uart_log_message(adapter->log, LOG_WARNING, "expected ack 0x%08X for adapter command 0x%X, got 0x%08X",
                             (unsigned)expected, adapter->event_id, (unsigned)word);
        }
        adapter->step = STEP_WAITING_FOR_COMMAND; /* A wrong ack is only logged, the next word is a command word either way */
        uart_log_message(adapter->log, LOG_LINK_STATE, "GBA is master again");
    }
}

/** @brief Handle the word the GBA sent in the exchange that has just finished, then get the handshake ready for the next word
 *
 * @param adapter Pointer to the adapter object
 * @param gba_clocked true if the GBA clocked the word, false if the board did
 * @param word The word received from the GBA
 */
void adapter_word_received(adapter_t *adapter, bool gba_clocked, uint32_t word) {

    const char *note = ""; /* Extra text for this word's line in the log */

    if (adapter->state == ADAPTER_ASLEEP) {
        note = "asleep after STOP_MODE: needs an SD reset"; /* The word is ignored while the adapter is asleep */

    } else if (adapter->state == ADAPTER_LOGGING_IN) {
        uint8_t word_count, id;

        if (!parse_command_word(word, &word_count, &id)) {
            login_word_received(adapter, word); /* Not a command word, so it is a word of the login */

        } else if (adapter->ignore_commands_before_login) {
            /* A command word before the login has finished is ignored, a real adapter needs the login first */
            uart_log_message(adapter->log, LOG_INFO, "command word 0x%08X before login: ignored (real adapters need the NINTENDO exchange first)",
                             (unsigned)word);

        } else {
            /* Commands are allowed before the login, so switch to command mode and handle the word as a command word */
            uart_log_message(adapter->log, LOG_INFO, "lenient mode: command before login, switching to command mode");
            adapter->state = ADAPTER_TAKING_COMMANDS;
            adapter->step = STEP_WAITING_FOR_COMMAND;
            word_from_gba_clock(adapter, word);
        }

    } else if (!gba_clocked) {
        word_from_our_clock(adapter, word); /* Command mode and the board clocked this word */

    } else {
        /* Command mode and the GBA clocked this word */
        if (adapter_holds_clock(adapter)) {
            /* The GBA clocked a word while the board had the clock. Give the clock up and take the word as a command word */
            uart_log_message(adapter->log, LOG_WARNING, "GBA clocked a word while the adapter owns the clock; leaving wait state");
            adapter->step = STEP_WAITING_FOR_COMMAND;
        }
        word_from_gba_clock(adapter, word);
    }

    /* Log the word each side sent */
    uart_log_word_exchange(adapter->log, word, adapter->last_word_loaded, adapter->last_word_loaded_valid, gba_clocked, note);
    prepare_next_handshake(adapter, gba_clocked); /* Get the handshake ready for the next word */
}

/** @brief Do a whole exchange in one call, adapter_word_to_send() then adapter_word_received(). Used by the console commands and the host tests
 *
 * @param adapter Pointer to the adapter object
 * @param gba_clocks true if the GBA clocks the word, false if the board does
 * @param gba_word The word the GBA sends
 * @param adapter_word Where the word the adapter sends is written
 * @return false if the adapter had no word to send, adapter_word is not written then
 */
bool adapter_exchange_word(adapter_t *adapter, bool gba_clocks, uint32_t gba_word, uint32_t *adapter_word) {
    if (!adapter_word_to_send(adapter, gba_clocks, adapter_word)) {
        uart_log_word_exchange(adapter->log, gba_word, 0, false, gba_clocks, ""); /* Nothing to send, so the GBA's word is only logged */
        prepare_next_handshake(adapter, gba_clocks);
        return false;
    }
    adapter_word_received(adapter, gba_clocks, gba_word); /* Handle the GBA's word */
    return true;
}

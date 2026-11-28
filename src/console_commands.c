#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "console_commands.h"
#include "trade_board.h"

/** @brief Set up the console for an adapter
 *
 * @param console The console to set up
 * @param adapter The adapter the lines act on
 * @param get_wall_time_ms Function that gives the real time in ms
 * @param wall_time_context Passed to get_wall_time_ms
 */
void console_init(console_t *console, adapter_t *adapter, uint32_t (*get_wall_time_ms)(void *), void *wall_time_context) {
    memset(console, 0, sizeof *console); /* Start with every setting off */
    console->adapter = adapter;
    console->get_wall_time_ms = get_wall_time_ms;
    console->wall_time_context = wall_time_context;
}

/** @brief Get the time to tell the adapter. The virtual clock once a T line has been used, otherwise the real time */
static uint32_t current_time_ms(const console_t *console) {
    if (console->virtual_clock) {
        return console->adapter->now_ms; /* Time only moves when a T line moves it */
    }
    return console->get_wall_time_ms ? console->get_wall_time_ms(console->wall_time_context) : 0;
}

/** @brief Turn hex digits into bytes, "0a1b2c" becomes 0x0a 0x1b 0x2c
 *
 * @param hex The hex digits, two for each byte
 * @param bytes Where the bytes go
 * @param max_bytes Size of bytes
 * @return How many bytes were written
 */
static int hex_to_bytes(const char *hex, uint8_t *bytes, int max_bytes) {
    int count = 0;
    size_t length = strlen(hex);
    for (size_t i = 0; i + 1 < length && count < max_bytes; i += 2) {
        char pair[3] = { hex[i], hex[i + 1], 0 }; /* Two digits make one byte */
        bytes[count++] = (uint8_t)strtoul(pair, NULL, 16);
    }
    return count;
}

/** @brief Handle an E line, it injects data or an event as if it had come over the radio
 *
 * @param console The console
 * @param words The line split into words, words[1] says what to inject
 * @param word_count How many words the line has
 * @param print Function that prints the reply
 * @param print_context Passed to print
 */
static void handle_event_command(console_t *console, char **words, int word_count, console_print_fn print, void *print_context) {
    adapter_t *adapter = console->adapter;
    char reply[128];

    /* E host_data <hex> gives the GBA bytes as if the station had sent them */
    if (!strcmp(words[1], "host_data") && word_count >= 3) {
        uint8_t data[MAX_HOST_SEND_BYTES];
        int size = hex_to_bytes(words[2], data, sizeof data);
        if (adapter->role == ROLE_CLIENT) {
            adapter_give_data_to_gba(adapter, data, (uint8_t)size); /* Only when the GBA is a client */
        }
        print(print_context, "OK");
        return;
    }

    /* E push <id> [word] queues an event, with one extra word if the line has one */
    if (!strcmp(words[1], "push") && word_count >= 3) {
        uint16_t id = (uint16_t)strtoul(words[2], NULL, 16);
        uint32_t event_word = word_count >= 4 ? (uint32_t)strtoul(words[3], NULL, 16) : 0;
        adapter_queue_event(adapter, id, &event_word, word_count >= 4 ? 1 : 0);
        print(print_context, "OK");
        return;
    }

    /* E disconnect [lost] queues a disconnected event */
    if (!strcmp(words[1], "disconnect")) {
        uint32_t reason = (word_count >= 3 && !strcmp(words[2], "lost")) ? 0x100 : 0; /* Bit 8 is set for a lost link */
        adapter_queue_event(adapter, EVENT_DISCONNECTED, &reason, 1);
        print(print_context, "OK");
        return;
    }

    snprintf(reply, sizeof reply, "ERR unknown event %s", words[1]);
    print(print_context, reply);
}

/** @brief Handle a G line. The PC companion uses them to load the station's gift and to set how it is kept
 *
 * @param station The station, NULL if the adapter has none
 * @param words The line split into words, words[1] is the G command
 * @param word_count How many words the line has
 * @param print Function that prints the reply
 * @param print_context Passed to print
 */
static void handle_gift_command(station_t *station, char **words, int word_count, console_print_fn print, void *print_context) {
    char reply[64];
    if (!station) {
        print(print_context, "ERR no station");
        return;
    }

    /* G begin <name> <ram script bytes> starts a fresh upload */
    if (!strcmp(words[1], "begin") && word_count >= 4) {
        station_gift_begin(station, words[2], (uint16_t)strtoul(words[3], NULL, 10));
        print(print_context, "OK");
        return;
    }

    /* G card <offset> <hex> and G script <offset> <hex> carry the bytes, 64 bytes a line */
    if ((!strcmp(words[1], "card") || !strcmp(words[1], "script")) && word_count >= 4) {
        uint8_t bytes[64];
        int count = hex_to_bytes(words[3], bytes, sizeof bytes);

        /* The s of script sends the bytes to the RAM script, otherwise they go to the card */
        bool fits = station_gift_write(station, words[1][0] == 's', (uint16_t)strtoul(words[2], NULL, 10), bytes, (uint16_t)count);
        print(print_context, fits ? "OK" : "ERR past the end of the buffer");
        return;
    }

    /* G commit arms the gift, or keeps it for the next session if a GBA is being served */
    if (!strcmp(words[1], "commit")) {
        print(print_context, station_gift_commit(station) ? "OK armed" : "OK next");
        return;
    }

    /* G drop forgets the gift, the station is unarmed again */
    if (!strcmp(words[1], "drop")) {
        station_gift_drop(station);
        print(print_context, "OK");
        return;
    }

    /* G keep 0|1 sets if the station stays armed after a delivery */
    if (!strcmp(words[1], "keep") && word_count >= 3) {
        station->stay_armed = atoi(words[2]) != 0;
        print(print_context, "OK");
        return;
    }

    snprintf(reply, sizeof reply, "ERR unknown gift command %s", words[1]);
    print(print_context, reply);
}

/** @brief Handle a P line. The PC companion uses them to put a Pokemon on the Union Room's Trading Board
 *
 * @param station The station, NULL if the adapter has none
 * @param words The line split into words, words[1] is the P command
 * @param word_count How many words the line has
 * @param print Function that prints the reply
 * @param print_context Passed to print
 */
static void handle_offer_command(station_t *station, char **words, int word_count, console_print_fn print, void *print_context) {
    char reply[64];
    if (!station) {
        print(print_context, "ERR no station");
        return;
    }

    /* P begin <name> <species> <level> <wanted type> starts a fresh upload */
    if (!strcmp(words[1], "begin") && word_count >= 6) {
        unsigned long species = strtoul(words[3], NULL, 10);
        int level = atoi(words[4]), wanted_type = atoi(words[5]);

        /* Check the values against what the beacon's fields hold */
        if (species < 1 || species > 1023 || level < 1 || level > 100 || wanted_type > 17) {
            print(print_context, "ERR species 1-1023, level 1-100, type 0-17");
            return;
        }
        station_offer_begin(station, words[2], (uint16_t)species, (uint8_t)level, (uint8_t)wanted_type);
        print(print_context, "OK");
        return;
    }

    /* P mon <offset> <hex> carries the bytes of the Pokemon, 64 bytes a line */
    if (!strcmp(words[1], "mon") && word_count >= 4) {
        uint8_t bytes[64];
        int count = hex_to_bytes(words[3], bytes, sizeof bytes);
        bool fits = station_offer_write(station, (uint16_t)strtoul(words[2], NULL, 10), bytes, (uint16_t)count);
        print(print_context, fits ? "OK" : "ERR past the end of the buffer");
        return;
    }

    /* P trainer <name> <id> <secret id> <gender> sets who the station is in the Union Room */
    if (!strcmp(words[1], "trainer") && word_count >= 6) {
        station_set_trainer(station, words[2], (uint16_t)strtoul(words[3], NULL, 10), (uint16_t)strtoul(words[4], NULL, 10), (uint8_t)atoi(words[5]));
        print(print_context, "OK");
        return;
    }

    /* P commit puts the offer on the board, or keeps it for the next session if a GBA is being served */
    if (!strcmp(words[1], "commit")) {
        print(print_context, station_offer_commit(station) ? "OK armed" : "OK next");
        return;
    }

    /* P drop takes the offer off the board */
    if (!strcmp(words[1], "drop")) {
        station_offer_drop(station);
        print(print_context, "OK");
        return;
    }

    /* P keep 0|1 sets if the offer stays on the board after a trade */
    if (!strcmp(words[1], "keep") && word_count >= 3) {
        station->stay_on_board = atoi(words[2]) != 0;
        print(print_context, "OK");
        return;
    }

    snprintf(reply, sizeof reply, "ERR unknown offer command %s", words[1]);
    print(print_context, reply);
}

/** @brief Add what the GBA said about itself in GAME_CONFIG to the status line. Its version, language and player name
 *
 *  Until the GBA has sent a GAME_CONFIG the text added is " game=none".
 *
 * @param adapter The adapter, its own_beacon holds the words sent with GAME_CONFIG
 * @param text The status line so far, the new text goes on its end
 * @param text_size Size of text
 */
static void append_game(const adapter_t *adapter, char *text, size_t text_size) {
    static const char *version_names[] = { "none", "sapphire", "ruby", "emerald", "firered", "leafgreen" };
    static const char *language_names[] = { "none", "japanese", "english", "french", "italian", "german", "unknown", "spanish" };
    size_t length = strlen(text);

    if (adapter->own_beacon[0] == 0) { /* Cleared by every reset pulse, filled by the next GAME_CONFIG */
        snprintf(text + length, text_size - length, " game=none");
        return;
    }

    /* Turn the six words into bytes. The serial, the 13 bytes of RfuGameData, a checksum, then the name */
    uint8_t beacon[24];
    for (int i = 0; i < 24; i++) {
        beacon[i] = (uint8_t)(adapter->own_beacon[i / 4] >> (8 * (i % 4)));
    }

    /* The language is in bits 0-3 and the version in bits 10-13 of RfuGameCompatibilityData */
    uint16_t compatibility = (uint16_t)(beacon[2] | beacon[3] << 8);
    uint8_t version = (compatibility >> 10) & 0xF;
    uint8_t language = compatibility & 0xF;

    char player[9];
    gen3_to_ascii(player, &beacon[16], 8); /* The player's name is Gen 3 text */
    snprintf(text + length, text_size - length, " game=%s lang=%s player=%s",
        version < 6 ? version_names[version] : "unknown", language < 8 ? language_names[language] : "unknown", player[0] ? player : "-");
}

/** @brief Build the status line, the reply to S. The main loop also prints it when something changes
 *
 *  The line holds the adapter's state, the station's phase, the gifts and offers, the trade, then the GBA's game.
 *
 * @param adapter The adapter
 * @param text Where the line goes
 * @param text_size Size of text
 */
void console_status_line(const adapter_t *adapter, char *text, size_t text_size) {
    static const char *state_names[] = { "sleep", "login", "command" };
    static const char *step_names[] = { "idle", "params", "ack", "response", "wait_idle", "wait_tx", "wait_ack" };
    const char *role_name = adapter->role == ROLE_HOST ? "host" : adapter->role == ROLE_CLIENT ? "client" : "None";
    const station_t *station = adapter->radio->station;

    /* The adapter's part of the line */
    int length = snprintf(text, text_size, "S state=%s sub=%s role=%s id=%04X connected=%s clients=%u events=%u",
        state_names[adapter->state], step_names[adapter->step], role_name, adapter->device_id,
        adapter->connected ? "True" : "False", adapter->client_count, adapter->events_count);
    if (!station || length < 0 || (size_t)length >= text_size) {
        return; /* No station, or no room left for its part */
    }

    /* The station's part, then the GBA's game */
    snprintf(text + length, text_size - (size_t)length,
        " station=%s gift=%s next=%s keep=%d offer=%s offer_next=%s offer_keep=%d session=%s trade=%s",
        station_phase_name(station_phase(station)), station->gift.loaded ? station->gift.name : "-",
        station->next_gift.loaded ? station->next_gift.name : "-", station->stay_armed,
        station->offer.loaded ? station->offer.name : "-", station->next_offer.loaded ? station->next_offer.name : "-",
        station->stay_on_board, station_session_name(station->session),
        station->session == SESSION_TRADE ? trade_board_step_name(station) : "-");
    append_game(adapter, text, text_size);
}

/** @brief Build the line that gives the PC companion the Pokemon the GBA gave in a trade. "M " then its 100 bytes as hex
 *
 * @param station The station, the Pokemon is kept in its trade
 * @param text Where the line goes
 * @param text_size Size of text, CONSOLE_POKEMON_LINE_SIZE holds the whole line
 */
void console_pokemon_line(const station_t *station, char *text, size_t text_size) {
    int length = snprintf(text, text_size, "M ");
    for (int i = 0; i < POKEMON_SIZE && length + 3 <= (int)text_size; i++) { /* Stops early if the next byte would not fit */
        length += snprintf(text + length, text_size - (size_t)length, "%02X", station->trade.their_pokemon[i]);
    }
}

/** @brief Carry out one line from the console and print its reply
 *
 * @param console The console
 * @param line The line to carry out
 * @param print Function that prints one line of the reply
 * @param print_context Passed to print
 */
void console_handle_line(console_t *console, const char *line, console_print_fn print, void *print_context) {
    adapter_t *adapter = console->adapter;
    char copy[200]; /* Room for "E host_data" with 87 bytes of hex */
    char reply[CONSOLE_STATUS_LINE_SIZE];

    /* Work on a copy of the line, strtok changes the text it splits */
    strncpy(copy, line, sizeof copy - 1);
    copy[sizeof copy - 1] = 0;

    /* Split the line into at most six words */
    char *words[6];
    int word_count = 0;
    for (char *word = strtok(copy, " \t\r\n"); word && word_count < 6; word = strtok(NULL, " \t\r\n")) {
        words[word_count++] = word;
    }
    if (!word_count) {
        return; /* An empty line */
    }

    /* The command is the first letter of the first word, a small letter is made a capital */
    char command = words[0][0];
    if (command >= 'a' && command <= 'z') {
        command = (char)(command - 32);
    }

    /* In the live builds the interrupts own the wires, so the lines that drive them are refused */
    if (console->read_only && (command == 'D' || command == 'O' || command == 'X' || command == 'T')) {
        print(print_context, "ERR live mode: the SIO interrupts own this line");
        return;
    }

    switch (command) {
    case 'D': /* Set the SD level */
        if (word_count < 2) {
            break; /* Too few words */
        }
        adapter_sd_line_changed(adapter, (uint8_t)atoi(words[1]));
        print(print_context, "OK");
        return;
    case 'O': /* Set the SO level, the reply is the SI level */
        if (word_count < 2) {
            break; /* Too few words */
        }
        snprintf(reply, sizeof reply, "I %d", adapter_so_line_changed(adapter, (uint8_t)atoi(words[1])));
        print(print_context, reply);
        return;
    case 'X': { /* Exchange one word */
        if (word_count < 3) {
            break; /* Too few words */
        }
        bool gba_clocks = words[1][0] == 'M' || words[1][0] == 'm'; /* M means the GBA clocks, S means the board clocks */
        uint32_t gba_word = (uint32_t)strtoul(words[2], NULL, 16);
        uint32_t adapter_word;
        adapter_set_time(adapter, current_time_ms(console));
        if (adapter_exchange_word(adapter, gba_clocks, gba_word, &adapter_word)) {
            snprintf(reply, sizeof reply, "R %08X %d", (unsigned)adapter_word, adapter->si_level); /* The adapter's word and the SI level */
        } else {
            snprintf(reply, sizeof reply, "W %d", adapter->si_level); /* The board has the clock and nothing to send yet */
        }
        print(print_context, reply);
        return;
    }
    case 'I': /* Read the SI level */
        snprintf(reply, sizeof reply, "I %d", adapter->si_level);
        print(print_context, reply);
        return;
    case 'T': /* Move the virtual clock on */
        if (word_count < 2) {
            break; /* Too few words */
        }
        console->virtual_clock = true; /* From now on time only moves when a T line moves it */
        adapter_set_time(adapter, adapter->now_ms + (uint32_t)strtoul(words[1], NULL, 10));
        print(print_context, "OK");
        return;
    case 'E': /* Inject data or an event */
        if (word_count < 2) {
            break; /* Too few words */
        }
        handle_event_command(console, words, word_count, print, print_context);
        return;
    case 'G': /* The gift */
        if (word_count < 2) {
            break; /* Too few words */
        }
        handle_gift_command(adapter->radio->station, words, word_count, print, print_context);
        return;
    case 'P': /* The offer for the Trading Board */
        if (word_count < 2) {
            break; /* Too few words */
        }
        handle_offer_command(adapter->radio->station, words, word_count, print, print_context);
        return;
    case 'S': /* Print the status line */
        console_status_line(adapter, reply, sizeof reply);
        print(print_context, reply);
        return;
    case 'L': { /* Print the log */
        if (word_count >= 2 && strcmp(words[1], "text")) {
            print(print_context, "ERR only text traces on this side");
            print(print_context, ".");
            return;
        }
        char text[200];
        for (uint16_t i = 0; i < uart_log_count(adapter->log); i++) {
            uart_log_entry_text(adapter->log, i, text, sizeof text);
            print(print_context, text);
        }
        print(print_context, "."); /* A line with only a dot ends the reply */
        return;
    }
    case 'R': /* Clear the log */
        uart_log_clear(adapter->log);
        print(print_context, "OK");
        return;
    case 'Q': /* Quit */
        console->quit = true;
        print(print_context, "BYE");
        return;
    default:
        break;
    }

    /* Reached by an unknown command, and by a known one with too few words */
    snprintf(reply, sizeof reply, "ERR bad line: %s", words[0]);
    print(print_context, reply);
}

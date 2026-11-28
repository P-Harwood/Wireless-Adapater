#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "uart_log.h"
#include "adapter_protocol.h"

/** @brief Set up the log on an array of slots
 *
 * @param log The log to set up
 * @param entries The array of slots the entries are kept in
 * @param capacity How many slots the array has
 * @param get_time_ms Function that gives the time in ms for a new entry
 * @param time_context Passed to get_time_ms
 */
void uart_log_init(uart_log_t *log, uart_log_entry_t *entries, uint16_t capacity, uint32_t (*get_time_ms)(void *), void *time_context) {
    memset(log, 0, sizeof *log); /* Start from an empty log */
    log->entries = entries;
    log->capacity = capacity;
    log->get_time_ms = get_time_ms;
    log->time_context = time_context;
}

/** @brief Empty the log */
void uart_log_clear(uart_log_t *log) {
    log->count = 0; /* total_added keeps counting, so a reader's position stays valid and new lines still print */
    log->overwritten = 0;
}

/** @brief Get the next free slot for a new entry. When the ring is full the oldest entry is given up
 *
 * @return The new entry with its time and kind filled in, or NULL if there is no log
 */
static uart_log_entry_t *new_entry(uart_log_t *log, log_kind_t kind) {
    if (!log || !log->entries || !log->capacity) {
        return NULL; /* No log to add to */
    }

    uint16_t index = (uint16_t)((log->oldest + log->count) % log->capacity); /* The slot after the newest entry */
    if (log->count == log->capacity) {
        log->oldest = (uint16_t)((log->oldest + 1) % log->capacity); /* The ring is full, the oldest entry is overwritten */
        log->overwritten++;
    } else {
        log->count++;
    }
    log->total_added++;

    uart_log_entry_t *entry = &log->entries[index];
    memset(entry, 0, sizeof *entry); /* Clear what was in the slot */
    entry->time_ms = log->get_time_ms ? log->get_time_ms(log->time_context) : 0; /* Time of the entry, 0 if no clock was given */
    entry->kind = (uint8_t)kind;
    return entry;
}

/** @brief Copy a text into an entry's message, cut short if it does not fit */
static void copy_message(uart_log_entry_t *entry, const char *text) {
    if (!text) {
        return; /* No text given */
    }
    strncpy(entry->message, text, sizeof entry->message - 1);
    entry->message[sizeof entry->message - 1] = 0; /* Make sure the message is terminated */
}

/** @brief Check if a command or an event is part of the link traffic that goes on every frame */
static bool is_link_traffic(uint16_t id, bool adapter_to_gba) {
    if (adapter_to_gba) {
        return id == 0x27 || id == 0x28 || id == 0x128; /* The adapter's events */
    }
    return id == 0x11 || (id >= 0x24 && id <= 0x27); /* LINK_STATUS and the data commands */
}

/** @brief Add a word exchange to the log, one word each way
 *
 * @param log The log
 * @param gba_word The word the GBA sent
 * @param adapter_word The word the adapter sent
 * @param has_adapter_word false if the adapter had nothing to send yet
 * @param gba_clocked true if the GBA drove the clock, false if the board did
 * @param note Text printed after the words, may be NULL
 */
void uart_log_word_exchange(uart_log_t *log, uint32_t gba_word, uint32_t adapter_word, bool has_adapter_word, bool gba_clocked, const char *note) {
    if (!log || log->skip_word_lines) {
        return; /* No log, or the word lines are switched off */
    }
    uart_log_entry_t *entry = new_entry(log, LOG_WORD_EXCHANGE);
    if (!entry) {
        return;
    }
    entry->gba_word = gba_word;
    entry->adapter_word = adapter_word;
    entry->has_adapter_word = has_adapter_word;
    entry->gba_clocked = gba_clocked;
    copy_message(entry, note);
}

/** @brief Add a change of level on SO, SI or SD to the log
 *
 * @param log The log
 * @param line LOG_SO_LEVEL, LOG_SI_LEVEL or LOG_SD_LEVEL
 * @param level The new level
 * @param note Text printed after the level, may be NULL
 */
void uart_log_line_level(uart_log_t *log, log_kind_t line, uint8_t level, const char *note) {
    if (!log) {
        return;
    }
    if (log->skip_handshake_lines && (line == LOG_SO_LEVEL || line == LOG_SI_LEVEL)) {
        return; /* The handshake lines are switched off */
    }
    uart_log_entry_t *entry = new_entry(log, line);
    if (!entry) {
        return;
    }
    entry->level = level;
    copy_message(entry, note);
}

/** @brief Add a command from the GBA or an event from the adapter to the log
 *
 * @param log The log
 * @param id The command or event id
 * @param word_count How many words follow it
 * @param adapter_to_gba false for a command from the GBA, true for an event from the adapter
 */
void uart_log_command(uart_log_t *log, uint16_t id, uint8_t word_count, bool adapter_to_gba) {
    if (!log) {
        return;
    }
    if (log->skip_link_traffic && is_link_traffic(id, adapter_to_gba)) {
        return; /* The link traffic is switched off */
    }
    uart_log_entry_t *entry = new_entry(log, LOG_COMMAND);
    if (!entry) {
        return;
    }
    entry->command_id = id;
    entry->word_count = word_count;
    entry->adapter_to_gba = adapter_to_gba;
}

/** @brief Add an error to the log
 *
 * @param log The log
 * @param code A number printed after the message
 * @param message The text of the error
 */
void uart_log_error(uart_log_t *log, uint32_t code, const char *message) {
    uart_log_entry_t *entry = new_entry(log, LOG_ERROR);
    if (!entry) {
        return;
    }
    entry->error_code = code;
    copy_message(entry, message);
}

/** @brief Add a message to the log, written like printf
 *
 * @param log The log
 * @param kind LOG_STATE, LOG_INFO, LOG_WARNING, LOG_LINK_STATE or LOG_LINK_INFO
 * @param format printf style format, followed by its arguments
 */
void uart_log_message(uart_log_t *log, log_kind_t kind, const char *format, ...) {
    if (!log) {
        return;
    }
    if (log->skip_link_traffic && (kind == LOG_LINK_STATE || kind == LOG_LINK_INFO)) {
        return; /* The link traffic is switched off */
    }
    uart_log_entry_t *entry = new_entry(log, kind);
    if (!entry) {
        return;
    }
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(entry->message, sizeof entry->message, format, arguments); /* Build the text, cut short if it does not fit */
    va_end(arguments);
}

/** @brief Get how many entries the log holds */
uint16_t uart_log_count(const uart_log_t *log) {
    return log ? log->count : 0;
}

/** @brief Turn a held entry into its line of text
 *
 * @param log The log
 * @param index Which entry, 0 is the oldest one held
 * @param text Where the line goes
 * @param text_size Size of text
 */
void uart_log_entry_text(const uart_log_t *log, uint16_t index, char *text, size_t text_size) {
    const uart_log_entry_t *entry = &log->entries[(log->oldest + index) % log->capacity]; /* Find the entry in the ring */
    unsigned long ms = entry->time_ms;                      /* Whole milliseconds, printf's %f would need a heap on the MCU */
    const char *who = entry->gba_clocked ? "GBA>" : "ADP>"; /* Who drove the clock */

    switch (entry->kind) {
    case LOG_WORD_EXCHANGE:
        if (entry->has_adapter_word) {
            snprintf(text, text_size, "%9lu  %s  gba=%08X  adapter=%08X  %s", ms, who,
                (unsigned)entry->gba_word, (unsigned)entry->adapter_word, entry->message);
        } else {
            snprintf(text, text_size, "%9lu  %s  gba=%08X  adapter=   (wait)  %s", ms, who, (unsigned)entry->gba_word, entry->message);
        }
        break;
    case LOG_SO_LEVEL:
        snprintf(text, text_size, "%9lu  line SO=%d %s", ms, entry->level, entry->message);
        break;
    case LOG_SI_LEVEL:
        snprintf(text, text_size, "%9lu  line SI=%d %s", ms, entry->level, entry->message);
        break;
    case LOG_SD_LEVEL:
        snprintf(text, text_size, "%9lu  line SD=%d %s", ms, entry->level, entry->message);
        break;
    case LOG_COMMAND:
        snprintf(text, text_size, "%9lu  ---- %s 0x%02X %s (%d params) ----", ms, entry->adapter_to_gba ? "adapter>gba" : "gba>adapter",
            (unsigned)entry->command_id, entry->adapter_to_gba ? event_name(entry->command_id) : command_name((uint8_t)entry->command_id),
            entry->word_count);
        break;
    case LOG_ERROR:
        snprintf(text, text_size, "%9lu  [error] %s (code %u)", ms, entry->message, (unsigned)entry->error_code);
        break;
    case LOG_STATE:
    case LOG_LINK_STATE:
        snprintf(text, text_size, "%9lu  [state] %s", ms, entry->message);
        break;
    case LOG_INFO:
    case LOG_LINK_INFO:
        snprintf(text, text_size, "%9lu  [info] %s", ms, entry->message);
        break;
    case LOG_WARNING:
        snprintf(text, text_size, "%9lu  [warn] %s", ms, entry->message);
        break;
    default:
        snprintf(text, text_size, "%9lu  ?", ms);
        break;
    }
}

/** @brief Get the next line that has not been printed yet, for whoever prints the log
 *
 * @param log The log
 * @param reader_position Counts the entries the reader has printed, it is moved on by this call
 * @param text Where the line goes
 * @param text_size Size of text
 * @return false when there is nothing new to print
 */
bool uart_log_next_line(const uart_log_t *log, uint32_t *reader_position, char *text, size_t text_size) {
    uint32_t oldest_held = log->total_added - log->count; /* Number of the oldest entry still in the ring */
    if (*reader_position < oldest_held) {
        *reader_position = oldest_held; /* The reader fell behind, the entries in between were overwritten */
    }
    if (*reader_position >= log->total_added) {
        return false; /* Nothing new */
    }
    uart_log_entry_text(log, (uint16_t)(*reader_position - oldest_held), text, text_size);
    (*reader_position)++;
    return true;
}

/** @brief The log that is printed on the console
 *
 *  Code anywhere, interrupts included, adds entries. Adding one only fills a slot in RAM, so it takes microseconds.
 *  The main loop takes the oldest entry, turns it into a line of text and prints it, about 7 ms a line on the UART.
 *  The slots are a fixed array used as a ring. When they are all full a new entry overwrites the oldest one, so
 *  adding an entry never has to wait for the printing. The lines have the same text format as the Python model's trace.py.
 */
#ifndef UART_LOG_H
#define UART_LOG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The kinds of log entry and what each one prints */
typedef enum {
    LOG_WORD_EXCHANGE, /* One word each way, prints "GBA>  gba=9966001D  adapter=80000000" */
    LOG_SO_LEVEL,      /* SO changed level, prints "line SO=1 ..." */
    LOG_SI_LEVEL,      /* SI changed level, prints "line SI=0" */
    LOG_SD_LEVEL,      /* SD changed level, prints "line SD=1 reset" */
    LOG_COMMAND,       /* A command or an event, prints "---- gba>adapter 0x1D SP_POLL (0 params) ----" */
    LOG_ERROR,         /* Prints "[error] ..." */
    LOG_STATE,         /* Prints "[state] ..." */
    LOG_INFO,          /* Prints "[info] ..." */
    LOG_WARNING,       /* Prints "[warn] ..." */
    LOG_LINK_STATE,    /* Prints "[state] ...", for the link traffic that goes on every frame */
    LOG_LINK_INFO      /* Prints "[info] ...", for the link traffic that goes on every frame */
} log_kind_t;

/* One log entry. Which fields are used depends on the kind */
typedef struct {
    uint32_t time_ms;      /* Milliseconds since start up, the first column of the line */
    uint8_t kind;          /* A log_kind_t */
    bool gba_clocked;      /* Word exchange, true prints GBA> (the GBA drove the clock) and false prints ADP> (the board did) */
    bool has_adapter_word; /* Word exchange, false while the adapter had nothing to send yet */
    bool adapter_to_gba;   /* Command, false for a command from the GBA and true for an event from the adapter */
    uint8_t level;         /* The new level, for the three line kinds */
    uint8_t word_count;    /* Command, how many words follow it */
    uint16_t command_id;   /* Command, its id */
    uint32_t gba_word;     /* Word exchange, the GBA's word */
    uint32_t adapter_word; /* Word exchange, the adapter's word */
    uint32_t error_code;   /* Error, its code */
    char message[96];      /* The text of the entry */
} uart_log_entry_t;

typedef struct {
    uart_log_entry_t *entries;                   /* The array of slots */
    uint16_t capacity;                           /* How many slots there are */
    uint16_t oldest;                             /* Index of the oldest entry still held */
    uint16_t count;                              /* How many entries are held */
    uint32_t total_added;                        /* Entries ever added. A reader's position is counted in these */
    uint32_t overwritten;                        /* Entries lost because the reader fell behind */
    uint32_t (*get_time_ms)(void *time_context); /* Function that gives the time for a new entry */
    void *time_context;                          /* Passed to get_time_ms */
    bool skip_handshake_lines;                   /* Do not keep the SO and SI lines around every word */
    bool skip_word_lines;                        /* Do not keep the GBA> and ADP> lines */
    bool skip_link_traffic;                      /* Do not keep the data commands sent every frame (0x11, 0x24 to 0x28) and their lines */
} uart_log_t;

void uart_log_init(uart_log_t *log, uart_log_entry_t *entries, uint16_t capacity, uint32_t (*get_time_ms)(void *), void *time_context);
void uart_log_clear(uart_log_t *log); /* Empty the log */

/* Adding entries. These can be given log == NULL and then do nothing */
void uart_log_word_exchange(uart_log_t *log, uint32_t gba_word, uint32_t adapter_word, bool has_adapter_word, bool gba_clocked, const char *note);
void uart_log_line_level(uart_log_t *log, log_kind_t line, uint8_t level, const char *note);
void uart_log_command(uart_log_t *log, uint16_t id, uint8_t word_count, bool adapter_to_gba);
void uart_log_error(uart_log_t *log, uint32_t code, const char *message);
void uart_log_message(uart_log_t *log, log_kind_t kind, const char *format, ...);

uint16_t uart_log_count(const uart_log_t *log); /* How many entries are held */

/* Get the line of text for a held entry, index 0 is the oldest */
void uart_log_entry_text(const uart_log_t *log, uint16_t index, char *text, size_t text_size);

/* For whoever prints the log. reader_position counts the entries already printed, returns false when there is nothing new */
bool uart_log_next_line(const uart_log_t *log, uint32_t *reader_position, char *text, size_t text_size);

#endif

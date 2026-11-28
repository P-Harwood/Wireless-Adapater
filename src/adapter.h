/** @brief The Wireless Adapter (AGB-015) as a state machine
 *
 *  It knows nothing about pins or interrupts, link_port.c passes it the words and the line levels.
 *  Where a real adapter would use its radio it calls the functions in its radio_t instead, which the station answers.
 *  It is a port of the Python model in vadapter/adapter.py and logs the same lines, so the two logs can be compared.
 *
 *  The hardware has to load the next word before the GBA clocks it, and only finds out the GBA's word afterwards.
 *  So one exchange is two calls:
 *      adapter_word_to_send(adapter, gba_clocks, &word)    The word to load next
 *      adapter_word_received(adapter, gba_clocked, word)   The word that arrived
 *  adapter_exchange_word() does both at once, it is used by console_commands.c and the host test.
 */
#ifndef ADAPTER_H
#define ADAPTER_H

#include <stdbool.h>
#include <stdint.h>
#include "adapter_protocol.h"
#include "radio.h"
#include "uart_log.h"

/** @brief The states the adapater can be in */
typedef enum {
    ADAPTER_ASLEEP,         /* After STOP_MODE, only used if sleep_after_stop_mode is set */
    ADAPTER_LOGGING_IN,     /* The NINTENDO exchange at 256 kHz */
    ADAPTER_TAKING_COMMANDS /* Command mode at 2 MHz */
} adapter_state_t;

/* What the next word means while the adapter is taking commands */
typedef enum {
    STEP_WAITING_FOR_COMMAND,  /* The GBA's next word is a command word */
    STEP_RECEIVING_WORDS,      /* Receiving the words that follow the command */
    STEP_SENDING_ACK,          /* Sending the ack while the GBA sends 0x80000000 */
    STEP_SENDING_RESPONSES,    /* Sending the response words */
    STEP_WAITING_TO_REPORT,    /* The board has the clock after a 0x25 or 0x27 and has nothing to report yet */
    STEP_SENDING_EVENT,        /* The board is clocking an event's words to the GBA */
    STEP_WAITING_FOR_EVENT_ACK /* The board clocks one more word for the GBA's ack of that event */
} command_step_t;

/* Which side of a connection the GBA is on */
typedef enum {
    ROLE_NONE,
    ROLE_HOST,
    ROLE_CLIENT
} adapter_role_t;

/* How a command ended */
typedef enum {
    COMMAND_OK,
    COMMAND_WRONG_STATE, /* The command is not allowed in the state the adapter is in */
    COMMAND_UNKNOWN      /* The adapter does not know the command */
} command_result_t;

/* An event waiting to be sent to the GBA */
typedef struct {
    uint16_t id;   /* The event id */
    bool has_word; /* Some events carry one extra word */
    uint32_t word; /* The extra word */
} adapter_event_t;

typedef struct adapter {
    radio_t *radio;                     /* Pointer to the radio API */
    uart_log_t *log;                    /* Pointer to uart log location */
    bool ignore_commands_before_login;  /* Should a command word be ignored during login */
    bool sleep_after_stop_mode;         /* Where STOP_MODE puts the model to sleep until next reset */
    adapter_state_t state;              /* Current state of the adapter */
    command_step_t step;                /* Current step of the command being taken */

    /** The login phrase: the NINTENDO exchange */

    uint8_t login_phrase_index;         /* Index of login phrase. NI NT EN DO */
    bool login_has_previous_word;       /* Has the game sent a login word yet? */
    uint16_t login_previous_low_half;   /** the low half of the GBA's last word, echoed back inverted */


    /** Data about the current handshake and lines */
    uint8_t sd_level;                   /* Last seen level on the SD line */
    uint8_t so_level;                   /* Last seen level of the SO line */
    uint8_t si_level;                   /* What the board should drive the SI to */
    uint8_t handshake_step;             /* How far through the handshake */
    bool handshake_reversed;            /* Is the MCU currently the master? */

    /** Storage for the command being executed and the response */
    uint8_t command_id;                     /* Latest command id the GBA has sent */
    uint8_t command_word_count;             /* how many words follow the command word */
    uint8_t words_received;                 /* How many words have been received so far */
    uint32_t words[MAX_PARAMETER_WORDS];    /* Array to store transmitted data words */
    uint32_t ack_word;                      /* The acknowledgement to send */

    uint32_t responses[MAX_RESPONSE_WORDS]; /* Response to the GBA demand */
    uint8_t response_count;                 /* How many bytes to send as a response */
    uint8_t responses_sent;                 /* How many answer words have been sent so far */
    bool hands_clock_to_adapter;            /* Does this application own the clock? */
    bool sleep_after_ack;                   /* Has the GBA ordered the MCU to sleep, SD pulse and new login required*/


    /** Details about an event (alert from the MCU) clocked out while the MCU is the master*/
    uint32_t event_words[2];                /* Event word (0x9966) + event id and an optional byte*/
    uint8_t event_word_count;               /* How many words the current event uses */
    uint8_t event_words_sent;               /* How many words transmitted so far */
    uint16_t event_id;                      /* The event being sent */
    uint32_t last_word_loaded;              /* Used for loggging only, remember the last word sent to premediate response */
    bool last_word_loaded_valid;            /* Whether there was a word to remember */

    /** Events waiting to be reported to the GBA */
    adapter_event_t events[8];              /* The queue of events */
    uint8_t events_first;                   /* Index of the oldest event in the queue */
    uint8_t events_count;                   /* How many events are waiting */

    uint32_t now_ms;                        /* Current time, set by adapter_set_time() */
    uint32_t wait_started_ms;               /* Time the current wait started, the wait timeout counts from here */

    /** Settings the GBA sends */
    uint32_t system_config_word;            /* The word sent with SYSTEM_CONFIG */
    uint16_t available_slots;               /* Upper half of the word (availSlotFlag in librfu) */
    uint8_t max_mframe;                     /* Second byte of the word (maxMFrame in librfu) */
    uint8_t wait_timeout_frames;            /* Lowest byte, the wait timeout in frames (mcTimer in librfu). FireRed sets 32 frames, 534 ms */
    uint32_t own_beacon[6];                 /* The words sent with GAME_CONFIG, the GBA's own beacon */

    /** The GBA's side of a connection */
    adapter_role_t role;                    /* Host, client or neither */
    uint16_t device_id;                     /* The ID the adapter has on the radio */
    bool host_open;                         /* True while the GBA hosts and clients can join */
    bool searching;                         /* True while the GBA searches for hosts */
    bool connected;                         /* True once the GBA has joined a host */
    client_t clients[MAX_CLIENTS];          /* The clients that have joined, when the GBA hosts */
    uint8_t client_count;                   /* How many clients have joined */
    int8_t client_number;                   /* The GBA's slot at the host, 0 at the station */
    uint16_t connect_target;                /* ID of the host the GBA is joining */
    uint8_t connect_polls;                  /* CP_POLLs counted during the join */

    /** Data going each way */
    uint8_t data_for_gba[MAX_HOST_SEND_BYTES];                     /* Data from the station, kept until the GBA reads it with 0x26 */
    uint8_t data_for_gba_size;                                     /* How many bytes of it there are */
    bool data_for_gba_is_new;                                      /* True until the data has been announced with a 0x28 event */
    uint8_t data_from_clients[MAX_CLIENTS][MAX_CLIENT_SEND_BYTES]; /* Data from each client, when the GBA hosts */
    uint8_t data_from_clients_size[MAX_CLIENTS];                   /* How many bytes there are from each client */
    uint8_t last_data_sent[MAX_HOST_SEND_BYTES];                   /* The last data the GBA sent. A send with no data words sends it again */
    uint8_t last_data_sent_size;                                   /* How many bytes of it there are */

    uint8_t device_ids_given;               /* How many device IDs have been handed out, they come from a fixed table */
} adapter_t;

void adapter_init(adapter_t *adapter, radio_t *radio, uart_log_t *log, bool ignore_commands_before_login); /* Set up the adapter */
void adapter_reset(adapter_t *adapter);                                                                    /* Back to the start of the login */
void adapter_set_time(adapter_t *adapter, uint32_t now_ms);                                                /* Tell the adapter the time */

void adapter_sd_line_changed(adapter_t *adapter, uint8_t level);    /* SD changed level, a rising edge resets the adapter */
uint8_t adapter_so_line_changed(adapter_t *adapter, uint8_t level); /* SO changed level, returns the level to drive SI to */
void adapter_so_line_is(adapter_t *adapter, uint8_t level);         /* Set the SO level without it counting as an edge */
void adapter_restart_handshake(adapter_t *adapter);                 /* Start the handshake again after a word was cut short */
void adapter_restart_login(adapter_t *adapter);                     /* Back to the first word of the NINTENDO exchange, without a reset pulse */
void adapter_abandon_command(adapter_t *adapter);                   /* The GBA gave up on its command, its next word is a command word */

/* One exchange. Get the word to send (false if there is nothing to send yet), then pass in the word that arrived */
bool adapter_word_to_send(adapter_t *adapter, bool gba_clocks, uint32_t *word);
void adapter_word_received(adapter_t *adapter, bool gba_clocked, uint32_t word);
bool adapter_exchange_word(adapter_t *adapter, bool gba_clocks, uint32_t gba_word, uint32_t *adapter_word); /* Both in one call */

bool adapter_holds_clock(const adapter_t *adapter); /* True from the ack of a 0x25 or 0x27 until the GBA acks the board's event */

void adapter_queue_event(adapter_t *adapter, uint16_t id, const uint32_t *word, uint8_t word_count); /* Add an event to report to the GBA */
void adapter_give_data_to_gba(adapter_t *adapter, const uint8_t *data, uint8_t size);                /* Data from the station for the GBA to read */

/* Data from a client, when the GBA hosts */
void adapter_data_from_client(adapter_t *adapter, uint8_t client_number, const uint8_t *data, uint8_t size);

#endif

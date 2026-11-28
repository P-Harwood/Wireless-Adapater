/** @brief The agb015 firmware, it makes an RA board pretend to be the GBA Wireless Adapter (AGB-015)
 *
 *  The board is chosen by which link_pins.h, status_led.h and agb015_config.h are compiled in (see boards/).
 *  The build mode is set in agb015_config.h.
 *
 *  The interrupts react to the link wires (link_port.c, spi1_slave.c) and to bytes from the UART (uart_console.c).
 *  The main loop below does everything slow. It keeps the time, clocks the board's own words, prints one log line
 *  each time round and reads the console commands.
 */
#include <string.h>
#include "hal_data.h"
#include "agb015_config.h"
#include "adapter.h"
#include "console_commands.h"
#include "link_pins.h"
#include "link_port.h"
#include "stack_check.h"
#include "station.h"
#include "status_led.h"
#include "trade_board.h"
#include "uart_console.h"

static uart_log_entry_t log_entries[AGB015_LOG_ENTRIES]; /* The slots the log keeps its entries in */
static uart_log_t uart_log;                              /* The log */
static adapter_t adapter;                                /* The wireless adapter the board pretends to be */
static station_t station;                                /* The pretend second player the adapter hears on the radio */

/** @brief Get the milliseconds since start up, counted from the cycle counter. It keeps counting correctly when the cycle counter wraps round
 *
 * @param unused Not used
 * @return Milliseconds since start up
 */
static uint32_t milliseconds_since_boot(void *unused) {
    (void)unused;
    static uint32_t last_cycles, whole_ms, leftover_cycles;
    uint32_t cycles = DWT->CYCCNT;
    uint32_t cycles_per_ms = SystemCoreClock / 1000u;

    leftover_cycles += cycles - last_cycles;     /* Add the cycles since the last call */
    last_cycles = cycles;
    whole_ms += leftover_cycles / cycles_per_ms; /* Count the whole milliseconds in them */
    leftover_cycles %= cycles_per_ms;            /* Keep what is left over for the next call */
    return whole_ms;
}

/** @brief Set up the adapter, the station, the console and the link port, then run the main loop */
void hal_entry(void) {
    stack_check_init();          /* Fill the free part of the stack with a pattern so its use can be measured */
    cycle_counter_init();        /* Start the cycle counter, the timing is taken from it */
    status_led_init();           /* Set up the LED pins that show the station's phase */
    status_led_heartbeat_init(); /* Set up the heartbeat LED, if the board has one */

    station_config_t config;
    station_default_config(&config);

    /* Set up the log */
    uart_log_init(&uart_log, log_entries, AGB015_LOG_ENTRIES, milliseconds_since_boot, NULL);
    uart_log.skip_handshake_lines = true; /* The handshake is known to work, so no SO and SI lines around every word */
    uart_log.skip_word_lines = !AGB015_LOG_WORDS;
    uart_log.skip_link_traffic = !AGB015_LOG_LINK_TRAFFIC;

    /* Set up the adapter with the station as its radio, then the console */
    adapter_init(&adapter, station_init(&station, &config), &uart_log, true);
#ifdef AGB015_MODE_BRIDGE
    uart_console_init(&adapter, milliseconds_since_boot, false);
    station_gift_begin(&station, "BRIDGE", 4); /* The Python checks search for the beacon, so this stands in for a real gift */
    station_gift_commit(&station);
#else
    uart_console_init(&adapter, milliseconds_since_boot, true); /* Live builds refuse the lines that drive the wires (D, O, X and T) */
#endif
    uart_console_print("agb015 ready");

    /* Set up the link port, a BRIDGE build does not use it */
#if defined(AGB015_MODE_LISTEN)
    link_port_init(&adapter, LINK_LISTEN_ONLY);
#elif defined(AGB015_MODE_LIVE)
    link_port_init(&adapter, LINK_LIVE);
#endif

#ifndef AGB015_MODE_BRIDGE
    uint32_t log_lines_printed = 0; /* How many log entries have been printed */
#endif
    int phase_shown = -1;               /* The station's phase when the status line was last printed */
    const char *trade_step_shown = "";  /* The trade's step as a word. Steps next to each other share a word, so no line is printed twice */
    uint32_t game_shown[6] = { 0 };     /* The GBA's beacon when the status line was last printed */
    uint32_t stack_used_shown = 0;      /* The stack use that was last logged */
    uint32_t heartbeat_ms = 0;          /* Time the heartbeat LED was last toggled */
    uint32_t led_refreshed_ms = 0;      /* Time the colour was last sent to the status LED */

    while (1) {
        adapter_set_time(&adapter, milliseconds_since_boot(NULL)); /* Tell the adapter the time */

#ifndef AGB015_MODE_BRIDGE
        link_port_service(); /* Recover from lost words, and clock the board's own words while the board has the clock */

        /* Print one line of the log */
        char line[200];
        if (uart_log_next_line(&uart_log, &log_lines_printed, line, sizeof line)) {
            uart_console_print(line);
        }
#endif

        /* Log the stack use each time it has grown by 512 bytes, it shows if the Main stack size is enough */
        if (stack_bytes_used() >= stack_used_shown + 512) {
            stack_used_shown = stack_bytes_used();
            uart_log_message(&uart_log, LOG_INFO, "stack: %u of %u bytes used", (unsigned)stack_used_shown, (unsigned)BSP_CFG_STACK_MAIN_BYTES);
        }

        /* Check if anything the status line shows has changed */
        station_phase_t phase = station_phase(&station);
        const char *trade_step = station.session == SESSION_TRADE ? trade_board_step_name(&station) : "-";
        bool game_changed = memcmp(game_shown, adapter.own_beacon, sizeof game_shown) != 0; /* A reset pulse clears it, GAME_CONFIG fills it */

        /* Toggle the heartbeat LED every 500 ms */
        if (adapter.now_ms - heartbeat_ms >= 500) {
            heartbeat_ms = adapter.now_ms;
            status_led_heartbeat();
        }

        /* Show the phase on the status LED. The colour is sent again every 2 s, so a dark LED means it lost its supply and not its data */
        bool state_changed = (int)phase != phase_shown || strcmp(trade_step, trade_step_shown) != 0 || game_changed;
        if (state_changed || adapter.now_ms - led_refreshed_ms >= 2000) {
            led_refreshed_ms = adapter.now_ms;
            status_led_show(phase);
        }

        /* Print the status line when something changed, this is how the PC companion finds out */
        if (state_changed) {
            phase_shown = (int)phase;
            trade_step_shown = trade_step;
            memcpy(game_shown, adapter.own_beacon, sizeof game_shown);
            char status[CONSOLE_STATUS_LINE_SIZE];
            console_status_line(&adapter, status, sizeof status);
            uart_console_print(status);
        }

        /* A trade brought in the GBA's Pokemon. Print it for the PC companion, which keeps it */
        if (station.trade.their_pokemon_ready) {
            station.trade.their_pokemon_ready = false;
            char pokemon[CONSOLE_POKEMON_LINE_SIZE];
            console_pokemon_line(&station, pokemon, sizeof pokemon);
            uart_console_print(pokemon);
        }

        uart_console_read_commands(); /* Handle a line from the console if a whole one has arrived */
    }
}

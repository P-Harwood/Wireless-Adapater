/** @brief The text lines the console understands, one command a line
 *
 *  Driving the adapter by hand. Used by the test tools fakegba.py and serial_check.py, over the console in the
 *  BRIDGE build and over a pipe in the host test:
 *      D <0|1>         Set the SD level
 *      O <0|1>         Set the SO level, the reply is the SI level
 *      X M|S <hex>     Exchange one word. M means the GBA clocks, S means the board clocks
 *      I               Read the SI level
 *      T <ms>          Move a virtual clock on
 *      E host_data <hex> | push <id> [word] | disconnect [lost]    Inject data or events
 *      S               Print the status line
 *      L text          Print the log
 *      R               Clear the log
 *      Q               Quit
 *
 *  The PC companion loads the station's gift with the G lines (gift_t in station.h), 64 bytes a line:
 *      G begin <name> <ram script bytes>   Start an upload
 *      G card <offset> <hex>               Bytes of the Wonder Card
 *      G script <offset> <hex>             Bytes of the RAM script
 *      G commit        Arm it ("OK armed"), or keep it for the next session if one is running ("OK next")
 *      G drop          Forget the gift
 *      G keep 0|1      Stay armed after a delivery. With 0 it is one card per upload
 *
 *  The offer for the Union Room's Trading Board is loaded the same way (offer_t in station.h):
 *      P begin <name> <species> <level> <wanted type>   Start an upload
 *      P mon <offset> <hex>                             Bytes of the 100 byte struct Pokemon
 *      P trainer <name> <id> <secret id> <0|1>          Who the station is in the Union Room (STATION, 04660, male by default)
 *      P commit        Put it on the board ("OK armed"), or keep it for the next session ("OK next")
 *      P drop          Take it off the board
 *      P keep 0|1      Stay on the board after a trade. With 0 it is one trade per upload
 *
 *  The main loop also prints the status line by itself whenever the station's phase, the trade's step or the GBA's
 *  game changes (the game comes from GAME_CONFIG and is cleared by a reset pulse). When a trade brings in the GBA's
 *  Pokemon the main loop prints "M <200 hex digits>".
 *
 *  In the live builds the interrupts own the wires, so D, O, X and T are refused.
 */
#ifndef CONSOLE_COMMANDS_H
#define CONSOLE_COMMANDS_H

#include "adapter.h"
#include "station.h"

#define CONSOLE_STATUS_LINE_SIZE  320                    /* Room for the status line */
#define CONSOLE_POKEMON_LINE_SIZE (3 + 2 * POKEMON_SIZE) /* Room for "M ", 200 hex digits and the terminator */

typedef void (*console_print_fn)(void *print_context, const char *line); /* Function that prints one line of a reply */

typedef struct {
    adapter_t *adapter;                                    /* The adapter the commands act on */
    bool virtual_clock;                                    /* Set by the first T line. From then on time only moves when told to */
    uint32_t (*get_wall_time_ms)(void *wall_time_context); /* Function that gives the real time */
    void *wall_time_context;                               /* Passed to get_wall_time_ms */
    bool quit;                                             /* Set by the Q line */
    bool read_only;                                        /* Set in the live builds, where the lines that drive the wires are refused */
} console_t;

void console_init(console_t *console, adapter_t *adapter, uint32_t (*get_wall_time_ms)(void *), void *wall_time_context);

/* Carry out one line and print its reply with the print function */
void console_handle_line(console_t *console, const char *line, console_print_fn print, void *print_context);

void console_status_line(const adapter_t *adapter, char *text, size_t text_size);  /* Build the status line, the reply to S */
void console_pokemon_line(const station_t *station, char *text, size_t text_size); /* Build "M <hex>", the Pokemon a trade brought in */

#endif

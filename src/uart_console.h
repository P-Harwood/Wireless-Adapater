/** @brief The console. Prints the lines of the log and reads the console command lines (console_commands.h)
 *
 *  uart_console.c puts the console on a UART at 115200 baud.
 *  usb_console/usb_console.c has the same three functions for the USB-C port and is built instead of uart_console.c.
 *
 *  FSP configurator, for the UART:
 *      UART (r_sci_uart) stack named g_uart, callback uart_cb
 *      The board's E2STUDIO_SETUP.md says which SCI channel it is
 */
#ifndef UART_CONSOLE_H
#define UART_CONSOLE_H

#include <stdbool.h>
#include <stdint.h>
#include "adapter.h"

void uart_console_init(adapter_t *adapter, uint32_t (*get_time_ms)(void *), bool read_only); /* Open the console and set up its commands */
void uart_console_print(const char *line);                                                   /* Send one line, waits until it has gone out */
void uart_console_read_commands(void);                                                       /* Handles at most one complete line per call */

#endif

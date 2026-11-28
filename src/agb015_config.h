/** @brief Build options for the Seeed XIAO RA4M1
 *
 *  The build mode is a Defined symbol, set under Project Properties > C/C++ Build > Settings > Compiler > Preprocessor.
 *  It is one of:
 *      AGB015_MODE_LIVE    Normal build, the board acts as the wireless adapter
 *      AGB015_MODE_LISTEN  SPI1 only receives and SI is never driven, the log shows what FireRed sends
 *      AGB015_MODE_BRIDGE  The link port is not used, the adapter is driven over the console by serial_check.py
 *  BRIDGE is built if none of them is set.
 */
#ifndef AGB015_CONFIG_H
#define AGB015_CONFIG_H

#if !defined(AGB015_MODE_BRIDGE) && !defined(AGB015_MODE_LISTEN) && !defined(AGB015_MODE_LIVE)
#define AGB015_MODE_BRIDGE /* No build mode was set so build BRIDGE */
#endif

#define AGB015_LOG_ENTRIES             64  /* How many entries the log holds (uart_log.h). 120 bytes each, so 7.5 KB of the 32 KB of RAM */
#define AGB015_CLOCK_HANDOVER_DELAY_US 50  /* Time the GBA gets to switch to being the slave after it hands the clock to the board */
#define AGB015_BITBANG_HALF_PERIOD_US  1   /* Half a clock period when the board clocks. 1 us plus the loop's own time is about 300 kHz at 48 MHz */
#define AGB015_SD_DEBOUNCE_MS          50  /* An SD edge sooner than this after a reset is chatter and not a new reset */
#define AGB015_LOGIN_IDLE_US           20  /* After a lost login word, SC staying high for this long means the GBA is between words */
#define AGB015_COMMAND_RETRY_MS        100 /* No word for this long means librfu gave up on the command at 80 ms. It sends it again at 130 ms */
#define AGB015_LOG_WORDS               0   /* Set to 1 to log a GBA> or ADP> line for every word, the log gets very busy */
#define AGB015_LOG_LINK_TRAFFIC        0   /* Set to 1 to log the data commands of every frame as well, this floods the log */

#endif

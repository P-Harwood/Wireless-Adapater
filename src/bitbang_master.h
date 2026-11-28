/** @brief Clocks words to the GBA on GPIO pins while the board has the clock
 *
 *  After the GBA sends 0x25 or 0x27 the board is the one driving SC. SPI1 stays a slave, so the board's
 *  words are bit banged instead. The words are the event word (e.g. 0x99660028), an optional data word,
 *  then one more word in which the GBA sends its acknowledgement.
 *
 *  SC idles high, data changes on the falling edge and both sides read on the rising edge.
 */
#ifndef BITBANG_MASTER_H
#define BITBANG_MASTER_H

#include <stdint.h>

void take_clock_pins(void);             /* SC becomes a GPIO output driven high, SO becomes a plain input */
void give_back_clock_pins(void);        /* SC and SO are given back to SPI1 */
uint32_t clock_out_word(uint32_t word); /* Clock out one 32 bit word, MSB first. Returns the word the GBA sent */

#endif

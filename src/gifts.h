/** @brief The two Mystery Gift client scripts, and the Gen 3 text encoding
 *
 *  The server sends the client scripts for FireRed's Mystery Gift client to run. The first makes it send its game data,
 *  the second makes it save the card and the RAM script. They are the same for every gift.
 *  The card and the RAM script themselves come from the PC companion (gift_t in station.h).
 */
#ifndef GIFTS_H
#define GIFTS_H

#include <stdint.h>

#define WONDER_CARD_SIZE 332 /* Size of struct WonderCard */

extern const uint8_t client_script_send_game_data[32]; /* Makes the GBA send its game data, then wait for the next script and run it */
extern const uint8_t client_script_save_card[48];      /* Makes the GBA save the card and the RAM script */

/* ASCII to the Gen 3 character set. The text is ended with 0xFF and padded with zeros up to length */
void gen3_text(uint8_t *destination, uint8_t length, const char *ascii);

/* The Gen 3 character set back to ASCII, read up to the 0xFF. destination has to hold length + 1 characters */
void gen3_to_ascii(char *destination, const uint8_t *gen3, uint8_t length);

#endif

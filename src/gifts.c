#include <string.h>
#include "gifts.h"

/** @brief Turn ASCII text into the Gen 3 character set. The text is ended with 0xFF and padded with zeros up to length
 *
 * @param destination Where the Gen 3 text goes
 * @param length Size of destination
 * @param ascii The text to convert
 */
void gen3_text(uint8_t *destination, uint8_t length, const char *ascii) {
    uint8_t i = 0;
    for (; ascii[i] && i < length; i++) {
        char c = ascii[i];
        if (c >= 'A' && c <= 'Z') {
            destination[i] = (uint8_t)(0xBB + c - 'A'); /* Capital letters start at 0xBB */
        } else if (c >= 'a' && c <= 'z') {
            destination[i] = (uint8_t)(0xD5 + c - 'a'); /* Small letters start at 0xD5 */
        } else if (c >= '0' && c <= '9') {
            destination[i] = (uint8_t)(0xA1 + c - '0'); /* Digits start at 0xA1 */
        } else if (c == ' ') {
            destination[i] = 0x00;
        } else if (c == '.') {
            destination[i] = 0xAD;
        } else if (c == '-') {
            destination[i] = 0xAE;
        } else if (c == '!') {
            destination[i] = 0xAB;
        } else if (c == ',') {
            destination[i] = 0xB8;
        } else {
            destination[i] = 0xAC; /* Anything else becomes '?' */
        }
    }
    if (i < length) {
        destination[i++] = 0xFF; /* End of the text */
    }
    for (; i < length; i++) {
        destination[i] = 0x00; /* Pad the rest with zeros */
    }
}

/** @brief Turn Gen 3 text back into ASCII, for example the player's name in the GBA's own beacon
 *
 * @param destination Where the ASCII text goes, it has to hold length + 1 characters
 * @param gen3 The Gen 3 text, read up to its 0xFF
 * @param length Most characters to read
 */
void gen3_to_ascii(char *destination, const uint8_t *gen3, uint8_t length) {
    uint8_t i = 0;
    for (; i < length && gen3[i] != 0xFF; i++) {
        uint8_t c = gen3[i];
        if (c >= 0xBB && c <= 0xD4) {
            destination[i] = (char)('A' + c - 0xBB);
        } else if (c >= 0xD5 && c <= 0xEE) {
            destination[i] = (char)('a' + c - 0xD5);
        } else if (c >= 0xA1 && c <= 0xAA) {
            destination[i] = (char)('0' + c - 0xA1);
        } else if (c == 0x00) {
            destination[i] = '_'; /* A space, printed as _ so the name stays one word on the status line */
        } else {
            destination[i] = '?'; /* Anything unusual becomes '?' */
        }
    }
    destination[i] = 0; /* End the string */
}

/* The client scripts. Each row is one command for FireRed's Mystery Gift client and its parameter, both 32 bit little endian.
 * The command names are FireRed's own (mystery_gift_scripts.c) */
const uint8_t client_script_send_game_data[32] = {
    8, 0, 0, 0, 0, 0, 0, 0,  /* CLI_LOAD_GAME_DATA */
    3, 0, 0, 0, 0, 0, 0, 0,  /* CLI_SEND_LOADED */
    2, 0, 0, 0, 16, 0, 0, 0, /* CLI_RECV MG_LINKID_CLIENT_SCRIPT, wait for the next script */
    4, 0, 0, 0, 0, 0, 0, 0   /* CLI_COPY_RECV, run it */
};

const uint8_t client_script_save_card[48] = {
    2, 0, 0, 0, 22, 0, 0, 0, /* CLI_RECV MG_LINKID_CARD */
    10, 0, 0, 0, 0, 0, 0, 0, /* CLI_SAVE_CARD */
    2, 0, 0, 0, 25, 0, 0, 0, /* CLI_RECV MG_LINKID_RAM_SCRIPT */
    17, 0, 0, 0, 0, 0, 0, 0, /* CLI_SAVE_RAM_SCRIPT */
    20, 0, 0, 0, 0, 0, 0, 0, /* CLI_SEND_READY_END */
    1, 0, 0, 0, 2, 0, 0, 0   /* CLI_RETURN CLI_MSG_CARD_RECEIVED, FireRed shows that the card was received */
};

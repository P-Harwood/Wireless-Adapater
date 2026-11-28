#include <stdbool.h>
#include "agb015_config.h"
#include "bitbang_master.h"
#include "link_pins.h"

static bool clock_pins_taken; /* True while SC and SO are GPIO pins instead of SPI1 pins */

/** @brief Take SC and SO away from SPI1 so the board can drive the clock */
void take_clock_pins(void) {
    if (clock_pins_taken) {
        return; /* Already taken */
    }
    sc_as_gpio_high(); /* SC is now an output, idling high */
    so_as_input();     /* SO is read as a plain input */
    clock_pins_taken = true;
}

/** @brief go back to input mode */
void give_back_clock_pins(void) {
    if (!clock_pins_taken) {
        return; /* Nothing to give back */
    }
    sc_as_spi_clock(); /* SC is SPI1's clock input again */
    so_as_spi_input(); /* SO is SPI1's data input again */
    clock_pins_taken = false;
}

/** @brief Clock one 32 bit word out to the GBA, most significant bit first
 *
 * @param word The word to send
 * @return The word the GBA sent on SO during the same 32 clocks
 */
uint32_t clock_out_word(uint32_t word) {
    uint32_t gba_word = 0;

    for (int bit = 31; bit >= 0; bit--) {
        si_set_level((word >> bit) & 1u); /* Put the next bit on SI, it goes out with the falling edge */
        sc_set_level(false);              /* Falling edge */
        delay_us(AGB015_BITBANG_HALF_PERIOD_US);
        sc_set_level(true);               /* Rising edge, both sides read their bit here */
        gba_word = (gba_word << 1) | (so_is_high() ? 1u : 0u); /* Shift in the GBA's bit from SO */
        delay_us(AGB015_BITBANG_HALF_PERIOD_US);
    }

    return gba_word;
}

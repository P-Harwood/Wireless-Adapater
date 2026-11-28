/** @brief The LEDs of the Seeed XIAO RA4M1. The RGB LED shows the station's phase, the yellow user LED is the heartbeat
 *
 *      Red    Unarmed, no gift or offer is loaded
 *      Green  Armed, waiting for a GBA
 *      Blue   A GBA is being served
 *
 *  The RGB LED is a WS2812 type with one data line, P112. It is sent 24 bits of colour, the green byte first,
 *  then red, then blue. Each bit is a high pulse of 0.4 us for a 0 or 0.8 us for a 1, in a period of 1.25 us.
 *  The LED's supply goes through a load switch which P500 turns on.
 *
 *  The yellow user LED is on P011 and is lit when the pin is low. The main loop toggles it twice a second.
 *
 *  The pins are made outputs here, the same way link_pins.h sets up the link pins, so the Pins tab of the
 *  FSP configurator needs nothing for them.
 */
#ifndef STATUS_LED_H
#define STATUS_LED_H

#include "link_pins.h"
#include "station.h"

#define RGB_DATA_PIN         12 /* P112, the data line of the RGB LED */
#define RGB_POWER_PIN        0  /* P500, turns on the load switch for the RGB LED's supply */
#define RGB_BRIGHTNESS       32 /* Brightness of the lit colour, out of 255 */
#define RGB_PERIOD_CYCLES    58 /* Length of one bit in CPU cycles. 1.2 us at 48 MHz, the loop adds its own cycles */
#define RGB_ZERO_HIGH_CYCLES 17 /* 0.35 us, a 0 bit is high for about 0.4 us */
#define RGB_ONE_HIGH_CYCLES  36 /* 0.75 us, a 1 bit is high for about 0.8 us */
#define USER_LED_PIN         11 /* P011, the yellow user LED. Lit when the pin is low */

/** @brief Send one bit to the RGB LED. The data line stays high for longer for a 1 than for a 0 */
static inline void rgb_send_bit(bool one) {
    uint32_t start = DWT->CYCCNT;                                            /* Cycle count at the start of the bit */
    uint32_t high_cycles = one ? RGB_ONE_HIGH_CYCLES : RGB_ZERO_HIGH_CYCLES; /* How long the data line stays high */
    port_pin_high(R_PORT1, RGB_DATA_PIN);
    while ((DWT->CYCCNT - start) < high_cycles) {
    }
    port_pin_low(R_PORT1, RGB_DATA_PIN); /* Low for the rest of the bit */
    while ((DWT->CYCCNT - start) < RGB_PERIOD_CYCLES) {
    }
}

/** @brief Send one colour to the RGB LED. The interrupts are off while the bits go out, a stretched bit would look like the end of the frame */
static inline void rgb_show(uint8_t red, uint8_t green, uint8_t blue) {
    uint32_t frame = ((uint32_t)green << 16) | ((uint32_t)red << 8) | blue; /* The green byte goes first, then red, then blue */
    __disable_irq();
    for (int bit = 23; bit >= 0; bit--) {
        rgb_send_bit((frame >> bit) & 1u); /* Most significant bit first */
    }
    __enable_irq();
    delay_us(300); /* Holding the data line low for this long latches the colour, on every version of the WS2812 */
}

/** @brief Make the two RGB LED pins outputs, turn on the LED's supply then wait for it to settle */
static inline void status_led_init(void) {
    pin_functions_unlock();
    PIN_FUNCTION(1, RGB_DATA_PIN) = PFS_OUTPUT;                    /* Data line, an output driven low */
    PIN_FUNCTION(5, RGB_POWER_PIN) = PFS_OUTPUT | PFS_OUTPUT_HIGH; /* Driven high, this turns the supply on */
    pin_functions_lock();
    delay_us(2000); /* Give the supply 2 ms to settle */
}

/** @brief Make the yellow user LED's pin an output with the LED off */
static inline void status_led_heartbeat_init(void) {
    pin_functions_unlock();
    PIN_FUNCTION(0, USER_LED_PIN) = PFS_OUTPUT | PFS_OUTPUT_HIGH; /* Driven high, which is off */
    pin_functions_lock();
}

/** @brief Toggle the yellow user LED. A steady blink shows the main loop is still running */
static inline void status_led_heartbeat(void) {
    static bool lit; /* Is the LED lit at the moment */
    lit = !lit;
    if (lit) {
        port_pin_low(R_PORT0, USER_LED_PIN); /* Low turns the LED on */
    } else {
        port_pin_high(R_PORT0, USER_LED_PIN); /* High turns it off */
    }
}

/** @brief Light the RGB LED in the colour for the station's phase */
static inline void status_led_show(station_phase_t phase) {
    if (phase == STATION_UNARMED) {
        rgb_show(RGB_BRIGHTNESS, 0, 0); /* Red, nothing is loaded */
    } else if (phase == STATION_ARMED) {
        rgb_show(0, RGB_BRIGHTNESS, 0); /* Green, armed */
    } else {
        rgb_show(0, 0, RGB_BRIGHTNESS); /* Blue, a GBA is being served */
    }
}

#endif

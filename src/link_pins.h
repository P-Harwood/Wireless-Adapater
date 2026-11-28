/** @brief The GBA link pins on the Seeed XIAO RA4M1's header
 *
 *  The pins are written straight to the port registers, so the functions are fast enough to use in the interrupts.
 *
 *  Pin  Port  Wire  Used for
 *  D9   P110  SI    Data to the GBA. SPI1 MISOB, or a GPIO output for the handshake levels
 *  D10  P109  SO    Data from the GBA. SPI1 MOSIB, or a plain input while the board has the clock
 *  D8   P111  SC    The clock. SPI1 RSPCKB while the GBA has the clock, a GPIO output while the board has it
 *  D1   P000  SO    IRQ6. Bridged to SO with a wire on the protoboard, for the interrupt on SO edges and to read SO's level
 *  D2   P001  SD    IRQ7. The GBA's reset line
 *
 *  SPI1 runs 3 wire so there is no slave select. The SSL functions below do nothing, SPE alone starts and stops SPI1.
 *  SPI1's SSLB0 pin would be P108, the SWDIO pad on the back of the board, so 3 wire also leaves the debug pads free.
 */
#ifndef LINK_PINS_H
#define LINK_PINS_H

#include <stdbool.h>
#include <stdint.h>
#include "hal_data.h"

#define BOARD_NAME        "XIAO RA4M1" /* Name of the board, printed in the log at start up */
#define LINK_SSL_LOOPBACK 0            /* SPI1 runs 3 wire. There is no SSL input so there is nothing to loop back */

#define PIN_FUNCTION(port, pin) (R_PFS->PORT[port].PIN[pin].PmnPFS) /* The function register of a pin */
#define PFS_OUTPUT_HIGH         (1u << 0)                           /* PODR, the output level is high */
#define PFS_OUTPUT              (1u << 2)                           /* PDR, the pin is an output */
#define PFS_PULL_UP             (1u << 4)                           /* PCR, the pull up is on */
#define PFS_PERIPHERAL          (1u << 16)                          /* PMR, the pin is given to a peripheral */
#define PFS_FUNCTION_SPI        (6u << 24)                          /* PSEL, the number FSP writes for SPI pins */

#define SI_PIN     10 /* P110 */
#define SO_PIN     9  /* P109 */
#define SC_PIN     11 /* P111 */
#define SO_IRQ_PIN 0  /* P000, bridged to SO */
#define SD_PIN     1  /* P001 */

/** @brief Unlock the pin function registers so they can be written, they are write protected */
static inline void pin_functions_unlock(void) {
    R_PMISC->PWPR = 0x00; /* Clear B0WI, PFSWE can then be changed */
    R_PMISC->PWPR = 0x40; /* Set PFSWE, the pin function registers can now be written */
}

/** @brief Lock the pin function registers again */
static inline void pin_functions_lock(void) {
    R_PMISC->PWPR = 0x00; /* Clear PFSWE */
    R_PMISC->PWPR = 0x80; /* Set B0WI */
}

/** @brief Drive an output pin high. Bits 0-15 of the port's set and reset register set a pin high */
static inline void port_pin_high(R_PORT0_Type *port, uint32_t pin) {
    port->PCNTR3 = 1u << pin;
}

/** @brief Drive an output pin low. Bits 16-31 of the port's set and reset register set a pin low */
static inline void port_pin_low(R_PORT0_Type *port, uint32_t pin) {
    port->PCNTR3 = (1u << pin) << 16;
}

/** @brief Read the level of a pin from PCNTR2 */
static inline bool port_pin_is_high(R_PORT0_Type *port, uint32_t pin) {
    return (port->PCNTR2 & (1u << pin)) != 0;
}

/** @brief Make SI (P110) a GPIO output driven high or low, used for the handshake levels */
static inline void si_as_gpio(bool high) {
    pin_functions_unlock();
    PIN_FUNCTION(1, SI_PIN) = PFS_OUTPUT | (high ? PFS_OUTPUT_HIGH : 0u);
    pin_functions_lock();
}

/** @brief Give SI (P110) to SPI1 as MISOB. It shifts out the loaded word and idles low, which the GBA reads as ready */
static inline void si_as_spi_output(void) {
    pin_functions_unlock();
    PIN_FUNCTION(1, SI_PIN) = PFS_PERIPHERAL | PFS_FUNCTION_SPI;
    pin_functions_lock();
}

/** @brief Make SI (P110) a plain input. A listen only build never drives SI */
static inline void si_as_input(void) {
    pin_functions_unlock();
    PIN_FUNCTION(1, SI_PIN) = 0u;
    pin_functions_lock();
}

/** @brief Drive SI (P110) high or low, only while SI is a GPIO output */
static inline void si_set_level(bool high) {
    if (high) {
        port_pin_high(R_PORT1, SI_PIN);
    } else {
        port_pin_low(R_PORT1, SI_PIN);
    }
}

/** @brief Give SC (P111) to SPI1 as its clock input RSPCKB with the pull up on, the GBA drives the clock */
static inline void sc_as_spi_clock(void) {
    pin_functions_unlock();
    PIN_FUNCTION(1, SC_PIN) = PFS_PERIPHERAL | PFS_FUNCTION_SPI | PFS_PULL_UP;
    pin_functions_lock();
}

/** @brief Make SC (P111) a GPIO output driven high, for when the board drives the clock */
static inline void sc_as_gpio_high(void) {
    pin_functions_unlock();
    PIN_FUNCTION(1, SC_PIN) = PFS_OUTPUT | PFS_OUTPUT_HIGH;
    pin_functions_lock();
}

/** @brief Drive SC (P111) high or low, only while SC is a GPIO output */
static inline void sc_set_level(bool high) {
    if (high) {
        port_pin_high(R_PORT1, SC_PIN);
    } else {
        port_pin_low(R_PORT1, SC_PIN);
    }
}

/** @brief Give SO (P109) to SPI1 as its data input MOSIB with the pull up on */
static inline void so_as_spi_input(void) {
    pin_functions_unlock();
    PIN_FUNCTION(1, SO_PIN) = PFS_PERIPHERAL | PFS_FUNCTION_SPI | PFS_PULL_UP;
    pin_functions_lock();
}

/** @brief Make SO (P109) a plain input with the pull up on, for when the board drives the clock */
static inline void so_as_input(void) {
    pin_functions_unlock();
    PIN_FUNCTION(1, SO_PIN) = PFS_PULL_UP;
    pin_functions_lock();
}

/** @brief Read the level of SO. It is read on P000, which is bridged to SO */
static inline bool so_is_high(void) {
    return port_pin_is_high(R_PORT0, SO_IRQ_PIN);
}

/** @brief Read the level of SD (P001) */
static inline bool sd_is_high(void) {
    return port_pin_is_high(R_PORT0, SD_PIN);
}

/** @brief Read the level of SC (P111) */
static inline bool sc_is_high(void) {
    return port_pin_is_high(R_PORT1, SC_PIN);
}

/** @brief Does nothing on this board. SPI1 runs 3 wire with no slave select, so it listens whenever SPE is set */
static inline void ssl_select(bool selected) {
    (void)selected;
}

/** @brief Always returns true on this board, there is no SSL input to read */
static inline bool ssl_is_high(void) {
    return true;
}

/** @brief Start the cycle counter of the Cortex-M4, it is used for microsecond timing */
static inline void cycle_counter_init(void) {
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk; /* Turn on the trace block the cycle counter belongs to */
    DWT->CYCCNT = 0;                                /* Count from 0 */
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;            /* Start the cycle counter */
}

/** @brief Wait for a number of microseconds, timed with the cycle counter */
static inline void delay_us(uint32_t microseconds) {
    uint32_t start = DWT->CYCCNT;                                  /* Cycle count now */
    uint32_t cycles = microseconds * (SystemCoreClock / 1000000u); /* How many cycles to wait for */
    while ((DWT->CYCCNT - start) < cycles) {
    }
}

#endif

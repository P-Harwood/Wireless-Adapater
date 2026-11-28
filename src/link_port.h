/** @brief The GBA link port. Turns the link wires and their interrupts into calls on the adapter
 *
 *  sd_cb()                     SD interrupt, both edges. The rising edge resets the adapter and loads the first login word,
 *                              the falling edge starts listening for it
 *  spi1_slave_word_received()  A word has come in from the GBA on SPI1. Passes it to the adapter then starts the handshake on SI
 *  so_cb()                     SO interrupt, both edges. Runs the handshake between command words and swaps who has the clock
 *  link_port_service()         Called from the main loop. Clocks the board's own words while the board has the clock
 *
 *  sd_cb and so_cb are the callback names set in the FSP configurator.
 */
#ifndef LINK_PORT_H
#define LINK_PORT_H

#include "adapter.h"
#include "hal_data.h"

typedef enum {
    LINK_LIVE,       /* Normal build, the board acts as the wireless adapter */
    LINK_LISTEN_ONLY /* SPI1 only receives, SI is never driven */
} link_mode_t;

void link_port_init(adapter_t *adapter_model, link_mode_t mode); /* Set up SPI1, the SO and SD interrupts and the link pins */
void link_port_service(void);                                    /* Call this from the main loop */

void so_cb(external_irq_callback_args_t *args); /* SO interrupt callback */
void sd_cb(external_irq_callback_args_t *args); /* SD interrupt callback */

#endif

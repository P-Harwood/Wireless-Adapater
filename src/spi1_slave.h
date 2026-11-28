/** @brief SPI1 set up as a slave for the GBA link, written straight to its registers
 *
 *  32 bit words, most significant bit first. The clock idles high and data is read on the rising edge.
 *
 *  FSP's r_spi stack is not used. Its driver only reports a word once the master releases slave select
 *  and the GBA has no slave select, so the word is taken in the receive interrupt instead.
 *  SPI1 is stopped after every word and started again when the next word is loaded.
 *
 *  FSP configurator:
 *      SPI1 pins enabled (group B)
 *      Interrupts tab -> New User Event:
 *          SPI1 RXI (Receive buffer full) -> spi1_rxi_isr
 *          SPI1 ERI (Error)               -> spi1_eri_isr
 */
#ifndef SPI1_SLAVE_H
#define SPI1_SLAVE_H

#include <stdint.h>
#include "link_pins.h"

#define SPI_INTERRUPT_PRIORITY 1  /* Same priority as the SO and SD interrupts so the link interrupts cannot interrupt each other */
#define SPB_32_BIT_FRAMES      3u /* Value of SPCMD.SPB for 32 bit frames */

#if LINK_SSL_LOOPBACK
#define SPI_WIRING_BITS 0u /* 4 wire, SPI1 listens while its SSL input is low */
#else
#define SPI_WIRING_BITS R_SPI0_SPCR_SPMS_Msk /* 3 wire, there is no SSL input so SPI1 listens whenever SPE is set */
#endif

void spi1_slave_open(void);               /* Set up SPI1 with its interrupts on, SPI1 is left stopped */
void spi1_slave_load_word(uint32_t word); /* Start SPI1 with this word ready to be clocked out */
void spi1_slave_stop(void);               /* Stop SPI1, a word that is half way through is dropped */

/* Called from the SPI1 interrupts with SPI1 already stopped, both functions are in link_port.c */
void spi1_slave_word_received(uint32_t word);
void spi1_slave_error(uint8_t status_register);

/* The SPI1 interrupts, the names are the ones given in the FSP configurator */
void spi1_rxi_isr(void);
void spi1_eri_isr(void);

#endif

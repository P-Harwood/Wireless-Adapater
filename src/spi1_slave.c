/** @brief SPI1 as a slave for the GBA link, see spi1_slave.h
 *
 *  The registers are set to the same values FSP's R_SPI_Open() writes for a slave
 */
#include <stddef.h>
#include "hal_data.h"
#include "link_pins.h"
#include "spi1_slave.h"

/** @brief Set up SPI1 as a 32 bit slave with its receive and error interrupts on. SPI1 is left stopped */
void spi1_slave_open(void) {
    R_BSP_MODULE_START(FSP_IP_SPI, 1); /* Take SPI1 out of module stop */

    (void)R_SPI1->SPSR; /* The status register has to be read before it can be cleared */
    R_SPI1->SPSR = 0;   /* Clear the status flags */

    /* Slave with the receive and error interrupts enabled. SPE is left clear so SPI1 is stopped. MODFEN is not set, the same as FSP */
    R_SPI1->SPCR = (uint8_t)(R_SPI0_SPCR_SPEIE_Msk | R_SPI0_SPCR_SPRIE_Msk | SPI_WIRING_BITS);
    R_SPI1->SSLP = 0;  /* SSL0 is active low */
    R_SPI1->SPPCR = 0; /* No loopback */
    R_SPI1->SPCR2 = 0; /* No parity */

    /* Clock idles high (CPOL), data is read on the rising edge (CPHA), 32 bit frames */
    R_SPI1->SPCMD[0] = (uint16_t)(R_SPI0_SPCMD_CPHA_Msk | R_SPI0_SPCMD_CPOL_Msk | (SPB_32_BIT_FRAMES << R_SPI0_SPCMD_SPB_Pos));
    R_SPI1->SPDCR = (uint8_t)R_SPI0_SPDCR_SPLW_Msk; /* SPDR is read and written as one 32 bit word */

    /* Enable the receive and error interrupts */
    R_BSP_IrqCfgEnable(VECTOR_NUMBER_SPI1_RXI, SPI_INTERRUPT_PRIORITY, NULL);
    R_BSP_IrqCfgEnable(VECTOR_NUMBER_SPI1_ERI, SPI_INTERRUPT_PRIORITY, NULL);
}

/** @brief Start SPI1 with a word loaded, ready for the GBA to clock it out
 *
 * @param word The word to send to the GBA
 */
void spi1_slave_load_word(uint32_t word) {
    R_SPI1->SPCR_b.SPE = 1; /* Enable SPI1 */
    (void)R_SPI1->SPCR;     /* Read the register back so the enable has taken effect before SPDR is written */
    R_SPI1->SPDR = word;    /* Put the word to send into the data register */
}

/** @brief disable the SPI1 function enable bit **/
void spi1_slave_stop(void) {
    R_SPI1->SPCR_b.SPE = 0;// Disable the SPI function enable bit
}

/** @brief Handle the SPI1 word receieved interrupt */
void spi1_rxi_isr(void) {
    R_BSP_IrqStatusClear(R_FSP_CurrentIrqGet()); /* Clear the spi1 rxi interrupt */
    uint32_t word = R_SPI1->SPDR;   /* Get the received data out of the Data register*/
    R_SPI1->SPCR_b.SPE = 0;         /* Disable SPI and ignore future comms from GBA until reactivated */
    spi1_slave_word_received(word); /* Process the spi1 slave word */
}

/** @brief Handle the SPI1 error interrupt. Stops SPI1 then passes the error on to spi1_slave_error() */
void spi1_eri_isr(void) {
    uint8_t status_register = R_SPI1->SPSR;      /* Keep the status flags, they show which error it was */
    R_SPI1->SPCR_b.SPE = 0;                      /* Disable SPI */
    R_SPI1->SPSR = 0;                            /* Clear the error flags */
    R_BSP_IrqStatusClear(R_FSP_CurrentIrqGet()); /* Clear the interrupt last as FSP does, stopping SPI1 can raise it again */
    spi1_slave_error(status_register);           /* Report the error */
}

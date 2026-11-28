#include "hal_data.h"
#include "agb015_config.h"
#include "bitbang_master.h"
#include "link_pins.h"
#include "link_port.h"
#include "spi1_slave.h"

static adapter_t *adapter;                  /* The adapter this link port passes words to */
static link_mode_t link_mode;               /* Live or listen only */
static volatile bool word_loaded;           /* True while a word is loaded in SPI1. SO edges are data bits then, not handshake steps */
static volatile bool board_word_due;        /* True when the handshake has finished and the board should clock its next word */
static volatile bool board_just_took_clock; /* True when the board has only just taken the clock, the GBA needs a moment to become the slave */
static volatile bool login_word_lost;       /* True after an SPI error during the login, the main loop then starts the login again */
static volatile uint32_t last_word_ms;      /* Time SPI1 last finished a word or stopped on an error */
static uint32_t last_reset_ms;              /* Time of the last reset pulse, used for the debounce */

/** @brief Function to enable or disable the SO IRQ */
static void so_interrupt(bool enabled) {
    if (link_mode != LINK_LIVE) {
        return; /* Return if this is a listener build */
    }
    if (enabled) { /* If the function is called to enable the SO then clear pending and enable */
        R_BSP_IrqClearPending(g_irq_so_ctrl.irq); /* wipe potential previous interrupts*/
        R_ICU_ExternalIrqEnable(&g_irq_so_ctrl);  /*enable the interrupt */
    } else {
        R_ICU_ExternalIrqDisable(&g_irq_so_ctrl); /* Disable the interrupt */
    }
}

/** @brief Get a name for an SPI error to print in the log
 *
 * @param status_register Value of SPSR when the error happened
 * @return "underrun", "mode fault", "overrun" or "other"
 */
static const char *spi_error_name(uint8_t status_register) {
    if (status_register & R_SPI0_SPSR_MODF_Msk) {
        return (status_register & R_SPI0_SPSR_UDRF_Msk) ? "underrun" : "mode fault"; /* MODF with UDRF is an underrun, MODF alone is a mode fault */
    }
    if (status_register & R_SPI0_SPSR_OVRF_Msk) {
        return "overrun";
    }
    return "other";
}

/** @brief function which will prepare the word to send for the next request */
static void load_next_word(void) {
    uint32_t word;
    adapter_word_to_send(adapter, true, &word); /* Decide which word to send next*/
    so_interrupt(false); /* Disable the SO interrupt*/
    word_loaded = true; /* Second protection, if SO triggers anyway then it checks word loaded to know to ignore the interrupt */
    spi1_slave_load_word(word); /* Load the word into the SPI register */
}

/** @brief check if the link mode is live and if it is then output the ready command */
static void select_loaded_word(void) {
    ssl_select(true); /* SPI goes into listen mode */
    if (link_mode == LINK_LIVE) {
        si_as_spi_output(); /* SI is given to SPI1, its output idles low which the GBA reads as ready */
    }
}

/** @brief Load the next word then start listening for it */
static void load_and_select_next_word(void) {
    load_next_word();
    select_loaded_word();
}

/** @brief Prepare for the login stage of the handshake*/
static void prepare_for_login(void) {
    ssl_select(false);  /* the SSL driver pin high, wired to SPI1's SSL input, so artificially triggers SPI1 to stop listening (SSL is configured to be active low) */
    word_loaded = false;    /*  No word in the spi1  */
    board_word_due = false; /* No word due */
    board_just_took_clock = false; /* Board has not just taken clock */
    login_word_lost = false; /* A reset starts the login from the beginning, so a lost word no longer matters */
    give_back_clock_pins(); /* Make the clock pins owned by gba again, so it can master */
    if (link_mode == LINK_LISTEN_ONLY) {
        si_as_input(); /* A listen only build never drives SI */
    }
    load_next_word(); /* Prempt the next word */
}

#if LINK_SSL_LOOPBACK
/** @brief Check the wire from the SSL driver pin to SPI1's SSL input. Drives the pin low then high and reads the input back each time
 *
 * @return false if the SSL input does not follow the driver pin
 */
static bool ssl_loopback_works(void) {
    ssl_select(true); /* Drive the SSL driver pin low */
    delay_us(1);
    bool follows_low = !ssl_is_high(); /* The SSL input should read low */
    ssl_select(false);                 /* Drive the SSL driver pin high */
    delay_us(1);
    bool follows_high = ssl_is_high(); /* The SSL input should read high */
    return follows_low && follows_high;
}
#endif

/** @brief Set up the link port. SPI1, the SO and SD interrupts and the pins, then get ready for the first login word
 *
 * @param adapter_model Pointer to the adapter object the link port passes words to
 * @param mode LINK_LIVE to act as the wireless adapter, LINK_LISTEN_ONLY to only receive
 */
void link_port_init(adapter_t *adapter_model, link_mode_t mode) {
    adapter = adapter_model;
    link_mode = mode;
    uart_log_message(adapter->log, LOG_INFO, "link_port.c built %s %s for the %s", __DATE__, __TIME__, BOARD_NAME);

    cycle_counter_init(); /* Start the cycle counter delay_us() uses */
    spi1_slave_open();    /* Set up SPI1 as a slave */

#if LINK_SSL_LOOPBACK
    /* Check the SSL loopback wire and log the result */
    if (ssl_loopback_works()) {
        uart_log_message(adapter->log, LOG_INFO, "SSL loopback ok: %s follows %s", SSL_INPUT_PIN_NAME, SSL_DRIVER_PIN_NAME);
    } else {
        uart_log_message(adapter->log, LOG_WARNING, "SSL loopback broken: %s does not follow %s, check %s", SSL_INPUT_PIN_NAME, SSL_DRIVER_PIN_NAME, SSL_WIRE_NAME);
    }
#endif

    if (link_mode == LINK_LIVE) {
        R_ICU_ExternalIrqOpen(&g_irq_so_ctrl, &g_irq_so_cfg); /* Open the SO interrupt, so_interrupt() enables it for each word */
    }
    R_ICU_ExternalIrqOpen(&g_irq_sd_ctrl, &g_irq_sd_cfg); /* Open the SD interrupt */
    R_ICU_ExternalIrqEnable(&g_irq_sd_ctrl);              /* The SD interrupt is always enabled */

    sc_as_spi_clock();    /* SC is SPI1's clock input */
    so_as_spi_input();    /* SO is SPI1's data input */
    prepare_for_login();  /* Load the first login word */
    select_loaded_word(); /* Listen straight away, the GBA's first reset pulse lines everything up anyway */
}

/** @brief Called by spi1_rxi_isr() when a word has come in from the GBA. Passes the word to the adapter then gets the next word ready
 *
 * @param word The word received from the GBA
 */
void spi1_slave_word_received(uint32_t word) {
    ssl_select(false); /* Set the boards ssl pin to not listen, SPE should be disabled anyway by this point */
    word_loaded = false;    /* There is no word in the data register */
    last_word_ms = adapter->now_ms; /* Remember when the last word came in */
    adapter_so_line_is(adapter, 0);         /* SO Is now low, update the variables */
    adapter_state_t state_before = adapter->state; /* Set previous state to current state */
    adapter_word_received(adapter, true, word); /* Pass the word to the adapter, it works out what the word means */
    if (link_mode == LINK_LISTEN_ONLY) {
        load_and_select_next_word(); /* Load and select, no transmission */
        return;
    }

    /* If previous state is logging in and current state is taking commands then login has just finished */
    bool login_just_finished = state_before == ADAPTER_LOGGING_IN && adapter->state == ADAPTER_TAKING_COMMANDS;

    /* Currently in predictable handshake in the following conditions */
    if (adapter->state == ADAPTER_LOGGING_IN || adapter->state == ADAPTER_ASLEEP || login_just_finished) {
        load_and_select_next_word();
        return;
    }

    so_interrupt(true);                     /* Enable the so_interrupt */
    si_as_gpio(adapter->si_level != 0);     /* prepare next handhsake has prepared si_level to be either gpio or not, apply these changes */
    if (so_is_high()) {
        so_cb(NULL); /* If so is high trigger its interrupt */
    }
}

/** @brief Called by spi1_eri_isr() after an SPI error, SPI1 is already stopped. Logs the error then recovers from it
 *
 * @param status_register Value of SPSR when the error happened
 */
void spi1_slave_error(uint8_t status_register) {
#if LINK_SSL_LOOPBACK
    bool ssl_followed = !ssl_is_high(); /* The driver pin is still low here, so if the SSL input reads high the loopback wire has come loose */
#endif
    ssl_select(false);              /* Stop listening */
    word_loaded = false;            /* No word in SPI1 any more */
    last_word_ms = adapter->now_ms; /* Remember when SPI1 stopped */

#if LINK_SSL_LOOPBACK
    uart_log_message(adapter->log, LOG_WARNING, "spi error: %s (SPSR %02X)%s", spi_error_name(status_register), status_register,
                     ssl_followed ? "" : ", " SSL_INPUT_PIN_NAME " high while " SSL_DRIVER_PIN_NAME " low: " SSL_WIRE_NAME);
#else
    uart_log_message(adapter->log, LOG_WARNING, "spi error: %s (SPSR %02X)", spi_error_name(status_register), status_register);
#endif

    if (link_mode == LINK_LISTEN_ONLY) {
        return; /* A listen only build waits for the next reset pulse to line up again */
    }

    /* An error during the login is dealt with from the main loop, see restart_login_after_lost_word() */
    if (adapter->state == ADAPTER_LOGGING_IN) {
        login_word_lost = true; /* FireRed keeps trying to log in for about half a second */
        return;
    }

    /* An error in command mode, start the handshake for the next word again */
    adapter_so_line_is(adapter, 0);     /* Treat SO as low */
    adapter_restart_handshake(adapter); /* Back to the first step of the handshake */
    so_interrupt(true);                 /* Watch SO again */
    si_as_gpio(adapter->si_level != 0); /* Drive SI to the level the handshake wants */
}

/** @brief SO interrupt, triggered on both edges. Only enabled between words, where the edges are the steps of the handshake
 *
 * @param args Not used
 */
void so_cb(external_irq_callback_args_t *args) {
    (void)args;

    if (link_mode != LINK_LIVE || word_loaded) {
        return; /* Ignore the edge. Either this is a listen only build or a word is loaded, so the edge is a data bit */
    }

    bool so_high = so_is_high();                     /* Level of SO after the edge */
    bool was_reversed = adapter->handshake_reversed; /* Did the board have the clock before this edge */
    uint8_t step_before = adapter->handshake_step;   /* Handshake step before this edge */
    uint8_t si_level = adapter_so_line_changed(adapter, so_high ? 1 : 0); /* Move the handshake on, this returns the level SI should be driven to */

    /* Handshake while the GBA has the clock */
    if (!was_reversed) {

        /* SO fell after the ack of a 0x25 or 0x27. The GBA is the slave from here, so the board takes the clock */
        if (!so_high && step_before == 2 && adapter->handshake_step == 0 && adapter->handshake_reversed) {
            si_as_gpio(false);            /* SI low as a GPIO */
            take_clock_pins();            /* SC and SO become GPIO pins */
            board_just_took_clock = true; /* The main loop waits a moment then clocks the first word */
            return;
        }

        /* SO rose, the GBA is waiting for the board to show it is ready */
        if (so_high && step_before == 1 && adapter->handshake_step == 2) {
            if (adapter_holds_clock(adapter)) {
                si_as_gpio(false); /* A 0x25 or 0x27 has just been acked so there is no word to load, only drive SI low */
                return;
            }
            load_and_select_next_word(); /* Load the next word. SI goes low through SPI1, which the GBA reads as ready */
            return;
        }

        si_as_gpio(si_level != 0); /* Any other edge, drive SI to the level the handshake asks for */
        return;
    }

    /* Handshake while the board has the clock. SO fell, so the GBA is ready for the next word */
    if (!so_high && step_before == 1 && adapter->handshake_step == 0) {

        /* The GBA has acked the event and is the master again. Give the clock back and load a word for its next command */
        if (!adapter->handshake_reversed) {
            give_back_clock_pins();
            load_and_select_next_word();
            return;
        }

        si_set_level(false);   /* SI low */
        board_word_due = true; /* The main loop clocks the next word */
        return;
    }

    si_set_level(si_level != 0); /* Any other edge, drive SI to the level the handshake asks for */
}

/** @brief SD pin is pulsed whent he GBA wants the application to reset, triggered on either edge, typically high for around 1.1ms
 *  Called twice when gba starts the wireless adapter. Each pulse is two interrupts
 * */
void sd_cb(external_irq_callback_args_t *args) {
    (void)args;
    /* Check current status of SD, to see if this is rising or falling edge */
    if (sd_is_high()) {
        /* Interrupt is currently active*/

        if (adapter->now_ms - last_reset_ms < AGB015_SD_DEBOUNCE_MS) {
            return; /* Debounce filter */
        }

        last_reset_ms = adapter->now_ms; /* Update the debounce filter current time */
        spi1_slave_stop();                  /* Disable the SPI peripheral, SPE register */
#if LINK_SSL_LOOPBACK
        /* Check the SSL loopback wire again at every reset */
        if (!ssl_loopback_works()) {
            uart_log_message(adapter->log, LOG_WARNING, "SSL loopback broken at this reset: %s does not follow %s", SSL_INPUT_PIN_NAME, SSL_DRIVER_PIN_NAME);
        }
#endif
        adapter_sd_line_changed(adapter, 1);   /* Updates the SD Line field and then calls the reset function */
        prepare_for_login();                /* the pulse lasts ~1.1 ms: load the first login word now. Done before the 1.1ms finishes so there is enough time*/
        return; /* Return. the device is ready for the start signal on the second interrupt caused by the falling edge*/
    }
    if (adapter->sd_level == 0) {
        return; /* the falling edge of an incorrect interrupt/glitch. sd_level should be 1 from the previous sd_cb on the rising edge */
    }
    adapter_sd_line_changed(adapter, 0); /* Update the sd line field to now show that it has fallen */
    select_loaded_word();                /* Start listening, FireRed clocks its first word within microseconds of this edge */
}

/** @brief Check that the GBA is between words by watching SC stay high for AGB015_LOGIN_IDLE_US
 *
 *  The login clock is 256 kHz, so in the middle of a word SC is never high for longer than 2 us
 *
 * @return true if SC stayed high for the whole time
 */
static bool clock_is_idle(void) {
    uint32_t start = DWT->CYCCNT;                                               /* Cycle count now */
    uint32_t idle_cycles = AGB015_LOGIN_IDLE_US * (SystemCoreClock / 1000000u); /* How many cycles SC has to stay high for */
    while ((DWT->CYCCNT - start) < idle_cycles) {
        if (!sc_is_high()) {
            return false; /* SC went low, a word is being clocked */
        }
    }
    return true;
}

/** @brief Recover from a lost login word. Once the GBA has finished clocking that word, load the first login word again */
static void restart_login_after_lost_word(void) {
    __disable_irq();
    if (adapter->state != ADAPTER_LOGGING_IN) {
        login_word_lost = false; /* The last login word arrived after all so the login is complete, nothing to do */
    } else if (login_word_lost && clock_is_idle()) {
        login_word_lost = false;
        ssl_select(false);              /* Stop listening */
        spi1_slave_stop();              /* Stop SPI1 */
        adapter_restart_login(adapter); /* Put the adapter back to the first login word */
        load_and_select_next_word();    /* Load it and listen */
        uart_log_message(adapter->log, LOG_STATE, "login word lost: SPI1 armed again, the NINTENDO exchange starts over");
    }
    __enable_irq();
}

/** @brief Get SPI1 ready for the GBA sending a whole command again
 *
 *  librfu gives up on a word that does not arrive within 80 ms. At 130 ms it clocks the whole command again from
 *  its first word, with no handshake in front of it (STWI_set_timer_in_RAM and STWI_restart_Command in librfu).
 *  SPI1 needs a word loaded by then.
 */
static void arm_for_command_retry(void) {
    __disable_irq();

    /* Already waiting for a command word with a word loaded */
    bool armed_for_command = adapter->step == STEP_WAITING_FOR_COMMAND && word_loaded;

    /* The GBA is in the middle of a command and no word has come in for AGB015_COMMAND_RETRY_MS */
    bool gba_gave_up = adapter->state == ADAPTER_TAKING_COMMANDS && !adapter_holds_clock(adapter) && !armed_for_command
                       && adapter->now_ms - last_word_ms >= AGB015_COMMAND_RETRY_MS;

    if (gba_gave_up) {
        ssl_select(false);      /* Stop listening */
        spi1_slave_stop();      /* Stop SPI1 */
        give_back_clock_pins(); /* Make sure the GBA has the clock pins */
        uart_log_message(adapter->log, LOG_WARNING, "no word from the GBA for %u ms after command 0x%02X: SPI1 armed for librfu's retry",
                         (unsigned)(adapter->now_ms - last_word_ms), adapter->command_id);
        adapter_abandon_command(adapter); /* Drop the command that was in progress */
        load_and_select_next_word();      /* Load a word and listen for the command being sent again */
    }

    __enable_irq();
}

/** @brief Called from the main loop. Recovers from lost words and clocks the board's own words while the board has the clock */
void link_port_service(void) {

    if (link_mode != LINK_LIVE) {
        return; /* Return if listen only */
    }

    if (login_word_lost) {
        restart_login_after_lost_word(); /* Only does something once the GBA is between words, so it is tried again every loop until then */
        return;
    }

    if (adapter->now_ms - last_word_ms >= AGB015_COMMAND_RETRY_MS) {
        arm_for_command_retry(); /* The time is checked again inside with the interrupts off */
    }

    if (board_just_took_clock) {
        board_just_took_clock = false; /* Reset the  flag */
        delay_us(AGB015_CLOCK_HANDOVER_DELAY_US); /* Give the GBA time to switch to being the slave */
        board_word_due = true; /* The mcu now is ready to send a word */
    }

    if (!board_word_due) {
        return; /* return if the board isnt now expected to send back data */
    }

    uint32_t word;
    if (!adapter_word_to_send(adapter, false, &word)) {
        return; /* Nothing to report to the GBA yet, ask again next loop */
    }

    board_word_due = false;
    __disable_irq();                          /* The word is clocked with the interrupts off so nothing disturbs the timing */
    uint32_t gba_word = clock_out_word(word); /* Clock the word out, the GBA's word comes back */
    R_BSP_IrqClearPending(g_irq_so_ctrl.irq); /* The GBA's data bits toggled SO, clear the SO interrupt those edges left pending */
    __enable_irq();
    adapter_word_received(adapter, false, gba_word); /* Pass the GBA's word to the adapter */
    si_set_level(false);                             /* SI low, the first step of the handshake before the board's next word */
}

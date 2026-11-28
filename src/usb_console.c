/** @brief The console on the USB-C port. A USB serial port (CDC) through FSP's r_usb_pcdc, instance g_basic0
 *
 *  This file has the same three functions as uart_console.c (see uart_console.h) and is built in its place.
 *  Section 10 of the board's E2STUDIO_SETUP.md has the project settings.
 *
 *  FSP runs USB from the main loop. R_USB_EventGet() runs FSP's USB scheduler and hands back one event at a time,
 *  so every function here calls handle_usb_events() to keep it going.
 *
 *  handle_usb_events() only puts the packets from the PC into received_bytes. The lines are handled in
 *  uart_console_read_commands() the same as on the UART, so a command never runs in the middle of a print.
 *
 *  Lines are sent while a terminal has the port open, which is while DTR is set. Tera Term and pyserial set it
 *  when they open the port. Otherwise the lines are dropped, the same as a UART with nothing on its TX pin loses them.
 */
#include <string.h>
#include "hal_data.h"
#include "console_commands.h"
#include "uart_console.h"
#include "usb_console.h"

static console_t console;                        /* The console commands and their settings */
static uint32_t (*time_ms)(void *);              /* Function which returns the time in milliseconds */
static bool port_configured;                     /* True once the PC has enumerated the port */
static bool terminal_open;                       /* True while a terminal has the port open. This is DTR from the PC's last SET_CONTROL_LINE_STATE */
static bool line_sent = true;                    /* True once the line has gone out, set by USB_STATUS_WRITE_COMPLETE */
static bool packet_requested;                    /* True while a read is waiting for the PC's next packet */
static uint8_t packet[USB_CONSOLE_PACKET_BYTES]; /* The packet the read puts the PC's bytes into */
static uint8_t received_bytes[512];              /* Bytes from the PC. Filled from the packets, emptied by uart_console_read_commands */
static uint16_t received_write_index;            /* Where store_packet stores the next byte */
static uint16_t received_read_index;             /* Where uart_console_read_commands takes the next byte from */

/* The line coding is only kept and handed back to the PC, the port has no real baud rate */
static usb_pcdc_linecoding_t line_coding = { .dw_dte_rate = 115200, .b_data_bits = 8 };

/** @brief Get how many more bytes received_bytes can take */
static uint16_t received_bytes_free(void) {
    return (uint16_t)((received_read_index + sizeof received_bytes - received_write_index - 1) % sizeof received_bytes);
}

/** @brief Ask the PC for its next packet, once received_bytes has room for a whole one */
static void request_next_packet(void) {
    if (packet_requested || !port_configured || received_bytes_free() < sizeof packet) {
        return; /* A read is already waiting, the port is not enumerated or there is no room for a whole packet */
    }
    packet_requested = R_USB_Read(&g_basic0_ctrl, packet, sizeof packet, USB_CLASS_PCDC) == FSP_SUCCESS; /* Start the read */
}

/** @brief Copy a packet from the PC into received_bytes
 *
 * @param length How many bytes the PC sent in the packet
 */
static void store_packet(uint32_t length) {
    for (uint32_t i = 0; i < length && i < sizeof packet; i++) {
        received_bytes[received_write_index] = packet[i];
        received_write_index = (uint16_t)((received_write_index + 1) % sizeof received_bytes);
    }
}

/** @brief Answer the CDC requests which a PC's serial port driver sends
 *
 * @param setup The request from the PC
 */
static void answer_request(usb_setup_t const *setup) {
    if ((setup->request_type & USB_CONSOLE_REQUEST_TYPE_BITS) != USB_CLASS) {
        return; /* Not a class request, for example SET_INTERFACE. FSP has already answered it and this is only a notice */
    }

    uint16_t request = setup->request_type & USB_BREQUEST; /* Which request it is */
    if (request == USB_PCDC_SET_LINE_CODING) {
        R_USB_PeriControlDataGet(&g_basic0_ctrl, (uint8_t *)&line_coding, USB_CONSOLE_LINE_CODING_BYTES); /* Keep the line coding the PC sends */
    } else if (request == USB_PCDC_GET_LINE_CODING) {
        R_USB_PeriControlDataSet(&g_basic0_ctrl, (uint8_t *)&line_coding, USB_CONSOLE_LINE_CODING_BYTES); /* Hand the line coding back */
    } else if (request == USB_PCDC_SET_CONTROL_LINE_STATE) {
        terminal_open = (setup->request_value & USB_CONSOLE_DTR_BIT) != 0; /* DTR is set while a terminal has the port open */
        R_USB_PeriControlStatusSet(&g_basic0_ctrl, USB_SETUP_STATUS_ACK);  /* Acknowledge the request */
    } else {
        R_USB_PeriControlStatusSet(&g_basic0_ctrl, USB_SETUP_STATUS_STALL); /* Stall a request this port does not support */
    }
}

/** @brief Run FSP's USB scheduler and act on everything it reports */
static void handle_usb_events(void) {
    usb_event_info_t event_info;
    usb_status_t event;

    do {
        R_USB_EventGet(&event_info, &event); /* Run the scheduler and get the next event */
        if (event == USB_STATUS_CONFIGURED) {
            port_configured = true;   /* The PC has enumerated the port */
            packet_requested = false; /* No read is waiting yet */
        } else if (event == USB_STATUS_READ_COMPLETE) {
            packet_requested = false;           /* The read has finished */
            store_packet(event_info.data_size); /* Keep the bytes of the packet */
        } else if (event == USB_STATUS_WRITE_COMPLETE) {
            line_sent = true; /* The line has gone out */
        } else if (event == USB_STATUS_REQUEST) {
            answer_request(&event_info.setup); /* A request from the PC */
        } else if (event == USB_STATUS_DETACH || event == USB_STATUS_DEFAULT) {
            /* The cable was unplugged, or the bus was reset and the PC has to enumerate the port again */
            port_configured = false;
            terminal_open = false;
            packet_requested = false;
            line_sent = true;
        }
    } while (event != USB_STATUS_NONE);

    request_next_packet(); /* Ask for the next packet if no read is waiting */
}

/** @brief Send one line to the PC. The line is dropped if no terminal has the port open
 *
 * @param line The line to send, the line ending is added here
 */
void uart_console_print(const char *line) {
    static char text[CONSOLE_STATUS_LINE_SIZE + 16]; /* Copy of the line with the line ending added */
    size_t length = strlen(line);
    if (length > sizeof text - 3) {
        length = sizeof text - 3; /* Cut the line short if it does not fit */
    }
    memcpy(text, line, length);
    text[length] = '\n'; /* End the line with '\n' only, the Python tools expect that */

    handle_usb_events();
    if (!port_configured || !terminal_open) {
        return; /* No terminal has the port open so the line is dropped */
    }

    line_sent = false;
    if (R_USB_Write(&g_basic0_ctrl, (uint8_t const *)text, (uint32_t)(length + 1), USB_CLASS_PCDC) != FSP_SUCCESS) {
        line_sent = true; /* The write did not start so there is nothing to wait for */
    }

    /* Wait until the PC has collected the line */
    uint32_t started_ms = time_ms(NULL);
    while (!line_sent) {
        handle_usb_events();
        if (time_ms(NULL) - started_ms > USB_CONSOLE_WRITE_TIMEOUT_MS) { /* The terminal has stopped reading */
            R_USB_Stop(&g_basic0_ctrl, USB_TRANSFER_WRITE, USB_CLASS_PCDC); /* Give up on this line */
            terminal_open = false; /* Nothing more goes out until the terminal opens the port again */
            line_sent = true;
        }
    }
}

/** @brief Print one line of a console command's reply, console_handle_line() calls this */
static void print_for_console(void *unused, const char *line) {
    (void)unused;
    uart_console_print(line);
}

/** @brief Open the USB port and set up the console commands
 *
 * @param adapter Pointer to the adapter object the commands work on
 * @param get_time_ms Function which returns the time in milliseconds
 * @param read_only True in the builds where the interrupts own the link wires, the commands which drive them are then refused
 */
void uart_console_init(adapter_t *adapter, uint32_t (*get_time_ms)(void *), bool read_only) {
    time_ms = get_time_ms;                              /* Kept for the write timeout */
    R_USB_Open(&g_basic0_ctrl, &g_basic0_cfg);          /* Open the USB port */
    console_init(&console, adapter, get_time_ms, NULL); /* Set up the console commands */
    console.read_only = read_only;
}

/** @brief Called from the main loop. Puts the received bytes together into a line and handles at most one complete line per call */
void uart_console_read_commands(void) {
    static char line[192];       /* The line being put together */
    static uint16_t line_length; /* How many characters of it have come in so far */

    handle_usb_events(); /* Keep USB going and take in any packet from the PC */
    while (received_read_index != received_write_index) {
        char c = (char)received_bytes[received_read_index]; /* Take the next byte */
        received_read_index = (uint16_t)((received_read_index + 1) % sizeof received_bytes);

        /* Either '\n' or '\r' ends a line, empty lines are skipped */
        if (c == '\n' || c == '\r') {
            if (!line_length) {
                continue;
            }
            line[line_length] = 0; /* Terminate the line */
            line_length = 0;       /* The next byte starts a new line */
            console_handle_line(&console, line, print_for_console, NULL); /* Run the command */
            return;
        }

        if (line_length < sizeof line - 1) {
            line[line_length++] = c; /* Add the character to the line, a line too long for the buffer loses its end */
        }
    }
}

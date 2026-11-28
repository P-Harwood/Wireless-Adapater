/** @brief The numbers of the USB console
 *
 *  Shared by usb_console.c (the console on the USB-C port) and usb_descriptor.c (what the port tells the PC it is).
 *  The console's functions are the three in uart_console.h, so hal_entry.c is the same whichever console is built.
 */
#ifndef USB_CONSOLE_H
#define USB_CONSOLE_H

#include <stdint.h>

#define USB_CONSOLE_VENDOR_ID         0x045Bu /* Renesas's vendor id, as used in its own CDC examples */
#define USB_CONSOLE_PRODUCT_ID        0x5310u /* From the same examples. Fine on the bench, a build that is handed out needs its own ids */
#define USB_CONSOLE_PACKET_BYTES      64u     /* Packet size of the bulk endpoints, the most that one read brings in */
#define USB_CONSOLE_WRITE_TIMEOUT_MS  50u     /* If the PC has not collected a line by then, its terminal has stopped reading */
#define USB_CONSOLE_LINE_CODING_BYTES 7u      /* Size of the CDC line coding. Baud rate (4 bytes), stop bits, parity, data bits */
#define USB_CONSOLE_REQUEST_TYPE_BITS 0x0060u /* Bits 6-5 of bmRequestType, they say if a request is standard, class or vendor */
#define USB_CONSOLE_DTR_BIT           0x0001u /* Bit 0 of the SET_CONTROL_LINE_STATE value is DTR, set while a terminal has the port open */

/* Values for the descriptors in usb_descriptor.c */
#define USB_CONSOLE_CONFIGURATION_BYTES 67u   /* Length of the configuration descriptor with everything under it */
#define USB_CONSOLE_MAX_POWER_MA        100u  /* The most current the board draws from the bus */
#define CDC_ABSTRACT_CONTROL_MODEL      0x02u /* Interface subclass */
#define CDC_AT_COMMANDS                 0x01u /* Interface protocol, the one serial port drivers look for */
#define CDC_CS_INTERFACE                0x24u /* Descriptor type of the CDC functional descriptors */
#define CDC_HEADER                      0x00u /* Subtype of the header functional descriptor */
#define CDC_CALL_MANAGEMENT             0x01u /* Subtype of the call management functional descriptor */
#define CDC_ABSTRACT_CONTROL            0x02u /* Subtype of the abstract control functional descriptor */
#define CDC_UNION                       0x06u /* Subtype of the union functional descriptor */
#define CDC_LINE_CODING_AND_STATE       0x02u /* Abstract control capabilities. SET_LINE_CODING, GET_LINE_CODING and SET_CONTROL_LINE_STATE */
#define CDC_CALL_MANAGEMENT_BY_DEVICE   0x03u /* Call management capabilities. Handled by the device, over the data interface */
#define CDC_NOTIFY_PACKET_BYTES         16u   /* Packet size of the interrupt endpoint. It is for serial state notifications, which are never sent */
#define CDC_NOTIFY_INTERVAL_MS          16u   /* How often the PC polls the interrupt endpoint */

#define LOW_BYTE(value)  ((uint8_t)((value) & 0xFFu)) /* Low byte of a 16 bit value */
#define HIGH_BYTE(value) ((uint8_t)((value) >> 8))    /* High byte of a 16 bit value */

#endif

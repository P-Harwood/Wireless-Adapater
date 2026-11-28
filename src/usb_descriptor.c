/** @brief What the board tells the PC it is on USB, which is one CDC serial port at full speed only
 *
 *  The tables are laid out the same as FSP's r_usb_pcdc_descriptor.c.template.
 *      Interface 0  The CDC control interface with its interrupt endpoint (EP3 IN)
 *      Interface 1  The data interface with the two bulk endpoints (EP1 IN to the PC, EP2 OUT from the PC)
 *
 *  r_usb_basic finds the tables by the name in its USB Descriptor property, g_usb_descriptor.
 *  The tables have to stay writable, r_usb_basic rewrites byte 1 of the configuration descriptor on every bus reset.
 */
#include <stddef.h>
#include "hal_data.h"
#include "usb_console.h"

static uint8_t device_descriptor[USB_DD_BLENGTH] = {
    USB_DD_BLENGTH,                    /* Length of this descriptor */
    USB_DT_DEVICE,                     /* Descriptor type, device */
    0x00,                              /* USB version 2.0, low byte */
    0x02,                              /* USB version 2.0, high byte */
    USB_IFCLS_CDCC,                    /* Device class, a communications device */
    0,                                 /* Device subclass, none */
    0,                                 /* Device protocol, none */
    USB_DEFPACKET,                     /* Packet size of the control endpoint */
    LOW_BYTE(USB_CONSOLE_VENDOR_ID),   /* Vendor id, low byte */
    HIGH_BYTE(USB_CONSOLE_VENDOR_ID),  /* Vendor id, high byte */
    LOW_BYTE(USB_CONSOLE_PRODUCT_ID),  /* Product id, low byte */
    HIGH_BYTE(USB_CONSOLE_PRODUCT_ID), /* Product id, high byte */
    0x00,                              /* Device release 1.00, low byte */
    0x01,                              /* Device release 1.00, high byte */
    1,                                 /* The maker is string 1 */
    2,                                 /* The product is string 2 */
    0,                                 /* No serial number string */
    1,                                 /* One configuration */
};

static uint8_t configuration_descriptor[USB_CONSOLE_CONFIGURATION_BYTES] = {
    /* The configuration */
    USB_CD_BLENGTH,                             /* Length of this descriptor */
    USB_DT_CONFIGURATION,                       /* Descriptor type, configuration */
    LOW_BYTE(USB_CONSOLE_CONFIGURATION_BYTES),  /* Total length with everything under it, low byte */
    HIGH_BYTE(USB_CONSOLE_CONFIGURATION_BYTES), /* Total length, high byte */
    2,                                          /* Two interfaces */
    1,                                          /* Configuration 1 */
    0,                                          /* No string */
    USB_CF_RESERVED,                            /* Attributes, powered from the bus */
    USB_CONSOLE_MAX_POWER_MA / 2,               /* Maximum current, in 2 mA units */

    /* Interface 0, the CDC control interface */
    USB_ID_BLENGTH,                             /* Length of this descriptor */
    USB_DT_INTERFACE,                           /* Descriptor type, interface */
    0,                                          /* Interface 0 */
    0,                                          /* Alternate setting, none */
    1,                                          /* One endpoint */
    USB_IFCLS_CDCC,                             /* Interface class, CDC control */
    CDC_ABSTRACT_CONTROL_MODEL,                 /* Interface subclass */
    CDC_AT_COMMANDS,                            /* Interface protocol */
    0,                                          /* No string */

    /* CDC header functional descriptor */
    5,                                          /* Length of this descriptor */
    CDC_CS_INTERFACE,                           /* Descriptor type, CDC functional descriptor */
    CDC_HEADER,                                 /* Subtype, header */
    0x10,                                       /* CDC release 1.10, low byte */
    0x01,                                       /* CDC release 1.10, high byte */

    /* CDC abstract control functional descriptor */
    4,                                          /* Length of this descriptor */
    CDC_CS_INTERFACE,                           /* Descriptor type, CDC functional descriptor */
    CDC_ABSTRACT_CONTROL,                       /* Subtype, abstract control */
    CDC_LINE_CODING_AND_STATE,                  /* Capabilities, the line coding and control line state requests */

    /* CDC union functional descriptor */
    5,                                          /* Length of this descriptor */
    CDC_CS_INTERFACE,                           /* Descriptor type, CDC functional descriptor */
    CDC_UNION,                                  /* Subtype, union */
    0,                                          /* Interface 0 is the control interface */
    1,                                          /* It controls interface 1 */

    /* CDC call management functional descriptor */
    5,                                          /* Length of this descriptor */
    CDC_CS_INTERFACE,                           /* Descriptor type, CDC functional descriptor */
    CDC_CALL_MANAGEMENT,                        /* Subtype, call management */
    CDC_CALL_MANAGEMENT_BY_DEVICE,              /* Capabilities, handled by the device over the data interface */
    1,                                          /* Interface 1 is the data interface */

    /* Endpoint 3 IN, the interrupt endpoint of interface 0 */
    USB_ED_BLENGTH,                             /* Length of this descriptor */
    USB_DT_ENDPOINT,                            /* Descriptor type, endpoint */
    USB_EP_IN | USB_EP3,                        /* Endpoint 3, to the PC */
    USB_EP_INT,                                 /* Interrupt endpoint */
    CDC_NOTIFY_PACKET_BYTES,                    /* Packet size, low byte */
    0,                                          /* Packet size, high byte */
    CDC_NOTIFY_INTERVAL_MS,                     /* How often the PC polls it */

    /* Interface 1, the data interface */
    USB_ID_BLENGTH,                             /* Length of this descriptor */
    USB_DT_INTERFACE,                           /* Descriptor type, interface */
    1,                                          /* Interface 1 */
    0,                                          /* Alternate setting, none */
    2,                                          /* Two endpoints */
    USB_IFCLS_CDCD,                             /* Interface class, CDC data */
    0,                                          /* Interface subclass, none */
    0,                                          /* Interface protocol, none */
    0,                                          /* No string */

    /* Endpoint 1 IN, the bulk endpoint for lines to the PC */
    USB_ED_BLENGTH,                             /* Length of this descriptor */
    USB_DT_ENDPOINT,                            /* Descriptor type, endpoint */
    USB_EP_IN | USB_EP1,                        /* Endpoint 1, to the PC */
    USB_EP_BULK,                                /* Bulk endpoint */
    LOW_BYTE(USB_CONSOLE_PACKET_BYTES),         /* Packet size, low byte */
    HIGH_BYTE(USB_CONSOLE_PACKET_BYTES),        /* Packet size, high byte */
    0,                                          /* Polling interval, not used by a bulk endpoint */

    /* Endpoint 2 OUT, the bulk endpoint for commands from the PC */
    USB_ED_BLENGTH,                             /* Length of this descriptor */
    USB_DT_ENDPOINT,                            /* Descriptor type, endpoint */
    USB_EP_OUT | USB_EP2,                       /* Endpoint 2, from the PC */
    USB_EP_BULK,                                /* Bulk endpoint */
    LOW_BYTE(USB_CONSOLE_PACKET_BYTES),         /* Packet size, low byte */
    HIGH_BYTE(USB_CONSOLE_PACKET_BYTES),        /* Packet size, high byte */
    0,                                          /* Polling interval, not used by a bulk endpoint */
};

/* The string descriptors. Each one is its length, its type, then the text in UTF-16 */
static uint8_t language_string[] = { 4, USB_DT_STRING, 0x09, 0x04 }; /* String 0, the language id 0x0409 for English (United States) */
static uint8_t maker_string[] = { 14, USB_DT_STRING, 'a', 0, 'g', 0, 'b', 0, '0', 0, '1', 0, '5', 0 }; /* String 1, the maker */
static uint8_t product_string[] = { 30, USB_DT_STRING, 'a', 0, 'g', 0, 'b', 0, '0', 0, '1', 0, '5', 0, ' ', 0,
    'c', 0, 'o', 0, 'n', 0, 's', 0, 'o', 0, 'l', 0, 'e', 0 }; /* String 2, the product */
static uint8_t *strings[] = { language_string, maker_string, product_string };

/* The tables r_usb_basic takes */
usb_descriptor_t g_usb_descriptor = {
    .p_device = device_descriptor,
    .p_config_f = configuration_descriptor, /* The full speed configuration */
    .p_config_h = NULL,                     /* No high speed configuration, the port is full speed only */
    .p_qualifier = NULL,                    /* No device qualifier either */
    .p_string = strings,
    .num_string = sizeof strings / sizeof strings[0],
};

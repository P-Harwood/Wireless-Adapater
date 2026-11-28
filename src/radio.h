/** @brief The functions the adapter calls where a real adapter would use its radio
 *
 *  In this firmware the station (station.c) answers them. Any of the function pointers may be NULL.
 */
#ifndef RADIO_H
#define RADIO_H

#include <stdbool.h>
#include <stdint.h>

struct adapter;

typedef struct { /* One beacon in a search result */
    uint16_t id;            /* ID of the host that sent the beacon */
    uint8_t next_free_slot; /* The next free client slot at that host */
    uint32_t words[6];      /* The beacon itself, six words */
} broadcast_t;

typedef struct { /* One client that has joined, only used when the GBA hosts */
    uint8_t client_number; /* The slot the client took */
    uint16_t id;           /* ID of the client */
} client_t;

typedef struct radio {
    /* The GBA reset the adapter */
    void (*on_adapter_reset)(struct adapter *adapter, struct radio *radio);

    /* The board has the clock. Called so the station can hand over anything it has to report */
    void (*on_gba_waiting)(struct adapter *adapter, struct radio *radio);

    /* The GBA is searching. Fill in the beacons in range, returns how many there are */
    int (*list_broadcasts)(struct adapter *adapter, struct radio *radio, broadcast_t list[4]);

    /* The GBA wants to join a host. Returns the GBA's client number, or -1 */
    int (*on_join_request)(struct adapter *adapter, struct radio *radio, uint16_t target_id);

    /* How the join is going. Returns -1 while still joining, -2 if it failed, otherwise the client number */
    int (*join_progress)(struct adapter *adapter, struct radio *radio);

    /* The GBA sent data. then_wait is true if the GBA handed the clock over after sending */
    void (*on_gba_sent_data)(struct adapter *adapter, struct radio *radio, const uint8_t *data, uint8_t size, bool then_wait);

    /* Only when the GBA hosts. Fill in the clients that want to join, returns how many there are */
    int (*list_new_clients)(struct adapter *adapter, struct radio *radio, client_t list[4]);

    void *station; /* Pointer back to whoever implements the functions */
} radio_t;

radio_t *empty_radio(void); /* A radio that hears nothing */

#endif

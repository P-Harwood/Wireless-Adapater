/** @brief Runs the Union Room trade as the parent, so the GBA can trade for the Pokemon the station has on the Trading Board
 *
 *  The station does what a FireRed that registered a Pokemon on the Trading Board does when another player picks it
 *  (pret pokefirered src/union_room.c and src/trade_scene.c). The GBA is the child and the station is the parent.
 *
 *  The trade has five stages. The FireRed function for each stage is in brackets:
 *      1. Trainer cards. The station asks everyone for a 100 byte block and sends its own card (Task_ExchangeCards)
 *      2. The request. The GBA asks for the trade with a SEND_PACKET (activity, species, level) and the station accepts
 *      3. The Pokemon. After a standby each side sends its struct Pokemon then its mail (Task_StartUnionRoomTrade)
 *      4. The finish. The trade animation runs on the GBA, which then sends READY_FINISH_TRADE. The station confirms (CB2_WaitTradeComplete)
 *      5. The save. The GBA saves between standbys then closes the link (CB2_SaveAndEndTrade)
 *
 *  station.c runs the link itself. That is the join, the player exchange, the standbys, the echo and the blocks coming in.
 */
#ifndef TRADE_BOARD_H
#define TRADE_BOARD_H

#include "station.h"
#include "uart_log.h"

/* FireRed's link commands for the end of a trade (link_rfu.h, link.h) */
enum {
    LINKCMD_READY_FINISH_TRADE = 0xABCD,  /* Sent by the GBA when its trade animation is over */
    LINKCMD_CONFIRM_FINISH_TRADE = 0xDCBA /* Sent back by the station to confirm */
};

#define BLOCK_REQ_SIZE_100 2 /* Block request size that asks for a 100 byte block, used for the trainer cards (link.h) */

#define CARD_REQUEST_DELAY_PACKETS 30 /* Packets to wait after the player exchange, while the GBA puts its trainer card in its send buffer */
#define ANSWER_DELAY_PACKETS       30 /* Packets to wait between the GBA's request and the answer. Half a second, like a player pressing A */
#define ANSWER_REPEATS             2  /* How many packets carry the answer. A real parent sends it once, the GBA polls for it every frame */

/* The steps of the trade, in the order they run */
enum {
    TRADE_WAITING_FOR_PLAYER_BLOCK, /* Waiting for the GBA's player block. station.c sends the station's own (Task_PlayerExchange) */
    TRADE_ASKING_FOR_CARDS,         /* A pause, then the BLOCK_REQ_SIZE_100 request that makes both sides send their trainer card */
    TRADE_SENDING_CARD,             /* The station's trainer card is going out */
    TRADE_WAITING_FOR_REQUEST,      /* Waiting for the GBA to ask for an activity with a SEND_PACKET */
    TRADE_ANSWERING,                /* The answer goes out in a SEND_PACKET, accept or decline */
    TRADE_WAITING_FOR_POKEMON,      /* Waiting for the GBA to start sending its Pokemon, which it does after the standby */
    TRADE_SENDING_POKEMON,          /* The station's Pokemon is going out */
    TRADE_WAITING_FOR_MAIL,         /* Waiting for the GBA to start sending its mail */
    TRADE_SENDING_MAIL,             /* The station's mail is going out */
    TRADE_WAITING_FOR_FINISH,       /* The trade animation runs on the GBA, waiting for its READY_FINISH_TRADE */
    TRADE_CONFIRMING,               /* The station's CONFIRM_FINISH_TRADE is going out */
    TRADE_SAVING,                   /* The GBA saves, with standbys around it */
    TRADE_DONE                      /* The GBA closed the link after saving */
};

/* The blocks the GBA sends, numbered in the order they arrive after the join */
enum {
    BLOCK_PLAYER = 1,  /* The GBA's player block */
    BLOCK_CARD = 2,    /* The GBA's trainer card */
    BLOCK_POKEMON = 3, /* The Pokemon the GBA gives */
    BLOCK_MAIL = 4,    /* The GBA's mail */
    BLOCK_FINISH = 5   /* READY_FINISH_TRADE, sent when the trade animation is over */
};

void trade_board_start(station_t *station);                                      /* A GBA joined the trade beacon, get the trade ready */
void trade_board_fill_slot(station_t *station, uint8_t *slot0, uart_log_t *log); /* Fill in the station's command for this frame's packet */

/* Called by station.c with what the GBA sent */
void trade_board_block_started(station_t *station);                                                         /* The GBA started sending a block */
void trade_board_block_received(station_t *station, const uint8_t *block, uint8_t pieces, uart_log_t *log); /* A whole block has come in */
void trade_board_activity_request(station_t *station, const uint8_t *command, uart_log_t *log);             /* The GBA asked for an activity */
void trade_board_link_closing(station_t *station, uart_log_t *log);                                         /* The GBA is closing the link */

bool trade_board_done(const station_t *station);             /* True once the GBA has saved and closed the link */
const char *trade_board_step_name(const station_t *station); /* Short name of the current step for the status line */

#endif

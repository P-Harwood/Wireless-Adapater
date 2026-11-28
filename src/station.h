/** @brief The station, a pretend second player on the other side of the radio
 *
 *  What FireRed meets, in order:
 *      1. The beacon it finds in a search, then the join
 *      2. The join verdict, one byte sent as an NI transfer (Mystery Gift only, the Union Room has none)
 *      3. One packet every frame carrying FireRed's link commands (player exchange, standby, blocks)
 *      4. The Mystery Gift server, whose messages are sent as those blocks. Or the Union Room trade (trade_board.c)
 *
 *  The station hands out a gift_t, the Wonder Card and its RAM script, which the PC companion uploads over the console.
 *  The two client scripts that make FireRed save them are the same for every gift and are in gifts.c.
 *  The station has a second beacon, a player in the Union Room with an offer_t on the Trading Board.
 */
#ifndef STATION_H
#define STATION_H

#include <stdbool.h>
#include <stdint.h>
#include "gifts.h"
#include "radio.h"

/* Game versions and languages, the numbers are from pret include/constants/global.h */
enum {
    VERSION_SAPPHIRE = 1,
    VERSION_RUBY = 2,
    VERSION_EMERALD = 3,
    VERSION_FIRE_RED = 4,
    VERSION_LEAF_GREEN = 5
};
enum {
    LANGUAGE_JAPANESE = 1,
    LANGUAGE_ENGLISH = 2,
    LANGUAGE_FRENCH = 3,
    LANGUAGE_ITALIAN = 4,
    LANGUAGE_GERMAN = 5,
    LANGUAGE_SPANISH = 7
};

#define RFU_SERIAL_GAME               0x0002 /* Serial of an ordinary game's beacon */
#define RFU_SERIAL_WONDER_DISTRIBUTOR 0x7F7D /* Serial FireRed's Mystery Gift search looks for */
#define ACTIVITY_WONDER_CARD          21     /* Handing out a Wonder Card */
#define ACTIVITY_WONDER_NEWS          22     /* Handing out Wonder News */

/* A Union Room player's activity is one of these + IN_UNION_ROOM (pret include/constants/union_room.h) */
#define IN_UNION_ROOM    0x40
#define ACTIVITY_NONE    0  /* Standing in the room, this is what the Trading Board needs to see */
#define ACTIVITY_TRADE   4
#define ACTIVITY_CARD    8  /* "Greetings", the players show each other their trainer card */
#define ACTIVITY_ACCEPT  17
#define ACTIVITY_DECLINE 18

/* The fields of FireRed's RfuGameData, 13 bytes inside every beacon */
typedef struct {
    uint8_t activity;            /* what is the mcu doing, is it trading/battling/chatting/wonder card .etc */
    uint8_t language;            /* Language of the cartridge */
    uint8_t version;             /*  What game version it is */
    uint8_t has_card;            /* Announces that the mcu is distributing a wonder card, only truthy on distro card not on a standard gba*/
    uint8_t has_news;            /* Announces that the mcu is distributing wonder news, only truthy on distro card not on a standard gba*/
    uint8_t can_link_nationally; /* this mcu cart has unlocked cross region linking */
    uint8_t has_national_dex;    /* Has unlocked the national dex */
    uint8_t game_clear;          /* Has unlocked post game */
    uint16_t trainer_id;         /* trainer id of the cart */
    uint8_t started_activity;    /* The requested activity has started */
    uint8_t player_gender;       /* 0 male 1 female */
    uint16_t trade_species;      /* Species on offer on the Trading Board, 0 when nothing is registered */
    uint8_t trade_type;          /* Type the player wants in return on the Trading Board */
    uint8_t trade_level;         /* Level of the Pokemon on offer on the Trading Board */
} beacon_game_data_t;

void build_rfu_game_data(uint8_t out[13], const beacon_game_data_t *game); /* Pack the fields into the 13 bytes of RfuGameData */

/* Build the six words of a beacon from the serial, the 13 byte game name and the 8 byte user name */
void build_beacon_words(uint32_t out[6], uint16_t serial, const uint8_t game_name[13], const uint8_t user_name[8], bool multiboot);

/* The commState field of a subframe header (librfu.h) */
enum {
    LCOM_NULL = 0,     /* Nothing, marks the end of a transfer */
    LCOM_NI_START = 1, /* The start of an NI transfer */
    LCOM_NI = 2,       /* A piece of NI data */
    LCOM_NI_END = 3,   /* The end of an NI transfer */
    LCOM_UNI = 4       /* A packet with no acknowledgement */
};

/* The child's 2 byte subframe header (LLSF in librfu) */
typedef struct {
    uint8_t payload_size, phase, sequence, is_ack, comm_state;
} child_subframe_header_t;

child_subframe_header_t read_child_subframe_header(const uint8_t bytes[2]); /* Split the child's 2 byte header into its fields */

/* Write the parent's 3 byte subframe header */
void write_parent_subframe_header(uint8_t out[3], uint8_t payload_size, uint8_t sequence, uint8_t phase, bool is_ack,
    uint8_t comm_state, uint8_t target_slots);

#define RFU_STATUS_JOIN_GROUP_OK 5    /* The verdict a child waits for after sending its name (link_rfu.h) */
#define RFU_PARENT_PACKET_SIZE   70   /* Size of the parent's packet, gRfu.recvCmds[5 players][7][2] in link_rfu.h */
#define RFU_CHILD_PACKET_SIZE    14   /* Size of the child's packet, COMM_SLOT_LENGTH in link_rfu.h */
#define MG_LINK_BUFFER_SIZE      1024 /* Size of a Mystery Gift message buffer (mystery_gift_link.h) */

/* FireRed's link commands (link_rfu.h) */
enum {
    RFUCMD_SEND_PACKET = 0x2F00,        /* A request or an answer between two players */
    RFUCMD_READY_CLOSE_LINK = 0x5F00,   /* Ready to close the link */
    RFUCMD_READY_EXIT_STANDBY = 0x6600, /* Ready to leave the standby */
    RFUCMD_SEND_PLAYER_IDS = 0x7700,    /* The parent tells the players their numbers */
    RFUCMD_SEND_BLOCK_INIT = 0x8800,    /* A block is coming, with how many pieces it has and who it is from */
    RFUCMD_SEND_BLOCK = 0x8900,         /* One 12 byte piece of a block */
    RFUCMD_SEND_BLOCK_REQ = 0xA100      /* The parent asks everyone to send a block */
};

/* Mystery Gift message idents (mystery_gift_link.h) */
enum {
    MG_LINKID_CLIENT_SCRIPT = 16, /* A client script for the GBA to run */
    MG_LINKID_GAME_DATA = 17,     /* The game data the GBA sends about itself */
    MG_LINKID_READY_END = 20,     /* The GBA has finished */
    MG_LINKID_CARD = 22,          /* The Wonder Card */
    MG_LINKID_RAM_SCRIPT = 25     /* The RAM script */
};

#define PLAYER_BLOCK_PIECES     17 /* The 200 byte player block at 12 bytes a packet */
#define SEND_BLOCK_INIT_REPEATS 3  /* A real parent announces each block three times */
#define PARENT_FRAME_MS         17 /* One packet per GBA frame. FireRed takes one a frame from a 20 slot queue, a full queue is a fatal link error */
#define BLOCK_GAP_PACKETS       4  /* Empty packets after a block, FireRed has to take the block before the next one is announced */
#define MESSAGE_GAP_PACKETS     10 /* Empty packets after a message, while the client script moves on to its next receive */
#define SERVER_START_PACKETS    12 /* Packets to wait after the standby, while FireRed creates its Mystery Gift client */


typedef struct {
    uint16_t serial;              /* Serial has only two valid values, played serial or wonder card serial */
    uint16_t station_id;          /* random station id of the wireless adapater */
    uint16_t trade_station_id;    /* ID of the second beacon, the station's player in the Union Room */
    uint8_t connect_polls_needed; /*imitating a fake delay in how many connection polls needed before it accepts handshake */
    const char *player_name;      /*Name of the mcu device when posing as a player */
    beacon_game_data_t game;      /* Game config settings */
} station_config_t;

#define GIFT_NAME_LENGTH    16  /* Longest name of a gift or an offer, with its terminator */
#define RAM_SCRIPT_MAX_SIZE 995 /* Size of script[] in struct RamScriptData, the most FireRed's save keeps */

/** @brief One gift as the PC companion uploads it, see G begin, G card, G script and G commit in console_commands.h */
typedef struct {
    char name[GIFT_NAME_LENGTH];             /* What the status line and the log call it */
    uint8_t card[WONDER_CARD_SIZE];          /* The Wonder Card, struct WonderCard, built on the PC */
    uint8_t ram_script[RAM_SCRIPT_MAX_SIZE]; /* The script the delivery man runs, built on the PC */
    uint16_t ram_script_size;                /* How many bytes of ram_script are used */
    bool loaded;                             /* Is there a gift in this buffer at all */
} gift_t;

#define POKEMON_SIZE 100 /* Size of struct Pokemon, 80 bytes of box data then the party stats */

/** @brief The Pokemon the station offers on the Union Room Trading Board, see P begin, P mon and P commit in console_commands.h */
typedef struct {
    char name[GIFT_NAME_LENGTH];   /* What the status line and the log call it */
    uint8_t pokemon[POKEMON_SIZE]; /* struct Pokemon, encrypted and checksummed on the PC */
    uint16_t species;              /* Species shown on the Trading Board */
    uint8_t level;                 /* Level shown on the Trading Board */
    uint8_t wanted_type;           /* The type the GBA has to give in return */
    bool loaded;                   /* Is there an offer in this buffer at all */
} offer_t;

/** @brief Who the station is in the Union Room. The name on the Trading Board, on the trainer card and in the trade */
typedef struct {
    uint8_t name[8];     /* Gen 3 text, 7 characters and a terminator */
    uint16_t trainer_id; /* The ID number players see */
    uint16_t secret_id;  /* The hidden half of the trainer id */
    uint8_t gender;      /* 0 male 1 female, decides which avatar the room shows */
} union_room_trainer_t;

/** @brief Which of the two beacons the GBA joined */
typedef enum {
    SESSION_NONE,         /* No GBA has joined since the last reset pulse */
    SESSION_MYSTERY_GIFT, /* The Mystery Gift beacon, the server hands out the gift */
    SESSION_TRADE         /* The Union Room beacon, the GBA picked the station's offer on the Trading Board */
} session_kind_t;

/** @brief What the status LED and the companion show */
typedef enum {
    STATION_UNARMED,    /* No gift and no offer loaded, both beacons are off the air so FireRed finds nothing */
    STATION_ARMED,      /* A gift or an offer is loaded and its beacon is out */
    STATION_DELIVERING, /* A GBA has joined, the server or the trade is running */
    STATION_DELIVERED   /* The card or the trade is saved on the GBA. The next reset pulse ends the session */
} station_phase_t;


/* One NI transfer from the parent (rfu_NI_setSendData in librfu). Here it only carries the one byte join verdict */
typedef struct {
    bool active;          /* True while the transfer is running */
    uint8_t comm_state;   /* The subframe being sent. LCOM_NI_START, LCOM_NI, LCOM_NI_END, then one LCOM_NULL */
    uint8_t sequence;     /* The sequence number (n in librfu) of window slot 0 */
    uint8_t payload_size; /* Bytes per subframe after the 3 byte header */
    uint8_t info[7];      /* What the START subframes carry. dataType, payloadSize (u16) and dataSize (u32) */
    uint8_t data[8];      /* The data to send */
    uint8_t data_size;    /* How many bytes of data there are */
    int16_t remaining;    /* Bytes of info or data the child has not acknowledged yet */
    uint8_t offset;       /* Where the next payload starts in info[] or data[] */
} ni_transfer_t;

/* One block on its way to the child, sent the way a parent's link.c sends it */
typedef struct {
    const uint8_t *data;  /* The bytes to send */
    uint16_t size;        /* How many bytes there are */
    uint8_t pieces;       /* How many 12 byte pieces that makes */
    uint8_t packets_sent; /* Packets sent so far. 3 SEND_BLOCK_INITs, the pieces, then a gap */
    bool active;          /* True while the block is going out */
} outgoing_block_t;

/* One Mystery Gift message on its way to the child (mystery_gift_link.c). A 6 byte header block, then 252 byte blocks */
typedef struct {
    uint8_t header[6];      /* Ident, CRC-16 and size */
    const uint8_t *data;    /* The message */
    uint16_t size, offset;  /* Its size, and where the next block starts in it */
    outgoing_block_t block; /* The block going out now */
    bool active;            /* True while the message is going out */
} outgoing_message_t;

/* The child's blocks and messages coming in */
typedef struct {
    uint8_t block[252];                   /* The block being received */
    uint8_t pieces;                       /* How many pieces the block has */
    uint32_t pieces_received;             /* One bit per piece received */
    bool receiving_block;                 /* True while a block is coming in */
    uint8_t message[MG_LINK_BUFFER_SIZE]; /* The Mystery Gift message being put together from the blocks */
    uint16_t ident, crc, size, received;  /* The message's header, and how many of its bytes have come in */
    bool header_received;                 /* True once the message's header block has come in */
    uint16_t last_complete_ident;         /* Ident of the last whole message, 0 once the server has dealt with it */
} incoming_messages_t;

/* The steps of the Mystery Gift server. It follows gMysteryGiftServerScript_SendWonderCard for a client with no card yet */
enum {
    SERVER_WAITING_FOR_STANDBY,      /* Waiting for the GBA's standby */
    SERVER_SENDING_GAME_DATA_SCRIPT, /* Sending the client script that asks for the GBA's game data */
    SERVER_WAITING_FOR_GAME_DATA,    /* Waiting for the game data */
    SERVER_SENDING_SAVE_CARD_SCRIPT, /* Sending the client script that saves the card and the RAM script */
    SERVER_SENDING_CARD,             /* Sending the Wonder Card */
    SERVER_SENDING_RAM_SCRIPT,       /* Sending the RAM script */
    SERVER_WAITING_FOR_READY_END,    /* Waiting for the GBA to say it has finished */
    SERVER_DONE                      /* The gift is delivered */
};

typedef struct {
    uint8_t step;               /* One of the steps above */
    uint8_t packets_to_wait;    /* A pause before the next step, in packets */
    outgoing_message_t message; /* The message going out now */
} mystery_gift_server_t;

#define TRAINER_CARD_BLOCK_SIZE 100 /* What BLOCK_REQ_SIZE_100 asks for, struct TrainerCard and the Wonder Card flag id */
#define MAIL_SIZE               36  /* sizeof(struct Mail) on the GBA, 34 bytes of fields padded to a multiple of 4 */
#define MAIL_BLOCK_SIZE         220 /* MAIL_SIZE * PARTY_SIZE + 4, what Task_StartUnionRoomTrade sends */
#define FINISH_BLOCK_SIZE       20  /* Size of sTradeAnim->linkData in trade_scene.c */

/** @brief The Union Room trade, parent side. The steps are in trade_board.h */
typedef struct {
    uint8_t step;                          /* How far the trade has got */
    uint8_t packets_to_wait;               /* A pause before the next step, in packets */
    outgoing_block_t block;                /* The station's card, Pokemon, mail or confirm on its way to the GBA */
    uint8_t blocks_started;                /* The GBA's blocks come in order. Player block, card, Pokemon, mail, finish */
    uint8_t blocks_received;               /* How many of them have arrived whole */
    uint8_t answer;                        /* The reply to the GBA's activity request, ACTIVITY_ACCEPT or ACTIVITY_DECLINE + IN_UNION_ROOM */
    uint8_t answer_repeats;                /* How many more packets carry the answer */
    uint8_t step_after_answer;             /* The step to go to once the answer has gone */
    uint16_t their_species;                /* The species the GBA's request says it gives */
    uint8_t their_level;                   /* And its level */
    uint8_t card[TRAINER_CARD_BLOCK_SIZE]; /* The station's blocks, kept here while they go out */
    uint8_t mail[MAIL_BLOCK_SIZE];
    uint8_t finish[FINISH_BLOCK_SIZE];
    uint8_t their_pokemon[POKEMON_SIZE];   /* The Pokemon the GBA gave, for the PC companion */
    bool their_pokemon_ready;              /* Set when it arrives, cleared once the main loop has printed it */
} trade_board_t;

typedef struct {
    radio_t radio;                  /* The functions the adapter calls */
    station_config_t config;        /* The settings given to station_init() */
    uint8_t game_name[13];          /* The station's RfuGameData */
    uint8_t user_name[8];           /* The station's name in Gen 3 text */
    uint32_t beacon_words[6];       /* The Mystery Gift beacon */
    uint32_t trade_beacon_words[6]; /* The station's player in the Union Room, with the offer on the Trading Board */
    bool client_joined;             /* True once a GBA has joined */
    session_kind_t session;         /* Which beacon the GBA joined */

    uint8_t ack_for_child[3];   /* The ack for the child's last data subframe, sent in the station's next frame */
    bool ack_for_child_waiting; /* True while that ack still has to go out */
    ni_transfer_t join_verdict; /* The NI transfer that carries the join verdict */
    bool join_verdict_started;  /* True once the verdict has started going out */

    bool sending_every_frame;                /* The child has joined, the station's packet goes out once a frame */
    bool empty_read_due;                     /* The child's first read after its NULL must hold nothing for it */
    uint32_t last_packet_ms;                 /* Time the station's last packet went out */
    uint16_t packets_sent, packets_received; /* Counted for the heartbeat line in the log */

    uint8_t child_packet[RFU_CHILD_PACKET_SIZE];        /* The child's last packet, echoed once in its player slot */
    uint8_t child_packet_logged[RFU_CHILD_PACKET_SIZE]; /* The last child packet printed in the log, one is only printed when it changes */
    bool child_packet_seen;                             /* True once a packet has come from the child */
    uint8_t child_sequence;                             /* The 3 bit counter in the top bits of the child's command byte */

    uint8_t player_exchange_step;                   /* How far Task_PlayerExchange has got, parent side */
    uint8_t player_block[204];                      /* The station's LinkPlayerBlock, 200 bytes sent 12 a packet */
    uint8_t one_off_command[RFU_CHILD_PACKET_SIZE]; /* The station's reply to a standby or close request */
    uint8_t one_off_command_repeats;                /* How many more packets carry that reply */
    uint8_t standby_count;                          /* Kept in step with the child (resendExitStandbyCount in link_rfu_2.c) */

    incoming_messages_t from_child; /* Blocks and messages coming in from the child */
    mystery_gift_server_t server;   /* The Mystery Gift server */
    trade_board_t trade;            /* The Union Room trade, when the GBA joined the trade beacon */

    /** The gift */
    gift_t gift;      /* What the station hands out */
    gift_t next_gift; /* Uploaded while a session runs, takes over at the next reset pulse */
    bool stay_armed;  /* Keep the gift after a delivery. When off it is one card per upload */

    /** The offer */
    offer_t offer;                /* What the station has on the Trading Board */
    offer_t next_offer;           /* Uploaded while a session runs, takes over at the next reset pulse */
    bool stay_on_board;           /* Keep the offer after a trade. When off it is one trade per upload */
    union_room_trainer_t trainer; /* Who the station is in the Union Room */
} station_t;

void station_default_config(station_config_t *config);                     /* Fill in the default settings */
radio_t *station_init(station_t *station, const station_config_t *config); /* Set up the station, returns the radio the adapter uses */

station_phase_t station_phase(const station_t *station);  /* Unarmed, armed, delivering or delivered */
const char *station_phase_name(station_phase_t phase);    /* Name of a phase for the status line */
const char *station_session_name(session_kind_t session); /* Name of a session for the status line */

/* Uploading a gift. It goes into next_gift. Commit arms it at once when no session is running (true), otherwise it waits (false) */
void station_gift_begin(station_t *station, const char *name, uint16_t ram_script_size);
bool station_gift_write(station_t *station, bool to_script, uint16_t offset, const uint8_t *bytes, uint16_t count);
bool station_gift_commit(station_t *station);
void station_gift_drop(station_t *station);

/* Uploading an offer works the same. It goes into next_offer, commit puts it on the board or keeps it for the next session */
void station_offer_begin(station_t *station, const char *name, uint16_t species, uint8_t level, uint8_t wanted_type);
bool station_offer_write(station_t *station, uint16_t offset, const uint8_t *bytes, uint16_t count);
bool station_offer_commit(station_t *station);
void station_offer_drop(station_t *station);
void station_set_trainer(station_t *station, const char *name, uint16_t trainer_id, uint16_t secret_id, uint8_t gender);

/* The station's blocks to the child, shared by the Mystery Gift server and trade_board.c */
void outgoing_block_start(outgoing_block_t *block, const uint8_t *data, uint16_t size);
bool outgoing_block_next_packet(outgoing_block_t *block, uint8_t *slot0);

#endif

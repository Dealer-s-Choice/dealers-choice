/*
 net.h
 https://github.com/Dealer-s-Choice/dealers_choice

 MIT License

 Copyright (c) 2025,2026 Andy Alt

 Permission is hereby granted, free of charge, to any person obtaining a copy
 of this software and associated documentation files (the "Software"), to deal
 in the Software without restriction, including without limitation the rights
 to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 copies of the Software, and to permit persons to whom the Software is
 furnished to do so, subject to the following conditions:

 The above copyright notice and this permission notice shall be included in all
 copies or substantial portions of the Software.

 THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 SOFTWARE.

*/

#ifndef __NET_H
#define __NET_H

#include "tcpme/tcpme.h"

#include "dc_protocol.pb-c.h"
#include "globals.h"
#include "types.h"

#define NONCE_SIZE 32
#define HASH_SIZE 32 /* SHA-256 output size, matches crypto_hash_sha256_BYTES */

#ifndef MAX_HAND_SIZE
#define MAX_HAND_SIZE 9
#endif

#define GAME_PROTOCOL_MAGIC "DCPROTO"
#define GAME_PROTOCOL_VERSION 11

/* Flags sent in GameProtocolHeader_t.flags */
/* A bot started by the server. It sends the token it was given (see bots.h) as
 * its reconnect claim, and after the token exchange only its nick. */
#define PROTO_FLAG_BOT 0x01
/* A registry health-check: the connector only verifies the server speaks the
 * DC protocol, then disconnects. The server completes the handshake without
 * allocating a slot or expecting a join (#33). */
#define PROTO_FLAG_PROBE 0x02

/* Cap blocking socket I/O (recv/send) so a stalled or half-dead peer can't
 * wedge a connection; a timeout returns -1 and is handled as a disconnect. */
#define SOCKET_IO_TIMEOUT_MS 30000

/* How long to wait for each address of a server to answer. */
#define CONNECT_TIMEOUT_MS 5000

#ifdef _MSC_VER
#pragma pack(push, 1)
#endif

typedef struct {
  char magic[sizeof(GAME_PROTOCOL_MAGIC)];
  uint16_t version; // Network byte order
  uint8_t flags;
}
#ifdef _MSC_VER
GameProtocolHeader_t;
#pragma pack(pop)
#else
__attribute__((packed)) GameProtocolHeader_t;
#endif

/* The server answers the protocol header with one of these bytes, and the
 * reconnect token with JOIN_REPLY_OK or JOIN_REPLY_REFUSED. After the first
 * JOIN_REPLY_OK comes the server's id (4 bytes), except for a probe. After
 * JOIN_REPLY_REFUSED comes one MSG_CLOSE_REASON frame, then the close. This
 * byte is needed because the join is a fixed-order byte stream: without it the
 * client could not tell a frame from a token. */
#define JOIN_REPLY_OK 0
#define JOIN_REPLY_VERSION_MISMATCH 1
#define JOIN_REPLY_REFUSED 2

#define OPCODE_SIZE sizeof(uint16_t)
#define LENGTH_PREFIX_SIZE sizeof(uint32_t)

/* Wire opcodes. Values are frozen (part of GAME_PROTOCOL_VERSION) — never
 * change them; only append new ones. */
typedef enum {
  MSG_GAME_SELECT = 0x0001,   // Player_t chooses a game variant
  MSG_PLAYER_ACTION = 0x0002, // Player_t bets, folds, etc.
  MSG_PING_BROADCAST = 0x0003,
  MSG_PING_REQUEST = 0x0004,
  MSG_PING_RESPONSE = 0x0005,
  MSG_DEAL_CARDS = 0x0006,   // Cards sent to player
  MSG_DRAW_REQUEST = 0x0007, // Player_t discards cards for draw
  MSG_DRAW_PROMPT = 0x0009,
  MSG_STATUS_MESSAGE = 0x000A, // [status:1][hand_rank:1][amount:4 BE][nick], see EStatus_t
  MSG_NEW_HAND = 0x000B,
  MSG_BET_CHECK_FOLD = 0x000C,
  MSG_CALL_RAISE_FOLD = 0x000D,
  MSG_TURN_ID = 0x000E,
  MSG_KICK_PLAYER = 0x000F, // Admin kicks a player
  MSG_BAN_PLAYER = 0x0010,  // Admin bans a player by IP
  // Bring-in round opcodes: Complete = raise to the full small bet (not a full raise).
  MSG_CALL_COMPLETE_FOLD = 0x0011,  // Other players: call bring-in, complete, or fold
  MSG_COMPLETE_CHECK_FOLD = 0x0012, // Bring-in player's second turn: complete or check
  MSG_ACTION_ANNOUNCE = 0x0013,     // A player's action, as a code the client translates (#74)
  MSG_CLOSE_REASON = 0x0014,        // Why the server is about to close: one ECloseReason_t byte
  MSG_ADD_BOT = 0x0015,             // Admin asks for another bot
} EMsgOpcode_t;

/* Why a connection ended or could not be made. */
typedef enum {
  CLOSE_REASON_NONE = 0,
  /* Sent by the server in MSG_CLOSE_REASON. Values are frozen, like the opcodes:
   * only append new ones, below 256, and handle them in close_reason_from_wire(). */
  CLOSE_REASON_SERVER_FULL = 1,
  CLOSE_REASON_BANNED = 2,
  CLOSE_REASON_RATE_LIMIT = 3,       // connected too often in a short time
  CLOSE_REASON_TOO_MANY_FROM_IP = 4, // too many open connections from one address
  CLOSE_REASON_KICKED = 5,           // removed by an admin
  CLOSE_REASON_TIMED_OUT = 6,        // did not act in time, too many times
  /* Worked out by the client. Never sent: they do not fit in the byte. */
  CLOSE_REASON_UNREACHABLE = 256,
  CLOSE_REASON_VERSION_MISMATCH,
  CLOSE_REASON_JOIN_FAILED, // closed before the join was complete, no reason given
  CLOSE_REASON_LOST,        // closed after the join, no reason given
} ECloseReason_t;

/* The part of MSG_STATUS_MESSAGE before the nick. */
#define STATUS_FIXED_SIZE 6

#define DEFAULT_PORT "22777"

typedef enum {
  RECV_ERROR,
  RECV_SUCCESS,
  RECV_NOTHING,
} ERecvStatus_t;

typedef struct {
  tcpme_socket_t sock;
  tcpme_set_t *set;
  ECloseReason_t close_reason;
  uint32_t server_id; /* the same at every address of the server, new when it restarts */
} SocketContext_t;

typedef struct {
  int8_t turn_id;
  bool turn_switch;
  bool do_discard_draw;
  bool has_ace;
  uint8_t n_cards_selected;
  uint32_t selected_amount;
  uint32_t timer_start;
  uint32_t hourglass_rotate_start;
  bool end_game_timer_set;
  bool last_chance_played;
  char server_status_str[LEN_STATUS_STR];
  bool play_coin_sound;
  bool action_announce_pending;
  int8_t action_announce_player;
  int32_t action_announce_verb;
  uint32_t action_announce_amount;
  bool bet_check_fold;
  bool call_raise_fold;
  bool call_complete_fold;
  bool complete_check_fold;
  uint32_t owed;         /* amount needed to call this turn; carried on the action prompt (#60) */
  uint8_t action_prompt; /* number of the last action prompt; sent back with the action */
  unsigned int ping_times[MAX_CLIENTS];
  uint8_t game_type;
  bool deuces_wild;
  const GameChoice_t *game_choice;
} ClientState_t;

struct player_message_builder_t {
  // These types come from the generated protobuf header file
  Player msg;
  Hand hand;
  Card cards[MAX_HAND_SIZE];
  Card *card_ptrs[MAX_HAND_SIZE];
};

uint8_t *serialize_game_state(const GameState_t *src, uint32_t *size_out);
bool deserialize_game_state(const uint8_t *data, uint32_t size, GameState_t *out);

uint8_t *serialize_game_settings(const GameSettings_t *src, size_t *size_out);
GameSettings_t deserialize_game_settings(const uint8_t *data, size_t size);

uint8_t *serialize_hand(const POKEVAL_Hand_9 hand, size_t *size_out);
POKEVAL_Hand_9 deserialize_hand(const uint8_t *data, size_t size);

uint8_t *serialize_player(const Player_t *src, size_t *size_out);
Player_t deserialize_player(const uint8_t *data, size_t size);

int send_all_tcp(tcpme_socket_t sock, const void *data, size_t length);

int recv_all_tcp(tcpme_socket_t sock, void *buf, size_t len);

/* Deadline for reading one in-game frame from a socket select has just reported
 * readable. Distinct from SOCKET_IO_TIMEOUT_MS: readability guarantees a byte,
 * not a whole frame, so an unbounded read here lets one peer hold the
 * single-threaded server for the full I/O timeout (#373). */
#define IN_GAME_FRAME_TIMEOUT_MS 2000

/* recv_all_tcp with that deadline, restoring SOCKET_IO_TIMEOUT_MS afterwards.
 * Use it for every in-game read that follows a readiness check. */
int recv_frame_bounded(tcpme_socket_t sock, void *buf, size_t len);

/* Reconnect-token exchange (#112), both ends of the join handshake.
 *
 * The client sends the token it holds for this server, or all zeros when it has
 * none; the server replies after the nick with the token to present next time.
 * An all-zero token means "no claim" and is never a valid hold, so a stale or
 * unknown one simply falls through to a normal join rather than failing it. */
int send_reconnect_token(tcpme_socket_t sock, const unsigned char token[RECONNECT_TOKEN_LEN]);
int recv_reconnect_token(tcpme_socket_t sock, unsigned char out[RECONNECT_TOKEN_LEN]);
bool reconnect_token_is_zero(const unsigned char token[RECONNECT_TOKEN_LEN]);

/* On MSG_CLOSE_REASON this returns RECV_ERROR, since the connection is over, and
 * puts the reason in socket_context->close_reason. */
ERecvStatus_t recv_game_state(SocketContext_t *socket_context, GameState_t *game_state,
                              ClientState_t *client_state, const int8_t id);

ERecvStatus_t recv_game_settings(tcpme_socket_t client_socket, tcpme_set_t *socket_set,
                                 GameSettings_t *game_settings);

void socket_cleanup(SocketContext_t *socket_context);

int send_message(tcpme_socket_t sock, uint16_t opcode, const uint8_t *payload, size_t payload_len);

/* Returns the server's answer, a JOIN_REPLY_* value, or -1 if there was none. */
int send_protocol_header(tcpme_socket_t sock, uint8_t flags);

/* The reason for a byte received from the server, or CLOSE_REASON_NONE for a
 * value this version does not know. */
ECloseReason_t close_reason_from_wire(uint8_t value);

int authenticate_with_server(tcpme_socket_t sock, const char *password);

/* Joining, in two steps, because the server's id says which token to present.
 *
 * start_session: on a freshly connected socket, allocate its set, send the
 * protocol header with `flags`, and receive out->server_id.
 * claim_seat: exchange reconnect tokens. `token` holds the claim to present (all
 * zeros for none) and receives the one the server issues.
 * open_session: both, for a caller that does not choose the token by server.
 *
 * Password and nick come next, and are the caller's to send. On success `out`
 * owns the socket and set; on failure both are closed and out->close_reason says
 * why. */
bool start_session(tcpme_socket_t sock, uint8_t flags, SocketContext_t *out);
bool claim_seat(SocketContext_t *out, unsigned char token[RECONNECT_TOKEN_LEN]);
bool open_session(tcpme_socket_t sock, uint8_t flags, unsigned char token[RECONNECT_TOKEN_LEN],
                  SocketContext_t *out);

bool bot_connect(const char *host_str, uint16_t port, const char *nick,
                 unsigned char token[RECONNECT_TOKEN_LEN], SocketContext_t *out);

int send_player_action(ClientState_t *client_state, tcpme_socket_t sock, uint8_t action,
                       uint32_t amount);

int send_discards_request_new_cards(tcpme_socket_t sock, const uint8_t *discard_indices,
                                    uint8_t count);

#endif

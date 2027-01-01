/*
 types.h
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

#ifndef __TYPES_H
#define __TYPES_H

#include <pokeval.h>

#include "main.h"
#include "tcpme/tcpme.h"

#define MAX_PLAYERS 5
#define MAX_CLIENTS 5
#define SIZEOF_NICK 15
#define MAX_INPUT_LENGTH 72
#define MAX_BET_AMOUNTS 8

#define LEN_STATUS_STR 100

typedef enum {
  RC_ERR = -1,
  RC_OK = 0,
} EReturnCode_t;

typedef enum {
  CARD_SLOT_UNUSED,
  CARD_SLOT_HOLE,      // face down, private (draw cards, stud down-cards, hole cards)
  CARD_SLOT_FACE_UP,   // face up, private (stud up-cards)
  CARD_SLOT_COMMUNITY, // face up, shared
} CardSlotType_t;

typedef enum {
  FIVE_CARD_DRAW,
  FIVE_CARD_DOUBLE_DRAW,
  FIVE_CARD_TRIPLE_DRAW,
  FIVE_CARD_STUD,
  SIX_CARD_STUD,
  SEVEN_CARD_STUD,
  FIVE_CARD_SHOWDOWN,
  CALIFORNIA_LOWBALL,
  TEXAS_HOLDEM,
  OMAHA,
  SEVEN_CARD_NO_PEEK,
  MAX_CHOICES,
} EMenuOption_t;

typedef struct {
  char nick[SIZEOF_NICK];
  int8_t id;
  POKEVAL_Hand_9 hand;
  int32_t coins;
  bool in; // Used for spectators or when someone has folded
  bool winner;
  bool is_connected;
  bool is_admin;
} Player_t;

typedef struct {
  uint32_t pot;
  int8_t dealer_id;
  int8_t round_opener_id; /* seat that opens the current betting round (-1 = none) */
  bool at_menu;
  uint8_t player_count;
  uint32_t raises_remaining;
  uint32_t prev_bet_amount;
  bool winner_declared;
  bool draw_phase; /* true while a draw round is active (gates discard pre-select) */
  Player_t player[MAX_PLAYERS];
} GameState_t;

/* Who decides whether deuces are wild. Sent to clients: append only. */
typedef enum {
  DEUCES_DEALER, /* the dealer, for each hand */
  DEUCES_OFF,    /* never wild */
  DEUCES_ON,     /* wild in every game that supports it */
} EDeucesRule_t;

typedef struct {
  int8_t client_id;
  uint32_t action_timeout_ms;
  uint32_t end_of_game_timeout_ms;
  uint32_t bet_amounts[MAX_BET_AMOUNTS];
  uint8_t bet_amount_count;
  uint8_t only_game; /* a GameChoice_t game_type; 0 = the dealer may choose any game */
  EDeucesRule_t deuces_rule;
} GameSettings_t;

// A forward declaration
struct ServerConfig_t;
struct ClosingList_t;

/* A connection accepted but not yet through the join handshake; see
 * ArgsBroadcastGameState_t::pending. */
#define MAX_PENDING_CLIENTS 16
/* Handshake reads use this instead of SOCKET_IO_TIMEOUT_MS. Once select says a
 * socket is readable the read itself is still blocking, so a peer that sends a
 * partial frame and then stops holds the loop for this long -- two seconds
 * rather than thirty. */
#define HANDSHAKE_IO_TIMEOUT_MS 2000
/* A parked connection that never becomes readable is dropped after this. */
#define HANDSHAKE_DEADLINE_MS 5000

/* Reconnect with stack (#112). When a player drops, their seat and chip count
 * are held instead of being freed, so a brief network blip -- or a client
 * crash, or quitting and restarting -- does not cost them their stack, and
 * nobody else takes the seat meanwhile.
 *
 * A hold does not expire on a timer. It lasts until the player returns, until
 * a newcomer needs the seat, or until the server stops.
 *
 * The token is an ephemeral PER-SESSION secret, deliberately not an identity:
 * it is minted fresh on every join, means nothing to any other server, and is
 * lost when this process exits. It is a bearer credential, so possession is
 * the whole check -- the stake is one seat's play money, which is why that is
 * an acceptable trade rather than an oversight.
 *
 * Holding without a deadline costs nothing in seat availability: a player who
 * is present always gets a seat, evicting the longest-waiting hold when every
 * seat is taken or held. Nor can it outlive the run -- held[] is storage in
 * run_server, so every hold dies with the process and a token presented to a
 * restarted server is simply unknown.
 *
 * A held seat is neither free nor connected, which is a third state:
 * slot_taken[] stays false so count_active_clients() (and therefore
 * player_count at hand start, and the reported player counts) does not count
 * an absent player, while seat allocation must skip it so the seat is kept. */
#define RECONNECT_TOKEN_LEN 32

typedef struct {
  bool active;
  unsigned char token[RECONNECT_TOKEN_LEN];
  char nick[SIZEOF_NICK];
  int32_t coins;
  uint32_t held_since; /* dc_get_ticks() when the hold began; orders evictions */
} HeldSeat_t;

struct BotProc_t;
struct Bots_t;

typedef struct PendingClient_t {
  tcpme_socket_t sock;
  bool ready_to_join; /* the header and the claim below have been read */
  unsigned char claim[RECONNECT_TOKEN_LEN];
  const struct BotProc_t *bot; /* the bot whose token this was, or NULL */
  uint32_t deadline;           /* dc_get_ticks() value past which the connection is closed */
} PendingClient_t;

typedef struct {
  tcpme_socket_t *clients;
  tcpme_set_t *socket_set;
  GameState_t *game_state;
  // Server-side real (unmasked) card values — never serialized directly.
  // broadcast_game_state derives what each client may see from this array
  // and the card_slot[] configuration, ensuring hole cards are never sent.
  POKEVAL_Hand_9 real_hand[MAX_PLAYERS];
  bool *slot_taken;
  const CliArgs_t *cli_args;
  tcpme_socket_t *server_sock;
  GameSettings_t *game_settings;
  struct ServerConfig_t *config;
  uint8_t game_type;
  Player_t **starting_turn;
  int8_t turn_id;
  bool deuces_wild;
  uint8_t player_timeouts[MAX_PLAYERS];
  char ban_list[64][TCPME_ADDRSTRLEN];
  int ban_count;
  // No-peek: cards flipped face-up per player, used when building visible hands.
  int no_peek_n_flipped[MAX_PLAYERS];
  // LAN discovery responders, serviced between actions so the game stays
  // findable even while a hand is in progress. Optional: set may be NULL. The
  // IPv4 (broadcast) and IPv6 (multicast) sockets share one set; either may be
  // invalid if that family couldn't be opened.
  tcpme_socket_t lan_discovery_sock;
  tcpme_socket_t lan_discovery_sock6;
  tcpme_set_t *lan_discovery_set;
  uint16_t lan_port;
  /* A random id, new for each run of the server. It is in discovery replies, so that
   * a client lists the server once, and in the join, so that a client finds its
   * reconnect token whichever address it used. */
  uint32_t instance_id;
  /* Connections accepted but not yet through the join handshake (#363). They are
   * parked here and not read from until select says data is waiting: the loop is
   * single-threaded, so reading eagerly let one connection that sent nothing
   * stall every other player for the socket timeout. Storage lives in
   * run_server; pending_set holds the same sockets for the readiness check. */
  PendingClient_t *pending;
  int *pending_count;
  tcpme_set_t *pending_set;
  /* Connections that were sent a close reason and are about to be closed.
   * Storage lives in run_server; the type is private to server.c. */
  struct ClosingList_t *closing;
  /* Seats held for dropped players, and the live per-session reconnect token
   * for each seat (#112). Storage lives in run_server. held[i].active means
   * seat i is reserved but empty; session_token[i] is the secret the occupant
   * must present to reclaim it. */
  HeldSeat_t *held;
  unsigned char (*session_token)[RECONNECT_TOKEN_LEN];
  struct Bots_t *bots; /* see bots.h */
} ArgsBroadcastGameState_t;

struct GameChoice_t;
typedef void (*game_func_t)(ArgsBroadcastGameState_t *, Player_t *, DH_Deck *,
                            const struct GameChoice_t *);

typedef struct GameChoice_t {
  const EMenuOption_t g;
  const char *str;
  const uint8_t game_type;
  const game_func_t func;
  const uint8_t hand_size;
  const uint8_t n_betting_rounds, n_draws;
  const uint8_t n_cards_initial_deal;
  const CardSlotType_t card_slot[9];
  const bool deuces_wild_compatible;
} GameChoice_t;

extern const GameChoice_t game_choices[];

#endif

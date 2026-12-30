/*
 game.h
 https://github.com/Dealer-s-Choice/dealers_choice

 MIT License

 Copyright (c) 2025 Andy Alt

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

#ifndef __GAME_H
#define __GAME_H

// #include <SDL2/SDL_mixer.h>
#include <pokeval.h>
#include <stdio.h>
#include <string.h>
#ifndef _MSC_VER
#include <unistd.h>
#endif

#include "config.h"
#include "globals.h"
#include "net.h"
#include "server.h"
#include "translate.h"
#include "types.h"

#define get_next_player(a, b) get_next_player_(a, b, __FILE__, __LINE__)
#define get_next_connected_client(a, b) get_next_connected_client_(a, b, __FILE__, __LINE__)

typedef enum {
  ACTION_INVALID = 0x00,
  ACTION_CHECK = 0x01,
  ACTION_CALL = 0x02,
  ACTION_BET = 0x03,
  ACTION_RAISE = 0x04,
  ACTION_FOLD = 0x05
} EPlayerAction_t;

/* What the server tells the table (MSG_STATUS_MESSAGE) besides player actions.
 * Sent as a code, so that each client words it in its own language. Values are
 * frozen, like the opcodes: only append new ones. */
typedef enum {
  STATUS_WINS = 1,           // amount
  STATUS_WINS_WITH_HAND = 2, // amount, hand_rank
  STATUS_BRINGS_IN = 3,      // amount
  STATUS_OUT_OF_CARDS = 4,
  STATUS_DISCONNECTED = 5,
  STATUS_KICKED = 6,
  STATUS_BANNED = 7,
  STATUS_MADE_ROOM = 8,
  STATUS_ANTED = 9, // amount
} EStatus_t;

/* Write the sentence for a status: in the player's language in the client, and in
 * English in the server's log, because the server never calls setlocale(). An
 * unknown status, or an unknown hand rank, gives an empty string. */
void format_status(char *out, size_t out_size, int status, const char *nick, uint32_t amount,
                   int hand_rank);

/* Past-tense action codes the server broadcasts (MSG_ACTION_ANNOUNCE); the
 * client maps each to a translated string so the server's locale never leaks
 * onto the wire (#74). Wire values are frozen — append only. */
typedef enum {
  ANNOUNCE_NONE = -1,
  ANNOUNCE_CHECKED = 0,
  ANNOUNCE_BET = 1,
  ANNOUNCE_FOLDED = 2,
  ANNOUNCE_CALLED = 3,
  ANNOUNCE_RAISED = 4,
  ANNOUNCE_COMPLETED = 5,
  ANNOUNCE_DREW = 6,
} EActionAnnounce_t;

#define SIZE_MESSAGE_GAME_SELECT 4

typedef struct {
  uint8_t action;
  uint32_t amount; // only used for bet/raise
  uint8_t prompt;  // the action prompt it answers; 0 if the client did not say
  const char *str;
  int verb; // EActionAnnounce_t for the wire announcement; ANNOUNCE_NONE if none
} PlayerActionMsg_t;

typedef struct {
  uint8_t game_type;
  uint8_t deuces_wild;
} GameSelectPayload_t;

const GameChoice_t *find_game_choice_by_type(const uint8_t type);

/* Replace a choice that the server's --game-type and --deuces-wild options do not
 * allow with one that they do. */
void apply_table_rules(const GameSettings_t *settings, uint8_t *game_type, bool *deuces_wild);

int send_game_select(tcpme_socket_t sock, uint8_t game_type, bool deuces_wild);

int send_kick_player(tcpme_socket_t sock, int8_t target_id);
int send_ban_player(tcpme_socket_t sock, int8_t target_id);
int send_add_bot(tcpme_socket_t sock);

bool get_game_select_payload(uint8_t *buffer, const uint32_t size, const int client_id,
                             GameSelectPayload_t *out);

Player_t *get_next_player_(Player_t *players_array, int cur, const char *file, const int line);

Player_t *get_next_connected_client_(Player_t *players_array, int cur, const char *file,
                                     const int line);

void pcg_srand_auto(void);

extern const GameChoice_t game_choices[];

#endif

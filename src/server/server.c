/*
 server.c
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

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <time.h>

#include "bots.h"
#include "dc_config.h"
#include "dc_time.h"
#include "game.h"
#include "globals.h"
#include "lan_discovery.h"
#include "registry.h"
#include "server.h"
#include "server_internal.h"
#include "util.h"

#include <sodium.h>

#define RATE_LIMIT_WINDOW_MS 60000u
#define RATE_LIMIT_CAPACITY 512
typedef struct {
  char ip[TCPME_ADDRSTRLEN];
  uint32_t ticks;
} ConnAttempt_t;

static ConnAttempt_t conn_attempts[RATE_LIMIT_CAPACITY];
static int conn_attempts_count = 0;

/* Same logic as rate_limit_check() below but with `now_ms` injected so the
 * unit test (tests/rate_limit.c) can advance time without sleeping.  Production
 * code calls rate_limit_check() which passes dc_get_ticks(). */
bool dc_rate_limit_check_at(const char *ip_str, uint32_t max_per_minute, uint32_t now_ms) {
  uint32_t now = now_ms;
  int j = 0;
  for (int i = 0; i < conn_attempts_count; i++) {
    if (now - conn_attempts[i].ticks < RATE_LIMIT_WINDOW_MS)
      conn_attempts[j++] = conn_attempts[i];
  }
  conn_attempts_count = j;

  int count = 0;
  for (int i = 0; i < conn_attempts_count; i++) {
    if (strcmp(conn_attempts[i].ip, ip_str) == 0)
      count++;
  }

  if ((uint32_t)count >= max_per_minute)
    return false;

  /* Pick the slot to record this attempt in. Skipping the insert when the table
     was full made the limiter fail OPEN under exactly the load it exists for: an
     IP not already present could never accumulate a count, so it was never
     limited. An IP is blocked once it holds max_per_minute rows, so filling the
     table takes only RATE_LIMIT_CAPACITY / max_per_minute addresses -- about 52
     at the default of 10, trivial for a scanner farm. Evicting the oldest entry
     keeps every IP countable instead. */
  int idx;
  if (conn_attempts_count < RATE_LIMIT_CAPACITY) {
    idx = conn_attempts_count++;
  } else {
    idx = 0;
    for (int i = 1; i < conn_attempts_count; i++) {
      /* Difference, not absolute values: dc_get_ticks() wraps about every 49
         days and the entries can straddle the wrap. */
      if ((int32_t)(conn_attempts[i].ticks - conn_attempts[idx].ticks) < 0)
        idx = i;
    }
  }
  strncpy(conn_attempts[idx].ip, ip_str, TCPME_ADDRSTRLEN - 1);
  conn_attempts[idx].ip[TCPME_ADDRSTRLEN - 1] = '\0';
  conn_attempts[idx].ticks = now;

  return true;
}

/* Clear the in-process rate-limit state.  For tests only; production never
 * needs this because each server invocation starts with empty state. */
void dc_rate_limit_reset(void) { conn_attempts_count = 0; }

static bool rate_limit_check(const char *ip_str, uint32_t max_per_minute) {
  return dc_rate_limit_check_at(ip_str, max_per_minute, dc_get_ticks());
}
#define MAX_WILDS 4

/* How long the lobby must be silent before a hand starts, and the longest to
 * wait for that. */
#define LOBBY_QUIET_MS 1000
#define LOBBY_DISCARD_MAX_MS 3000

/* Network-health diagnostics (#307), all gated behind --verbose via dc_log.
 * Thresholds are tunable; they flag anomalies, not every message. */
#define SLOW_SEND_WARN_MS 200  /* a send blocking this long => client not draining */
#define PING_SPIKE_WARN_MS 500 /* lobby ping above this => flaky/parked link */

static void print_socket_addr(tcpme_socket_t sock) {
  char buf[TCPME_ADDRSTRLEN];
  if (tcpme_get_local_addr(sock, buf, sizeof(buf)))
    printf("%s\n", buf);
}

/* Write a "## YYYY-MM-DD" day header to the game-results log when the local
 * date has changed since the last header (and once at the first call), so a
 * server that runs past midnight groups entries under the right day. */
void maybe_log_day_header(const char *path) {
  if (!path)
    return;
  static int last_ymd = 0;
  time_t t = time(NULL);
  struct tm tm = *localtime(&t);
  int ymd = (tm.tm_year + 1900) * 10000 + (tm.tm_mon + 1) * 100 + tm.tm_mday;
  if (ymd == last_ymd)
    return;
  FILE *fp = fopen(path, "a");
  if (!fp) {
    dc_log(DC_LOG_ERROR, "fopen: %s", strerror(errno));
    return;
  }
  fprintf(fp, "## %04d-%02d-%02d\n\n", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
  fclose(fp);
  last_ymd = ymd;
}

/* Machine-readable showdown log: one JSON object per line. Cards are emitted
 * with numeric face_val (1=Ace low, 11=J, 12=Q, 13=K) and numeric suit, so an
 * external analyzer can independently re-rank the hands and confirm the
 * server's declared winner. Null/back cards are omitted. */
void log_hands_json(const ArgsBroadcastGameState_t *args, const POKEVAL_NeedComparing *cmp,
                    uint8_t pl_count, uint32_t pot, bool by_fold) {
  if (!args->cli_args->server_log_hands_file)
    return;
  FILE *fp = fopen(args->cli_args->server_log_hands_file, "a");
  if (!fp) {
    dc_log(DC_LOG_ERROR, "fopen: %s", strerror(errno));
    return;
  }
  const GameChoice_t *choice = find_game_choice_by_type(args->game_type);
  fprintf(fp, "{\"ts\":%lld", (long long)time(NULL));
  fprintf(fp, ",\"game\":\"%s\"", choice ? choice->str : "?");
  fprintf(fp, ",\"game_type\":%u", (unsigned)args->game_type);
  fprintf(fp, ",\"deuces_wild\":%s", args->deuces_wild ? "true" : "false");
  fprintf(fp, ",\"pot\":%u", pot);
  fprintf(fp, ",\"by_fold\":%s", by_fold ? "true" : "false");

  fprintf(fp, ",\"players\":[");
  for (uint8_t i = 0; i < pl_count; i++) {
    int8_t pid = cmp[i].id;
    const Player_t *p = &args->game_state->player[pid];
    if (i)
      fputc(',', fp);
    fprintf(fp, "{\"id\":%d,\"nick\":\"%s\",\"won\":%s,\"cards\":[", pid, p->nick,
            cmp[i].won ? "true" : "false");
    bool first = true;
    for (int c = 0; c < 9; c++) {
      DH_Card card = cmp[i].hand.card[c];
      if (DH_is_card_null(card))
        continue;
      if (!first)
        fputc(',', fp);
      first = false;
      fprintf(fp, "{\"f\":%d,\"s\":%d,\"slot\":%d}", card.face_val, card.suit,
              choice ? (int)choice->card_slot[c] : -1);
    }
    fputc(']', fp);
    if (cmp[i].won) {
      short rank = args->deuces_wild ? POKEVAL_evaluate_hand_wild(cmp[i].hand_5, DH_CARD_TWO)
                                     : POKEVAL_evaluate_hand(cmp[i].hand_5);
      fprintf(fp, ",\"rank\":\"%s\",\"rank_id\":%d,\"best5\":[", POKEVAL_rank[rank], rank);
      for (int c = 0; c < 5; c++) {
        DH_Card card = cmp[i].hand_5.card[c];
        if (c)
          fputc(',', fp);
        fprintf(fp, "{\"f\":%d,\"s\":%d}", card.face_val, card.suit);
      }
      fputc(']', fp);
    }
    fputc('}', fp);
  }
  fputs("]}\n", fp);
  fclose(fp);
}

/* Variant used when only one player remained (everyone else folded).  No
 * showdown comparison happened, so we log just the surviving player's hand
 * for completeness — the analyzer will skip ranking work for these. */
void log_hands_fold_json(const ArgsBroadcastGameState_t *args, const Player_t *winner,
                         uint32_t pot) {
  if (!args->cli_args->server_log_hands_file)
    return;
  FILE *fp = fopen(args->cli_args->server_log_hands_file, "a");
  if (!fp) {
    dc_log(DC_LOG_ERROR, "fopen: %s", strerror(errno));
    return;
  }
  const GameChoice_t *choice = find_game_choice_by_type(args->game_type);
  fprintf(fp,
          "{\"ts\":%lld,\"game\":\"%s\",\"game_type\":%u,\"deuces_wild\":%s,\"pot\":%u,"
          "\"by_fold\":true,\"players\":[{\"id\":%d,\"nick\":\"%s\",\"won\":true,\"cards\":[",
          (long long)time(NULL), choice ? choice->str : "?", (unsigned)args->game_type,
          args->deuces_wild ? "true" : "false", pot, winner->id, winner->nick);
  bool first = true;
  for (int c = 0; c < 9; c++) {
    DH_Card card = args->real_hand[winner->id].card[c];
    if (DH_is_card_null(card))
      continue;
    if (!first)
      fputc(',', fp);
    first = false;
    fprintf(fp, "{\"f\":%d,\"s\":%d,\"slot\":%d}", card.face_val, card.suit,
            choice ? (int)choice->card_slot[c] : -1);
  }
  fputs("]}]}\n", fp);
  fclose(fp);
}

ServerConfig_t init_game_state(GameState_t *game_state, Path_t *path, const CliArgs_t *cli_args) {
  ServerConfig_t config = get_server_config(path, cli_args);

  const int max_starting_coins = 99999999;
  if (config.starting_coins > max_starting_coins) {
    dc_log(DC_LOG_ERROR, "Error: starting_coins too high (max %d)", max_starting_coins);
    exit(EXIT_FAILURE);
  }

  for (int8_t i = 0; i < MAX_PLAYERS; i++) {
    game_state->player[i] = (Player_t){
        .id = i,
        .is_connected = false,
        .coins = config.starting_coins,
        .in = false,
        .winner = false,
    };
    snprintf(game_state->player[i].nick, sizeof game_state->player[i].nick, "Player %d", i);
  }

  game_state->dealer_id = 0;
  game_state->round_opener_id = -1;
  game_state->at_menu = true;
  game_state->player_count = 0;
  game_state->raises_remaining = 0;
  game_state->prev_bet_amount = 0;
  game_state->winner_declared = false;
  return config;
}

GameSettings_t init_game_settings(const ServerConfig_t *config, const CliArgs_t *cli_args) {
  GameSettings_t game_settings = {
      .action_timeout_ms = config->action_timeout_ms,
      .end_of_game_timeout_ms = (dc_test_mode) ? 500 : config->end_of_game_timeout_ms,
      .bet_amount_count = config->bet_amount_count,
      .only_game = cli_args->only_game,
      .deuces_rule = (EDeucesRule_t)cli_args->deuces_rule,
  };
  memcpy(game_settings.bet_amounts, config->bet_amounts,
         config->bet_amount_count * sizeof(uint32_t));
  return game_settings;
}

// In the future, hands will be sent using functions like this, rather than how it's
// presently done in broadcast_game_state()
int send_new_hand(tcpme_socket_t sock, const POKEVAL_Hand_9 *hand, uint8_t hand_size) {
  if (hand_size == 0 || hand_size > MAX_HAND_SIZE)
    return -1;

  Hand pb_hand = HAND__INIT;
  Card *cards[MAX_HAND_SIZE];

  for (uint8_t i = 0; i < hand_size; ++i) {
    cards[i] = calloc_wrap(sizeof(Card), 1);
    *cards[i] = (Card)CARD__INIT;
    cards[i]->face_val = hand->card[i].face_val;
    cards[i]->suit = hand->card[i].suit;
  }

  pb_hand.n_card = hand_size;
  pb_hand.card = cards;

  size_t packed_size = hand__get_packed_size(&pb_hand);
  uint32_t payload_size = OPCODE_SIZE + (uint32_t)packed_size;
  uint32_t total_size;
  tcpme_put_be32((uint8_t *)&total_size, payload_size);

  uint8_t *buffer = malloc_wrap(LENGTH_PREFIX_SIZE + payload_size);
  memcpy(buffer, &total_size, LENGTH_PREFIX_SIZE);
  buffer[LENGTH_PREFIX_SIZE] = (MSG_NEW_HAND >> 8) & 0xFF;
  buffer[LENGTH_PREFIX_SIZE + 1] = MSG_NEW_HAND & 0xFF;

  hand__pack(&pb_hand, buffer + LENGTH_PREFIX_SIZE + OPCODE_SIZE);

  int result = send_all_tcp(sock, buffer, LENGTH_PREFIX_SIZE + payload_size);

  free(buffer);
  for (uint8_t i = 0; i < hand_size; ++i)
    free(cards[i]);

  return result;
}

void deal_cards_to_players(GameState_t *game_state, DH_Deck *deck, const uint8_t game_type,
                           POKEVAL_Hand_9 *real_hand) {
  Player_t *players_array = game_state->player;
  Player_t *turn = get_next_player(players_array, game_state->dealer_id);
  Player_t *starting_turn = turn;

  const GameChoice_t *choice = find_game_choice_by_type(game_type);
  if (!choice) {
    dc_log(DC_LOG_ERROR, "deal_cards_to_players: unknown game_type 0x%02x", game_type);
    return;
  }

  for (int i = 0; i < MAX_HAND_SIZE; i++) {
    turn = starting_turn;
    do {
      if (i >= choice->n_cards_initial_deal) {
        real_hand[turn->id].card[i] = DH_card_null;
        turn->hand.card[i] = DH_card_null;
      } else {
        real_hand[turn->id].card[i] = DH_deal_top_card(deck);
        if (choice->card_slot[i] == CARD_SLOT_FACE_UP ||
            choice->card_slot[i] == CARD_SLOT_COMMUNITY)
          turn->hand.card[i] = real_hand[turn->id].card[i];
        else
          turn->hand.card[i] = DH_card_back;
      }
      turn = get_next_player(players_array, turn->id);
    } while (turn && turn != starting_turn);
  }
}

// At showdown all hands are revealed — required for winner highlighting and
// consistent with poker rules. Called once before the per-client send loop so
// every client receives the same fully-revealed game state.
static void reveal_all_hands(GameState_t *game_state, const POKEVAL_Hand_9 *real_hand) {
  for (int j = 0; j < MAX_PLAYERS; j++)
    memcpy(&game_state->player[j].hand, &real_hand[j], sizeof(POKEVAL_Hand_9));
}

void broadcast_game_state(ArgsBroadcastGameState_t *args) {
  if (args->game_state->winner_declared && args->game_state->player_count != 1)
    reveal_all_hands(args->game_state, args->real_hand);

  bool mask_opponents = !args->game_state->winner_declared || args->game_state->player_count == 1;
  bool no_peek = (args->game_type == game_choices[SEVEN_CARD_NO_PEEK].game_type);
  const GameChoice_t *choice = find_game_choice_by_type(args->game_type);

  // Before sending, build the public visible hand for each player and substitute
  // it into game_state. This means real card values for hidden slots are derived
  // exclusively from real_hand here — they are never serialized from game_state —
  // so a modified client cannot read undealt or face-down card values from the wire.
  //
  // For no-peek: only cards that have been flipped (n < no_peek_n_flipped[p]) are visible.
  // For all other games: CARD_SLOT_HOLE cards are always hidden; FACE_UP and COMMUNITY
  //   cards are always visible.
  POKEVAL_Hand_9 saved_hands[MAX_PLAYERS];
  if (mask_opponents && choice) {
    for (int p = 0; p < MAX_PLAYERS; p++) {
      saved_hands[p] = args->game_state->player[p].hand;
      for (int k = 0; k < MAX_HAND_SIZE; k++) {
        bool visible;
        if (no_peek)
          visible = k < args->no_peek_n_flipped[p];
        else
          visible = (choice->card_slot[k] == CARD_SLOT_FACE_UP ||
                     choice->card_slot[k] == CARD_SLOT_COMMUNITY);
        if (visible)
          args->game_state->player[p].hand.card[k] = args->real_hand[p].card[k];
        else if (DH_is_card_null(args->real_hand[p].card[k]))
          args->game_state->player[p].hand.card[k] = DH_card_null;
        else
          args->game_state->player[p].hand.card[k] = DH_card_back;
      }
    }
  }

  for (int i = 0; i < MAX_CLIENTS; ++i) {
    if (!tcpme_socket_valid(args->clients[i])) {
      // fprintf(stderr, "skipping %d\n", i);
      continue;
    }

    // Each client additionally receives their own real cards (all slots).
    // No-peek is the exception: players must not see their own unflipped cards,
    // so the masked view built above is used as-is.
    POKEVAL_Hand_9 hand_tmp = {0};
    bool substitute_own_hand = mask_opponents && !no_peek;
    if (substitute_own_hand) {
      memcpy(&hand_tmp, &args->game_state->player[i].hand, sizeof(POKEVAL_Hand_9));
      memcpy(&args->game_state->player[i].hand, &args->real_hand[i], sizeof(POKEVAL_Hand_9));
    }

    uint32_t size = 0;
    uint8_t *data = serialize_game_state(args->game_state, &size);
    if (!data) {
      if (substitute_own_hand)
        memcpy(&args->game_state->player[i].hand, &hand_tmp, sizeof(POKEVAL_Hand_9));
      break;
    }

    if (substitute_own_hand)
      memcpy(&args->game_state->player[i].hand, &hand_tmp, sizeof(POKEVAL_Hand_9));

    uint32_t size_net;
    tcpme_put_be32((uint8_t *)&size_net, (uint32_t)size);

    // fprintf(stderr, "sending to %d\n", i);
    uint32_t send_start = dc_get_ticks();
    if (send_all_tcp(args->clients[i], &size_net, sizeof(size_net)) != 0 ||
        send_all_tcp(args->clients[i], data, size) != 0) {
      dc_log(DC_LOG_WARN, "Failed to send game state to client %d", i);
      /* Remove this client only. Reading the other sockets here would act on
       * old ready flags: a client whose message was already read would be read
       * again, time out, and be removed too. */
      remove_disconnected_player(args, (int8_t)i);
    } else {
      uint32_t send_ms = dc_get_ticks() - send_start;
      if (send_ms >= SLOW_SEND_WARN_MS)
        dc_log(DC_LOG_WARN,
               "slow game-state send to client %d: %ums (client not draining its socket?)", i,
               send_ms);
    }
    free(data);
  }

  if (mask_opponents && choice) {
    for (int p = 0; p < MAX_PLAYERS; p++)
      args->game_state->player[p].hand = saved_hands[p];
  }
}

static void send_game_settings(ArgsBroadcastGameState_t *args, tcpme_socket_t sock) {
  size_t size = 0;
  uint8_t *data = serialize_game_settings(args->game_settings, &size);
  if (!data)
    return;

  uint32_t size_net;
  tcpme_put_be32((uint8_t *)&size_net, (uint32_t)size);

  // fprintf(stderr, "sending to %d\n", i);
  /* If this fails, so does the broadcast that follows, which removes the client. */
  if (send_all_tcp(sock, &size_net, sizeof(size_net)) != 0 || send_all_tcp(sock, data, size) != 0)
    dc_log(DC_LOG_WARN, "Failed to send game settings to client");
  free(data);
}

int send_status_message(tcpme_socket_t sock, const char *msg) {
  size_t msg_len = strlen(msg);
  if (msg_len > LEN_STATUS_STR)
    msg_len = LEN_STATUS_STR;

  return send_message(sock, MSG_STATUS_MESSAGE, (const uint8_t *)msg, msg_len);
}

/* Send the same framed message to every connected client, walking the seat ring
 * from the current turn. */
static void broadcast_framed(const ArgsBroadcastGameState_t *args, uint16_t opcode,
                             const uint8_t *payload, size_t len) {
  if (count_active_clients(args->slot_taken) == 0)
    return;
  int8_t pl_idx = args->turn_id;
  Player_t *recipient = &args->game_state->player[pl_idx];
  if (!recipient->is_connected)
    recipient = get_next_connected_client(args->game_state->player, pl_idx);
  Player_t *start = recipient;

  do {
    pl_idx = recipient->id;
    tcpme_socket_t sock = args->clients[pl_idx];
    if (tcpme_socket_valid(sock) && send_message(sock, opcode, payload, len) < 0)
      dc_log(DC_LOG_WARN, "[broadcast_framed] Failed to send opcode 0x%04X to client %d", opcode,
              pl_idx);

    recipient = get_next_connected_client(args->game_state->player, pl_idx);
  } while (recipient && recipient != start);
}

void broadcast_action_announce(const ArgsBroadcastGameState_t *args, int8_t player_id, int verb,
                              uint32_t amount) {
  ActionAnnounce msg = ACTION_ANNOUNCE__INIT;
  msg.player_id = player_id;
  msg.verb = verb;
  msg.amount = amount;

  uint8_t buf[32];
  size_t len = action_announce__get_packed_size(&msg);
  action_announce__pack(&msg, buf);

  broadcast_framed(args, MSG_ACTION_ANNOUNCE, buf, len);
}

void broadcast_status_message(const ArgsBroadcastGameState_t *args, const char *msg) {
  size_t len = strlen(msg);
  if (len > LEN_STATUS_STR)
    len = LEN_STATUS_STR;
  broadcast_framed(args, MSG_STATUS_MESSAGE, (const uint8_t *)msg, len);
}

void broadcast_game_type(const ArgsBroadcastGameState_t *args) {
  GameSelectPayload_t payload = {args->game_type, args->deuces_wild ? (uint8_t)1 : (uint8_t)0};
  broadcast_framed(args, MSG_GAME_SELECT, (const uint8_t *)&payload, sizeof(payload));
}

static int send_turn_id(tcpme_socket_t sock, const int8_t turn_id) {
  uint8_t payload = (uint8_t)turn_id;
  return send_message(sock, MSG_TURN_ID, &payload, sizeof(payload));
}

void broadcast_turn_id(const ArgsBroadcastGameState_t *args) {
  for (int i = 0; i < MAX_CLIENTS; i++) {
    if (!tcpme_socket_valid(args->clients[i]))
      continue;

    tcpme_socket_t sock = args->clients[i];
    if (send_turn_id(sock, args->turn_id) < 0) {
      dc_log(DC_LOG_WARN, "[broadcast_turn_id] Failed to send to client %d", i);
    }
  }
}

/*
 * Read one message from the turn player's socket and classify it.
 *
 * Every message has the standard framing, [size:4 BE][opcode:2 BE][payload],
 * where size = 2 + len(payload). The opcode tells the payloads apart:
 *   MSG_PLAYER_ACTION                  [action:1][amount:4 BE][prompt:1]
 *   MSG_KICK_PLAYER / MSG_BAN_PLAYER   [target_id:1]
 *   MSG_ADD_BOT                        (none)
 *   MSG_DRAW_REQUEST                   ignored: the draw has already ended
 *   MSG_GAME_SELECT                    ignored: the game has already started
 */
ETurnMsg_t recv_turn_player_msg(tcpme_socket_t sock, PlayerActionMsg_t *out_action,
                                uint16_t *out_kb_opcode, int8_t *out_target_id) {
  uint32_t size_net = 0;
  if (recv_frame_bounded(sock, &size_net, sizeof(size_net)) <= 0)
    return TURN_MSG_DISCONNECT;

  uint32_t size = tcpme_get_be32((const uint8_t *)&size_net);
  if (size < 2 || size > 16) {
    dc_log(DC_LOG_WARN, "[recv_turn_player_msg] Invalid message size: %u", size);
    return TURN_MSG_DISCONNECT;
  }

  uint8_t buf[16];
  if (recv_frame_bounded(sock, buf, size) <= 0)
    return TURN_MSG_DISCONNECT;

  uint16_t opcode_be;
  memcpy(&opcode_be, buf, sizeof(opcode_be));
  uint16_t opcode = tcpme_get_be16((const uint8_t *)&opcode_be);

  /* Per-frame trace (--debug only; this is the one high-volume site). A
   * framing desync shows up here as the drift happens -- a plausible size
   * followed by an opcode that makes no sense for the phase -- instead of
   * only as its aftermath several frames later (#366, #299 family). */
  dc_log(DC_LOG_DEBUG, "[recv] size=%u opcode=0x%04X", size, opcode);

  /* Reading on here would time out, and that looks like a disconnection. */
  if (opcode == MSG_PING_RESPONSE)
    return TURN_MSG_NONE;
  if (opcode == MSG_DRAW_REQUEST || opcode == MSG_GAME_SELECT) {
    dc_log(DC_LOG_INFO, "Ignored a late %s",
           opcode == MSG_DRAW_REQUEST ? "discard" : "game choice");
    return TURN_MSG_NONE;
  }

  if (opcode == MSG_PLAYER_ACTION) {
    if (size < 7)
      return TURN_MSG_DISCONNECT;
    out_action->action = buf[2];
    out_action->amount = ((uint32_t)buf[3] << 24) | ((uint32_t)buf[4] << 16) |
                         ((uint32_t)buf[5] << 8) | (uint32_t)buf[6];
    out_action->prompt = size > 7 ? buf[7] : 0;
    verbose_printf("Received action %u with amount %" PRIu32 "\n", out_action->action,
                   out_action->amount);
    return TURN_MSG_ACTION;
  }

  if (is_admin_opcode(opcode)) {
    *out_kb_opcode = opcode;
    *out_target_id = size > OPCODE_SIZE ? (int8_t)buf[OPCODE_SIZE] : NO_TARGET;
    return TURN_MSG_ADMIN;
  }

  dc_log(DC_LOG_WARN, "[recv_turn_player_msg] Unrecognised opcode 0x%04X", opcode);
  return TURN_MSG_DISCONNECT;
}

int send_opcode(tcpme_socket_t sock, const uint16_t opcode) {
  return send_message(sock, opcode, NULL, 0);
}

static int send_ping_request(tcpme_socket_t sock) {
  PingRequest req = PING_REQUEST__INIT;
  req.timestamp = dc_get_ticks(); // current server tick

  size_t len = ping_request__get_packed_size(&req);
  uint8_t buf[16]; // ample for one uint32 varint field
  ping_request__pack(&req, buf);

  return send_message(sock, MSG_PING_REQUEST, buf, len);
}

static int broadcast_ping_times(ArgsBroadcastGameState_t *args, const uint32_t ping_times[]) {
  PingBroadcast pb = PING_BROADCAST__INIT;
  PingEntry entries[MAX_CLIENTS];
  PingEntry *entry_ptrs[MAX_CLIENTS];

  size_t count = 0;
  for (int j = 0; j < MAX_CLIENTS; j++) {
    if (!tcpme_socket_valid(args->clients[j]))
      continue;
    ping_entry__init(&entries[count]);
    entries[count].player_id = j;
    entries[count].ping_ms = ping_times[j];
    entry_ptrs[count] = &entries[count];
    count++;
  }

  pb.n_entries = count;
  pb.entries = entry_ptrs;

  size_t len = ping_broadcast__get_packed_size(&pb);
  uint8_t *buf = malloc(len);
  if (!buf)
    return -1;
  ping_broadcast__pack(&pb, buf);

  for (int i = 0; i < MAX_CLIENTS; i++) {
    if (!tcpme_socket_valid(args->clients[i]))
      continue;
    int result = send_message(args->clients[i], MSG_PING_BROADCAST, buf, len);
    if (result < 0) {
      dc_log(DC_LOG_WARN, "[PING] Failed to broadcast to client %d", i);
    }
  }
  free(buf);
  return 0;
}

static void reset_players(GameState_t *game_state) {
  for (int i = 0; i < MAX_PLAYERS; i++) {
    Player_t *player = &game_state->player[i];
    if (!player->is_connected)
      continue;
    player->in = true;
    player->winner = false;
    memset(&player->hand, 0, sizeof(player->hand));
  }
}

/* A connection gets this long to read its close reason and hang up. */
#define CLOSING_DEADLINE_MS 2000

static void closing_remove(ClosingList_t *closing, int idx) {
  tcpme_del_socket(closing->set, closing->conn[idx].sock);
  tcpme_close(closing->conn[idx].sock);
  for (int k = idx; k < closing->count - 1; k++)
    closing->conn[k] = closing->conn[k + 1];
  closing->count--;
}

/* Send the reason, then close the connection without making the loop wait.
 * `joining` is for a connection still in the join handshake, where the client
 * expects a JOIN_REPLY_* byte first.
 *
 * Closing straight after the send would often lose the reason: if the client's
 * own data is still unread here, or arrives later, the close becomes a TCP reset
 * and the client's system may throw away what it had received. So only the
 * sending side is shut down now. service_closing_connections() reads and ignores
 * the rest until the client hangs up or CLOSING_DEADLINE_MS has passed. */
static void close_with_reason(ArgsBroadcastGameState_t *args, tcpme_socket_t sock,
                              ECloseReason_t reason, bool joining) {
  ClosingList_t *closing = args->closing;
  uint8_t msg[1 + LENGTH_PREFIX_SIZE + OPCODE_SIZE + 1];
  size_t len = 0;
  if (joining)
    msg[len++] = JOIN_REPLY_REFUSED;
  tcpme_put_be32(msg + len, OPCODE_SIZE + 1);
  len += LENGTH_PREFIX_SIZE;
  tcpme_put_be16(msg + len, MSG_CLOSE_REASON);
  len += OPCODE_SIZE;
  msg[len++] = (uint8_t)reason;

  /* Non-blocking, and one attempt: a client that does not read its data must
   * not hold up the others. */
  if (tcpme_set_nonblocking(sock, true) != 0 || tcpme_send(sock, msg, (int)len) != (int)len ||
      tcpme_shutdown_send(sock) != 0) {
    tcpme_close(sock);
    return;
  }

  if (closing->count == MAX_CLOSING_CLIENTS)
    closing_remove(closing, 0);
  tcpme_add_socket(closing->set, sock);
  closing->conn[closing->count].sock = sock;
  closing->conn[closing->count].deadline = dc_get_ticks() + CLOSING_DEADLINE_MS;
  closing->count++;
}

static void service_closing_connections(ClosingList_t *closing) {
  if (closing->count == 0)
    return;

  const uint32_t now = dc_get_ticks();
  const bool any_ready = tcpme_check_sockets(closing->set, 0) > 0;
  /* Backwards, because closing_remove compacts the array. */
  for (int i = closing->count - 1; i >= 0; i--) {
    const tcpme_socket_t sock = closing->conn[i].sock;
    char ignored[512];
    const bool hung_up = any_ready && tcpme_socket_ready(closing->set, sock) &&
                         tcpme_recv(sock, ignored, sizeof(ignored)) <= 0;
    if (hung_up || dc_ticks_reached(now, closing->conn[i].deadline))
      closing_remove(closing, i);
  }
}

void remove_disconnected_player(ArgsBroadcastGameState_t *args, const int8_t id) {
  remove_player(args, id, CLOSE_REASON_NONE);
}

void remove_player(ArgsBroadcastGameState_t *args, const int8_t id, const ECloseReason_t reason) {
  Player_t *p = &args->game_state->player[id];
  if (tcpme_del_socket(args->socket_set, args->clients[id]) == -1) {
    fputs(tcpme_get_error(), stderr);
    return;
  }

  const bool is_bot = args->bots->seated[id];
  if (is_bot)
    dc_log(DC_LOG_INFO, "Client %d disconnected (%s with %d coins)", id, p->nick, p->coins);
  else
    dc_log(DC_LOG_INFO, "Client %d disconnected; seat %d held for %s with %d coins", id, id,
           p->nick, p->coins);
  if (reason == CLOSE_REASON_NONE)
    tcpme_close(args->clients[id]);
  else
    close_with_reason(args, args->clients[id], reason, false);
  args->clients[id] = TCPME_INVALID_SOCKET;
  args->slot_taken[id] = false;

  /* Whether this player was actually in the current hand. player_count tracks
   * in-hand players (set at hand start, decremented by handle_fold). A mid-hand
   * joiner spectates with in==false and was never counted, and a folded player
   * was already decremented — decrementing again for either would falsely drop
   * player_count and end the hand for everyone else (observer-quit regression). */
  const bool was_in = p->in;

  /* Hold the seat and the stack for a grace window (#112) rather than handing
     both back immediately: a blip, a crash, or quitting and restarting should
     not cost a player their chips, and the seat must not be taken meanwhile.
     This runs only for an established client: join-time rejections go through
     do_socket_cleanup instead, so there is no need to test for a completed
     join here. kick/ban release the hold right after this returns, since a
     removed player must not be able to reclaim the seat. A bot never comes
     back, so nothing is held for one. */
  if (is_bot) {
    args->bots->seated[id] = false;
  } else {
    HeldSeat_t *h = &args->held[id];
    h->active = true;
    memcpy(h->token, args->session_token[id], RECONNECT_TOKEN_LEN);
    snprintf(h->nick, sizeof h->nick, "%s", p->nick);
    h->coins = p->coins;
    h->held_since = dc_get_ticks();
  }

  // Reset player info
  p->coins = args->config->starting_coins;
  p->winner = false;
  p->in = false;
  p->is_connected = false;

  // If the disconnect happened during a game, not at the menu
  if (args->game_state->player_count > 0) {
    char status_str[LEN_STATUS_STR] = {0};
    snprintf(status_str, sizeof status_str, _("%s disconnected"), p->nick);
    broadcast_status_message(args, status_str);

    if (was_in) {
      args->game_state->player_count--;

      /* Only rotate the turn pointer if play_game is still active — between
       * hands `args->starting_turn` is NULL because its backing storage
       * lives on play_game's (returned) stack frame.  Without this guard
       * we'd dereference dead stack memory (caught by ASan as
       * stack-use-after-return). */
      /* Even when only one player is left: the walks around the table stop on
       * reaching *starting_turn, so it has to be someone they can reach. */
      if (args->starting_turn && *args->starting_turn && args->game_state->player_count > 0)
        if ((*args->starting_turn)->id == id)
          *args->starting_turn = get_next_player(args->game_state->player, id);
    }
  }

  memset(p->nick, 0, sizeof(p->nick));
  broadcast_game_state(args);
}

/* Give a held seat up immediately: the occupant is not coming back to it, or
   the hold has run out. Zeroes the token too so a leaked copy is worthless. */
void release_held_seat(ArgsBroadcastGameState_t *args, int8_t id) {
  if (id < 0 || id >= MAX_CLIENTS)
    return;
  memset(&args->held[id], 0, sizeof(args->held[id]));
  sodium_memzero(args->session_token[id], RECONNECT_TOKEN_LEN);
}

static void kick_player(ArgsBroadcastGameState_t *args, int8_t id) {
  char status_str[LEN_STATUS_STR] = {0};
  snprintf(status_str, sizeof status_str, _("%s was kicked"), args->game_state->player[id].nick);
  /* Before the removal, which broadcasts its own "disconnected" line and the
     resulting game state: the specific reason should lead, and a second full
     state broadcast right after it carries nothing new. */
  broadcast_status_message(args, status_str);
  remove_player(args, id, CLOSE_REASON_KICKED);
  release_held_seat(args, id);
  dc_log(DC_LOG_INFO, "Seat %d released: player was kicked", id);
}

static void ban_player(ArgsBroadcastGameState_t *args, int8_t id) {
  if (args->ban_count < (int)(sizeof(args->ban_list) / sizeof(args->ban_list[0]))) {
    char ip_str[TCPME_ADDRSTRLEN];
    if (tcpme_get_peer_ip(args->clients[id], ip_str, sizeof(ip_str))) {
      snprintf(args->ban_list[args->ban_count], TCPME_ADDRSTRLEN, "%s", ip_str);
      args->ban_count++;
      dc_log(DC_LOG_WARN, "Banned IP: %s", ip_str);
    }
  }
  char status_str[LEN_STATUS_STR] = {0};
  snprintf(status_str, sizeof status_str, _("%s was banned"), args->game_state->player[id].nick);
  broadcast_status_message(args, status_str);
  remove_player(args, id, CLOSE_REASON_BANNED);
  release_held_seat(args, id);
  dc_log(DC_LOG_INFO, "Seat %d released: player was banned", id);
}

bool is_admin_opcode(uint16_t opcode) {
  return opcode == MSG_KICK_PLAYER || opcode == MSG_BAN_PLAYER || opcode == MSG_ADD_BOT;
}

void handle_admin_request(ArgsBroadcastGameState_t *args, int8_t sender, uint16_t opcode,
                          int8_t target_id) {
  if (!args->game_state->player[sender].is_admin)
    return;
  if (opcode == MSG_ADD_BOT) {
    bots_add(args);
    return;
  }
  if (target_id < 0 || target_id >= MAX_CLIENTS || !args->slot_taken[target_id])
    return;
  if (target_id == sender) /* admin can't kick/ban themselves */
    return;

  /* A ban goes by address, and a bot has the address of the server's computer,
   * so banning one would shut out the players there. */
  const bool is_bot = args->bots->seated[target_id];
  if (opcode == MSG_KICK_PLAYER || (is_bot && opcode == MSG_BAN_PLAYER))
    kick_player(args, target_id);
  else if (opcode == MSG_BAN_PLAYER)
    ban_player(args, target_id);
}

/* The largest admin frame payload the loop below accepts; frames claiming more
   are rejected rather than truncated. Only kick/ban ride this path, and both
   carry a single target id. */
#define ADMIN_PAYLOAD_MAX 32

bool handle_disconnections(ArgsBroadcastGameState_t *args) {
  bool someone_disconnected = false;
  for (int8_t i = 0; i < MAX_CLIENTS; i++) {
    if (!args->slot_taken[i])
      continue;
    if (!tcpme_socket_ready(args->socket_set, args->clients[i]))
      continue;

    /* Read the length prefix to determine if this is a disconnect or a message.
       Readability guarantees a byte, not a whole frame, so every read here is
       bounded: a raw tcpme_recv would block for SOCKET_IO_TIMEOUT_MS on a peer
       that sends part of a frame and stops, freezing the single-threaded loop
       for every other player. It also short-reads -- a 2-byte read of this
       4-byte prefix returned r > 0 and was accepted as a complete length. */
    uint32_t len_be;
    int r = recv_frame_bounded(args->clients[i], &len_be, sizeof(len_be));
    if (r <= 0) {
      remove_disconnected_player(args, i);
      someone_disconnected = true;
      continue;
    }

    uint32_t msg_len = tcpme_get_be32((const uint8_t *)&len_be);
    /* Bound by what the payload buffer below actually holds. A larger frame used
       to pass this check and then be read only sizeof(payload) deep, leaving the
       remainder in the stream to be misread as the next frame's length prefix. */
    if (msg_len < OPCODE_SIZE || msg_len > OPCODE_SIZE + ADMIN_PAYLOAD_MAX) {
      remove_disconnected_player(args, i);
      someone_disconnected = true;
      continue;
    }

    uint16_t opcode_be;
    r = recv_frame_bounded(args->clients[i], &opcode_be, sizeof(opcode_be));
    if (r <= 0) {
      remove_disconnected_player(args, i);
      someone_disconnected = true;
      continue;
    }
    uint16_t opcode = tcpme_get_be16((const uint8_t *)&opcode_be);

    uint32_t payload_len = msg_len - OPCODE_SIZE;
    uint8_t payload[ADMIN_PAYLOAD_MAX] = {0};
    if (payload_len > 0) {
      r = recv_frame_bounded(args->clients[i], payload, payload_len);
      if (r <= 0) {
        remove_disconnected_player(args, i);
        someone_disconnected = true;
        continue;
      }
    }

    handle_admin_request(args, i, opcode, payload_len >= 1 ? (int8_t)payload[0] : NO_TARGET);
  }
  return someone_disconnected;
}

uint8_t count_active_clients(const bool *slot_taken) {
  uint8_t count = 0;
  for (uint8_t i = 0; i < MAX_CLIENTS; i++)
    if (slot_taken[i])
      count++;
  return count;
}

static bool reassign_dealer_if_needed(GameState_t *game_state, bool *slot_taken) {
  if (game_state->dealer_id < 0 || !slot_taken[game_state->dealer_id]) {
    for (int8_t i = 0; i < MAX_CLIENTS; i++) {
      if (slot_taken[i]) {
        game_state->dealer_id = i;
        dc_log(DC_LOG_INFO, "Dealer reassigned to client %d", i);
        return true;
      }
    }
    // No clients left — should not happen in this context
    game_state->dealer_id = -1;
    dc_log(DC_LOG_INFO, "No players available to assign as dealer; dealer_id = -1");
  }
  return false;
}

static int8_t get_next_dealer(int8_t current, const bool *slot_taken) {
  for (int8_t i = 1; i <= MAX_CLIENTS; i++) {
    int8_t next = (current + i) % MAX_CLIENTS;
    if (slot_taken[next])
      return next;
  }
  return -1; // No valid dealer
}

static size_t utf8_char_len(const char *s) {
  unsigned char c = (unsigned char)*s;
  if (c < 0x80)
    return 1;
  else if ((c >> 5) == 0x6)
    return 2;
  else if ((c >> 4) == 0xE)
    return 3;
  else if ((c >> 3) == 0x1E)
    return 4;
  return 1; // Invalid or overlong UTF-8; treat as 1 byte
}

static void utf8_truncate(char *dest, const char *src, size_t max_bytes) {
  size_t used = 0;
  while (*src) {
    size_t len = utf8_char_len(src);
    if (used + len > max_bytes - 1) // Ensure space for '\0'
      break;
    memcpy(dest + used, src, len);
    used += len;
    src += len;
  }
  dest[used] = '\0';
}

static void ensure_unique_nick(GameState_t *game_state, Player_t *player, const int slot) {
  const size_t max_len = sizeof(player->nick) - 1;
  const int suffix_limit = 1000;

  char base[sizeof(player->nick)];
  utf8_truncate(base, player->nick, sizeof(player->nick));
  base[max_len] = '\0';

  char candidate[sizeof(player->nick)];
  int suffix = 0;

  while (suffix < suffix_limit) {
    if (suffix == 0) {
      strncpy(candidate, base, sizeof(candidate));
      candidate[sizeof(candidate) - 1] = '\0';
    } else {
      int needed = snprintf(NULL, 0, "_%d", suffix);
      size_t base_limit = max_len - needed;

      utf8_truncate(candidate, base, base_limit + 1);
      snprintf(candidate + strlen(candidate), sizeof(candidate) - strlen(candidate), "_%d", suffix);
    }

    bool unique = true;
    for (int i = 0; i < MAX_PLAYERS; ++i) {
      if (i != slot && strcmp(candidate, game_state->player[i].nick) == 0) {
        unique = false;
        break;
      }
    }

    if (unique) {
      memcpy(player->nick, candidate, sizeof(player->nick));
      return;
    }

    suffix++;
  }

  dc_log(DC_LOG_WARN, "Could not find a unique nickname after %d attempts", suffix_limit);
}

/* So that the log can show where coins went. */
static void log_coins(const GameState_t *game_state) {
  char line[MAX_PLAYERS * (SIZEOF_NICK + 16)] = "";
  size_t len = 0;
  for (int i = 0; i < MAX_PLAYERS; i++) {
    const Player_t *p = &game_state->player[i];
    if (p->is_connected)
      len += (size_t)snprintf(line + len, sizeof line - len, "%s %d, ", p->nick, p->coins);
  }
  dc_log(DC_LOG_INFO, "Coins after the hand: %spot %" PRIu32, line, game_state->pot);
}

static EReturnCode_t init_game(ArgsBroadcastGameState_t *args, DH_Deck *deck) {

  int8_t *dealer_id = &args->game_state->dealer_id;

  verbose_printf("All %d players are ready. Starting game.\n",
                 count_active_clients(args->slot_taken));
  args->game_state->at_menu = false;

  play_game(args, deck);
  log_coins(args->game_state);

  /* play_game stores the turn-rotation pointer in `args->starting_turn`,
   * but the underlying Player_t* lives on play_game's stack frame.  By the
   * time we return here the frame is gone, so any subsequent
   * handle_disconnections call below (which can reach into
   * remove_disconnected_player and dereference args->starting_turn) would
   * read freed stack memory.  ASan catches it as stack-use-after-return.
   * Clear the pointer so the dereference guard in remove_disconnected_player
   * skips the rotation logic that's not meaningful between hands anyway. */
  args->starting_turn = NULL;

  broadcast_game_state(args);

  uint32_t wait_ms = args->game_settings->end_of_game_timeout_ms;
  // uint32_t wait_ms = 2000;
  uint32_t start = dc_get_ticks();
  while (dc_get_ticks() - start < wait_ms) {
    /* Between-hands drain loop: keep accepting/expiring clients until the
     * timeout. The per-call results don't steer anything here -- a LOOP_ERROR
     * from register_new_client just means that one join attempt failed, and
     * the check_sockets count is consumed by handle_disconnections. */
    (void)register_new_client(args);
    (void)tcpme_check_sockets(args->socket_set, 10);
    handle_disconnections(args);
  }

  args->game_state->player_count = 0;
  args->game_state->at_menu = true;

  reset_players(args->game_state);

  // Rotate dealer to next active client
  int8_t next_dealer = get_next_dealer(*dealer_id, args->slot_taken);
  if (next_dealer != -1) {
    *dealer_id = next_dealer;
    broadcast_game_state(args);
    dc_log(DC_LOG_INFO, "Dealer rotated to player %d", next_dealer);
  } else {
    dc_log(DC_LOG_INFO, "No valid dealer found after rotation; dealer_id = -1");
    *dealer_id = -1;
  }
  // broadcast_game_state(args);
  return RC_OK;
}

static int recv_and_validate_protocol_header(tcpme_socket_t sock, uint8_t *flags_out) {
  verbose_puts("Exchanging protocol information...");
  GameProtocolHeader_t hdr = {0};
  if (recv_all_tcp(sock, &hdr, sizeof(hdr)) <= 0) {
    dc_log(DC_LOG_ERROR, "Failed to receive protocol header");
    return -1;
  }

  if (memcmp(hdr.magic, GAME_PROTOCOL_MAGIC, sizeof(hdr.magic)) != 0) {
    dc_log(DC_LOG_WARN, "Protocol magic mismatch: got '%.8s'", hdr.magic);
    return -1;
  }

  uint32_t version = tcpme_get_be16((const uint8_t *)&hdr.version);
  if (version != GAME_PROTOCOL_VERSION) {
    dc_log(DC_LOG_WARN, "Unsupported protocol version: %u", version);
    uint8_t nack = JOIN_REPLY_VERSION_MISMATCH;
    (void)send_all_tcp(sock, &nack, sizeof(nack)); // best-effort; we're closing anyway
    return -1;
  }

  uint8_t ack = JOIN_REPLY_OK;
  if (send_all_tcp(sock, &ack, sizeof(ack)) != 0) {
    dc_log(DC_LOG_ERROR, "Failed to send protocol ACK");
    return -1;
  }

  *flags_out = hdr.flags;
  return 0; // success
}

static void do_socket_cleanup(tcpme_socket_t sock, tcpme_set_t *socket_set, bool *slot_taken,
                              const int slot, Player_t *p, tcpme_socket_t *client_ref) {
  tcpme_del_socket(socket_set, sock);
  tcpme_close(sock);
  if (client_ref)
    *client_ref = TCPME_INVALID_SOCKET;
  slot_taken[slot] = false;
  /* No player_count adjustment here, unlike remove_disconnected_player. Every
   * caller is a join rejection in complete_join_handshake, and a join is only
   * seated with in == true while at_menu, where player_count is 0 — so there is
   * never a count to decrement. That coupling is load-bearing and undocumented
   * elsewhere: a held-but-disconnected slot state (the reconnect work) would
   * break it, and this helper would then need the was_in guard too. */
  /* Debug, not info: the caller that matters (a real disconnect) logs its own
   * line, and this helper also runs on paths that never had a seated player. */
  dc_log(DC_LOG_DEBUG, "slot %d cleared", slot);
  if (p) {
    p->is_connected = false;
    p->in = false;
  }
}

/* Wait for the lobby's traffic (ping responses, mostly) to stop before a hand
 * starts, discarding it, and remove any client that has gone.
 *
 * The wait is capped, so a client that never stops sending cannot hold up the
 * table. A closed socket always polls as ready, so one is taken out of the wait
 * as soon as it is seen; waiting on it would never end. */
static void discard_lobby_traffic(ArgsBroadcastGameState_t *args) {
  tcpme_set_t *waiting = tcpme_alloc_set(MAX_CLIENTS);
  if (!waiting)
    return;
  for (int i = 0; i < MAX_CLIENTS; i++)
    if (tcpme_socket_valid(args->clients[i]))
      tcpme_add_socket(waiting, args->clients[i]);

  bool gone[MAX_CLIENTS] = {false};
  const uint32_t start = dc_get_ticks();
  uint32_t elapsed;
  while ((elapsed = dc_get_ticks() - start) < LOBBY_DISCARD_MAX_MS) {
    const uint32_t left = LOBBY_DISCARD_MAX_MS - elapsed;
    int n_ready = tcpme_check_sockets(waiting, left < LOBBY_QUIET_MS ? left : LOBBY_QUIET_MS);
    if (n_ready == -1)
      dc_log(DC_LOG_ERROR, "tcpme_check_sockets: %s", tcpme_get_error());
    if (n_ready <= 0)
      break;
    for (int i = 0; i < MAX_CLIENTS; i++) {
      char buffer[512];
      if (gone[i] || !tcpme_socket_valid(args->clients[i]) ||
          !tcpme_socket_ready(waiting, args->clients[i]))
        continue;
      if (tcpme_recv(args->clients[i], buffer, sizeof(buffer)) <= 0) {
        gone[i] = true;
        tcpme_del_socket(waiting, args->clients[i]);
      }
    }
  }
  tcpme_free_set(waiting);

  for (int8_t i = 0; i < MAX_CLIENTS; i++)
    if (gone[i] && tcpme_socket_valid(args->clients[i]))
      remove_disconnected_player(args, i);
}

static int send_nonce(tcpme_socket_t sock, unsigned char nonce[NONCE_SIZE]) {
  randombytes_buf(nonce, NONCE_SIZE);
  return send_all_tcp(sock, nonce, NONCE_SIZE);
}

static int verify_client_password(tcpme_socket_t sock, const char *stored_password,
                                  const unsigned char nonce[NONCE_SIZE]) {
  unsigned char client_hash[HASH_SIZE];

  if (recv_all_tcp(sock, client_hash, HASH_SIZE) < 0)
    return -1;

  unsigned char expected_hash[HASH_SIZE];
  crypto_hash_sha256_state state;

  crypto_hash_sha256_init(&state);
  crypto_hash_sha256_update(&state, (const unsigned char *)stored_password,
                            strlen(stored_password));
  crypto_hash_sha256_update(&state, nonce, NONCE_SIZE);
  crypto_hash_sha256_final(&state, expected_hash);

  if (sodium_memcmp(client_hash, expected_hash, HASH_SIZE) == 0)
    return 0;

  return -1;
}

/* Answer one pending LAN discovery query, if any (non-blocking). Called from
 * the lobby (in_progress=false) and between actions during a hand
 * (in_progress=true) so the game stays findable throughout. */
static void service_lan_discovery(ArgsBroadcastGameState_t *args, bool in_progress) {
  if (!args->lan_discovery_set)
    return;
  if (tcpme_check_sockets(args->lan_discovery_set, 0) <= 0)
    return;

  /* Both family sockets share one set; build the advertised info once and answer
   * on whichever has a pending query (IPv4 broadcast and/or IPv6 multicast). */
  LanGameInfo_t info = {0};
  info.tcp_port = args->lan_port;
  info.player_count = count_active_clients(args->slot_taken);
  info.max_players = MAX_CLIENTS;
  info.password_protected = (args->config->password[0] != '\0');
  info.in_progress = in_progress;
  info.instance_id = args->instance_id;
  /* No operator-set name: LAN clients have no registry to assign one, so they
   * fall back to showing the IP. info is {0}, so name stays empty. */

  if (tcpme_socket_valid(args->lan_discovery_sock) &&
      tcpme_socket_ready(args->lan_discovery_set, args->lan_discovery_sock))
    lan_discovery_answer(args->lan_discovery_sock, &info);
  if (tcpme_socket_valid(args->lan_discovery_sock6) &&
      tcpme_socket_ready(args->lan_discovery_set, args->lan_discovery_sock6))
    lan_discovery_answer6(args->lan_discovery_sock6, &info);
}

/* Registry publish policy (DC-owned; tcpme stays generic). */
#define REG_PUB_HEARTBEAT_MS 30000u     /* normal heartbeat interval */
#define REG_PUB_RETRY_FAST_MS 5000u     /* first few retries after a failure */
#define REG_PUB_BACKOFF_MID_MS 120000u  /* after 6 consecutive failures */
#define REG_PUB_BACKOFF_LONG_MS 300000u /* after 12 consecutive failures */
#define REG_PUB_FAST_RETRIES 6          /* fast retries before escalating */
#define REG_PUB_CONNECT_MS 300u         /* bounded connect — won't stall the game */
#define REG_PUB_IO_MS 2000u

/* Announce/heartbeat this server to every configured registry. Non-blocking
 * (bounded connect) and rate-limited so a down/slow registry never stalls
 * gameplay (#33). Cadence: 30s steady-state heartbeat; after a failure, retry
 * fast (every 5s for the first ~6 tries) so the server re-appears within seconds
 * of a registry restart, then back off (2 min after 6 fails, 5 min after 12) so
 * a registry that stays down isn't hammered (#75). */
static void service_registry_publish(ArgsBroadcastGameState_t *args) {
  if (args->cli_args->disable_publish || args->config->registry_count == 0)
    return;
  static uint32_t last_attempt = 0;
  static uint32_t interval = 0; /* 0 => attempt on the first call */
  static int fail_count = 0;
  /* Wall-clock process start, captured on the first publish attempt (which the
   * zero interval forces to be the first register_new_client call, i.e. boot).
   * time(NULL), not dc_get_ticks(): uptime is an absolute instant the client
   * subtracts from its own clock, and must not reset on the monotonic-clock
   * wrap (~49 days) that dc_get_ticks() is subject to. */
  static time_t server_start = 0;
  if (server_start == 0)
    server_start = time(NULL);
  uint32_t now = dc_get_ticks();
  if (interval != 0 && now - last_attempt < interval)
    return;
  last_attempt = now;

  RegistryServer_t info = {0};
  info.tcp_port = args->lan_port;
  info.player_count = count_active_clients(args->slot_taken);
  info.max_players = MAX_CLIENTS;
  info.password_protected = (args->config->password[0] != '\0');
  info.in_progress = !args->game_state->at_menu;
  info.start_time = (uint64_t)server_start;
  /* No operator-set name: the registry assigns the displayed name (Server-NN),
   * so leave info.name empty (info is {0}). */

  bool any_ok = false;
  for (int i = 0; i < args->config->registry_count; i++) {
    /* Prefer IPv4 for the announce: the registry records the announce's source
     * address, and IPv4 is reachable by the most clients (a v6-only listing is
     * dead to a v4-only client). Falls back to IPv6 if there is no v4 route. */
    tcpme_socket_t s = tcpme_connect_timeout_pref4(
        args->config->registry_host[i], args->config->registry_port[i], REG_PUB_CONNECT_MS);
    if (!tcpme_socket_valid(s))
      continue;
    tcpme_set_timeout(s, REG_PUB_IO_MS);
    if (registry_send_announce(s, &info) == 0)
      any_ok = true;
    tcpme_close(s);
  }

  if (any_ok) {
    fail_count = 0;
    interval = REG_PUB_HEARTBEAT_MS;
  } else {
    fail_count++;
    /* Retry fast at first so a registry restart is picked up within seconds,
     * then escalate to longer backoffs if it stays unreachable. */
    interval = (fail_count >= 2 * REG_PUB_FAST_RETRIES) ? REG_PUB_BACKOFF_LONG_MS
               : (fail_count >= REG_PUB_FAST_RETRIES)   ? REG_PUB_BACKOFF_MID_MS
                                                        : REG_PUB_RETRY_FAST_MS;
  }
}

static ELoop_t complete_join_handshake(ArgsBroadcastGameState_t *args,
                                       const PendingClient_t *client);

/* Return true, and say so in the log, if its IP is on the ban list. */
static bool is_banned(const ArgsBroadcastGameState_t *args, tcpme_socket_t sock) {
  char ip_str[TCPME_ADDRSTRLEN] = "";
  tcpme_get_peer_ip(sock, ip_str, sizeof(ip_str));
  for (int b = 0; b < args->ban_count; b++) {
    if (strcmp(args->ban_list[b], ip_str) == 0) {
      dc_log(DC_LOG_WARN, "Rejected connection: banned (from %s)", ip_str);
      return true;
    }
  }
  return false;
}

/* A seat for someone who is joining: one that is neither taken nor held, or else
 * the one that has been held the longest. Returns -1 if there is none. */
static int8_t find_seat(const ArgsBroadcastGameState_t *args) {
  for (int8_t i = 0; i < MAX_CLIENTS; i++)
    if (!args->slot_taken[i] && !args->held[i].active)
      return i;

  /* Every seat is taken or held, and someone is here now wanting to play. A hold
     reserves a seat, it does not owe it: turning away a player who is present
     to keep a seat warm for one who is not is the wrong way round, and on a
     five-seat table two holds would otherwise show the table as full. Absent
     the longest is the best guess at least likely to return. */
  const uint32_t now = dc_get_ticks();
  int8_t oldest = -1;
  for (int8_t i = 0; i < MAX_CLIENTS; i++) {
    /* Ages, not times: dc_get_ticks() wraps about every 49 days. */
    if (args->slot_taken[i])
      continue;
    if (oldest == -1 || now - args->held[i].held_since > now - args->held[oldest].held_since)
      oldest = i;
  }
  return oldest;
}

/* Read the protocol header and the claim of a parked connection. Returns false
 * if it is not to be seated. */
static bool read_join_request(ArgsBroadcastGameState_t *args, PendingClient_t *client) {
  /* A registry verify probe (PROTO_FLAG_PROBE) completes the handshake and
   * disconnects without taking a slot or logging connect/nickname noise -- so it
   * succeeds even when the server is full (#33). */
  uint8_t proto_flags = 0;
  if (recv_and_validate_protocol_header(client->sock, &proto_flags) != 0 ||
      (proto_flags & PROTO_FLAG_PROBE))
    return false;

  uint8_t id[sizeof(args->instance_id)];
  tcpme_put_be32(id, args->instance_id);
  if (send_all_tcp(client->sock, id, sizeof(id)) != 0) {
    dc_log(DC_LOG_WARN, "Failed to send the server's id");
    return false;
  }

  /* The reconnect claim comes before the seat is chosen, because it decides
     WHICH seat: a returning player must get their own back, not the next free
     one. A bot sends its token here. */
  if (recv_reconnect_token(client->sock, client->claim) != 0) {
    dc_log(DC_LOG_WARN, "Failed to receive reconnect token");
    return false;
  }

  if (proto_flags & PROTO_FLAG_BOT) {
    client->bot = bots_take_token(args->bots, client->claim);
    if (!client->bot) {
      char ip_str[TCPME_ADDRSTRLEN] = "";
      tcpme_get_peer_ip(client->sock, ip_str, sizeof(ip_str));
      dc_log(DC_LOG_WARN, "Rejected a bot that this server did not start (from %s)", ip_str);
      return false;
    }
  }
  client->ready_to_join = true;
  return true;
}

/* The held seat that this claim is for, or -1. */
static int8_t find_claimed_seat(const ArgsBroadcastGameState_t *args,
                                const unsigned char claim[RECONNECT_TOKEN_LEN]) {
  if (reconnect_token_is_zero(claim))
    return -1;
  for (int8_t i = 0; i < MAX_CLIENTS; i++)
    /* sodium_memcmp, not memcmp: the comparison is against a secret and must
       not leak how much of it matched via timing. */
    if (args->held[i].active &&
        sodium_memcmp(args->held[i].token, claim, RECONNECT_TOKEN_LEN) == 0)
      return i;
  return -1;
}

/* If the table is full, have a bot leave it for this player. Returns true if one
 * did; the player is then seated on the next pass, not now. The callers in
 * round.c hold on to the player whose turn it is, and must get to see that they
 * left before someone else is in that seat. */
static bool bot_made_room(ArgsBroadcastGameState_t *args, const PendingClient_t *client) {
  /* No claim to check: with a seat held for the client, find_seat() finds one. */
  if (client->bot || find_seat(args) != -1)
    return false;
  const int8_t seat = bots_seat_to_give_up(args);
  if (seat == -1)
    return false;
  char status_str[LEN_STATUS_STR] = {0};
  snprintf(status_str, sizeof status_str, _("%s makes room for a player"),
           args->game_state->player[seat].nick);
  broadcast_status_message(args, status_str);
  remove_disconnected_player(args, seat);
  return true;
}

/* Drop a parked connection and forget it. */
static void pending_remove(ArgsBroadcastGameState_t *args, int idx, bool close_it) {
  tcpme_del_socket(args->pending_set, args->pending[idx].sock);
  if (close_it)
    tcpme_close(args->pending[idx].sock);
  for (int k = idx; k < *args->pending_count - 1; k++)
    args->pending[k] = args->pending[k + 1];
  (*args->pending_count)--;
}

/* Advance any parked connection that has data waiting, and reap the ones that
 * never sent anything. Called once per main-loop pass; the readiness check does
 * not wait, so an idle pending list costs nothing (#363). */
static ELoop_t service_pending_handshakes(ArgsBroadcastGameState_t *args) {
  if (*args->pending_count == 0)
    return LOOP_OK;

  const uint32_t now = dc_get_ticks();
  const bool any_ready = tcpme_check_sockets(args->pending_set, 0) > 0;

  /* Backwards: pending_remove compacts the array, so a forward walk would skip
   * the entry shifted into a removed slot. */
  for (int i = *args->pending_count - 1; i >= 0; i--) {
    PendingClient_t *client = &args->pending[i];
    const tcpme_socket_t sock = client->sock;

    if (!client->ready_to_join && any_ready && tcpme_socket_ready(args->pending_set, sock) &&
        !read_join_request(args, client)) {
      pending_remove(args, i, true);
      continue;
    }

    if (client->ready_to_join) {
      /* The ban may have been made while this connection was parked. */
      if (!client->bot && is_banned(args, sock)) {
        pending_remove(args, i, false);
        close_with_reason(args, sock, CLOSE_REASON_BANNED, true);
        continue;
      }
      if (bot_made_room(args, client))
        return LOOP_OK; /* nobody else may have the seat in this pass either */
      PendingClient_t joining = *client;
      pending_remove(args, i, false); /* ownership passes to the handshake */
      ELoop_t rc = complete_join_handshake(args, &joining);
      sodium_memzero(joining.claim, sizeof(joining.claim));
      if (rc == LOOP_CONTINUE)
        continue; /* handshake closed it itself */
      if (rc != LOOP_OK)
        return rc;
      continue;
    }

    if (dc_ticks_reached(now, client->deadline)) {
      dc_log(DC_LOG_INFO, "Dropping a connection that sent nothing within %d ms",
             HANDSHAKE_DEADLINE_MS);
      pending_remove(args, i, true);
    }
  }
  return LOOP_OK;
}

ELoop_t register_new_client(ArgsBroadcastGameState_t *args) {
  service_lan_discovery(args, true);
  service_registry_publish(args);
  service_closing_connections(args->closing);
  bots_service(args);
  // checks for and accepts incoming connections
  tcpme_socket_t new_client = tcpme_accept(*args->server_sock);
  if (tcpme_socket_valid(new_client)) {
    /* No timeout is set here: the checks below do no I/O, and parking installs
     * the handshake timeout. The gameplay timeout goes on once the client is in. */
    char peer_ip_str[TCPME_ADDRSTRLEN] = "";
    tcpme_get_peer_ip(new_client, peer_ip_str, sizeof(peer_ip_str));

    const bool may_be_bot = bots_expected_from(args->bots, peer_ip_str);
    if (!may_be_bot && is_banned(args, new_client)) {
      close_with_reason(args, new_client, CLOSE_REASON_BANNED, true);
      return LOOP_CONTINUE;
    }

    // Loopback addresses are exempt from rate/connection limits.
    bool is_loopback = (strcmp(peer_ip_str, "127.0.0.1") == 0 || strcmp(peer_ip_str, "::1") == 0);
    if (!is_loopback && !may_be_bot) {
      if (args->config->max_connections_per_minute > 0) {
        if (!rate_limit_check(peer_ip_str, args->config->max_connections_per_minute)) {
          dc_log(DC_LOG_WARN, "Rejected connection: rate limit exceeded (from %s)",
                 peer_ip_str);
          close_with_reason(args, new_client, CLOSE_REASON_RATE_LIMIT, true);
          return LOOP_CONTINUE;
        }
      }
      if (args->config->max_connections_per_ip > 0) {
        uint32_t count = 0;
        for (int i = 0; i < MAX_CLIENTS; i++) {
          if (!args->slot_taken[i] || args->bots->seated[i] ||
              !tcpme_socket_valid(args->clients[i]))
            continue;
          char existing_ip[TCPME_ADDRSTRLEN] = "";
          tcpme_get_peer_ip(args->clients[i], existing_ip, sizeof(existing_ip));
          if (strcmp(existing_ip, peer_ip_str) == 0)
            count++;
        }
        if (count >= args->config->max_connections_per_ip) {
          dc_log(DC_LOG_WARN, "Rejected connection: max_connections_per_ip reached (from %s)",
                 peer_ip_str);
          close_with_reason(args, new_client, CLOSE_REASON_TOO_MANY_FROM_IP, true);
          return LOOP_CONTINUE;
        }
      }
    }

    /* Park it rather than starting the handshake here. Nothing is read until
     * this socket is readable, so a client that connects and sends nothing
     * costs a pending slot instead of freezing the loop (#363). */
    if (*args->pending_count >= MAX_PENDING_CLIENTS) {
      dc_log(DC_LOG_WARN, "Pending handshake list full; rejecting connection from %s", peer_ip_str);
      tcpme_close(new_client);
    } else {
      tcpme_set_timeout(new_client, HANDSHAKE_IO_TIMEOUT_MS);
      tcpme_add_socket(args->pending_set, new_client);
      args->pending[*args->pending_count] = (PendingClient_t){
          .sock = new_client,
          .deadline = dc_get_ticks() + HANDSHAKE_DEADLINE_MS,
      };
      (*args->pending_count)++;
    }
  }

  return service_pending_handshakes(args);
}

/* The rest of the join, after read_join_request(). That is called only once select
 * reports data waiting on the socket, so the first read cannot block on a client
 * that connected and went quiet -- that stalled the whole single-threaded loop
 * for SOCKET_IO_TIMEOUT_MS and froze every other player (#363). The reads within
 * the sequence are still blocking, but the socket carries
 * HANDSHAKE_IO_TIMEOUT_MS, so a peer that sends a partial frame costs seconds
 * rather than half a minute. */
static ELoop_t complete_join_handshake(ArgsBroadcastGameState_t *args,
                                       const PendingClient_t *client) {
  const tcpme_socket_t new_client = client->sock;
  const bool is_bot = client->bot != NULL;

  /* An unknown or expired claim is NOT an error -- the server forgets holds on
     restart, and gives them up when the table is full, so a client presenting a
     stale token must simply join normally rather than be turned away. */
  int8_t slot = is_bot ? -1 : find_claimed_seat(args, client->claim);
  const bool reclaimed = slot != -1;
  if (!reclaimed) {
    slot = find_seat(args);
    /* Apart from the player coming back, this is the only thing that frees a held
       seat, since holds do not expire on a timer. */
    if (slot != -1 && args->held[slot].active) {
      dc_log(DC_LOG_INFO,
             "Seat %d given up early: %s's hold made way for someone who is joining", slot,
             args->held[slot].nick);
      release_held_seat(args, slot);
    }
  }

  if (slot != -1) {
    args->clients[slot] = new_client;
    args->slot_taken[slot] = true;
    tcpme_add_socket(args->socket_set, new_client);

    char peer_addr_str[TCPME_ADDRSTRLEN];
    if (tcpme_get_peer_addr(new_client, peer_addr_str, sizeof(peer_addr_str)))
      dc_log(DC_LOG_INFO, "Client %d connected from %s; slot %d taken", slot, peer_addr_str,
              slot);

    Player_t *slot_id = &(args->game_state->player)[slot];
    slot_id->id = slot;
    slot_id->is_connected = true;
    args->player_timeouts[slot] = 0;
    if (reclaimed) {
      /* Restore the stack before anything can overwrite it. The nick is not
         restored: the client sends its own below, and a player who renamed
         between sessions should keep the new name. */
      slot_id->coins = args->held[slot].coins;
      dc_log(DC_LOG_INFO, "Seat %d reclaimed by %s with %d coins", slot, args->held[slot].nick,
             slot_id->coins);
      release_held_seat(args, slot);
    }
    if (args->game_state->at_menu)
      slot_id->in = true;
    else {
      /* A mid-hand joiner spectates: player_count was fixed at hand start and
         never counted them. Set explicitly rather than relying on the previous
         occupant of this slot having left in == false. */
      slot_id->in = false;
      for (int i = 0; i < MAX_HAND_SIZE; i++)
        args->real_hand[slot].card[i] = DH_card_null;
      memcpy(&args->game_state->player[slot].hand, &args->real_hand[slot],
             sizeof(POKEVAL_Hand_9));
    }

    /* Issue a fresh token for this session, right after the header exchange and
       before anything mode-dependent, so the wire order is identical whether or
       not dc_test_mode skips the password and nick steps below. Minting one per
       join rather than reusing the presented one keeps it single-use: a spent
       token cannot be replayed to take the seat later. */
    randombytes_buf(args->session_token[slot], RECONNECT_TOKEN_LEN);
    const uint8_t reply = JOIN_REPLY_OK;
    if (send_all_tcp(new_client, &reply, sizeof(reply)) != 0 ||
        send_reconnect_token(new_client, args->session_token[slot]) != 0) {
      dc_log(DC_LOG_ERROR, "Failed to send reconnect token");
      do_socket_cleanup(new_client, args->socket_set, args->slot_taken, slot,
                        &args->game_state->player[slot], &args->clients[slot]);
      return LOOP_CONTINUE;
    }

    Player_t *player = &(args->game_state->player)[slot];
    /* In test mode all clients are granted admin so that kick/ban
     * functionality can be exercised from any position in the test suite. */
    player->is_admin = dc_test_mode && !is_bot;

    if (!dc_test_mode && !is_bot) {
      const char *password = args->config->password;

      unsigned char nonce[NONCE_SIZE];
      if (send_nonce(new_client, nonce) < 0) {
        dc_log(DC_LOG_ERROR, "Failed to send nonce");
        return -1;
      }

      int auth_ok = (verify_client_password(new_client, password, nonce) == 0 && *password);

      if (auth_ok) {
        puts("Client authenticated!");
        player->is_admin = true;
      }
    }

    if (!dc_test_mode || is_bot) {
      int16_t net_len;

      // Step 1: Recv the size first (must happen before interpreting it)
      if (recv_all_tcp(new_client, &net_len, sizeof(net_len)) <= 0) {
        // Handle error: client disconnected or invalid
        dc_log(DC_LOG_ERROR, "Failed to receive nickname length.");
        do_socket_cleanup(new_client, args->socket_set, args->slot_taken, slot, player,
                          &args->clients[slot]);
        return LOOP_CONTINUE;
      }

      // Step 2: Now convert
      uint16_t len = tcpme_get_be16((const uint8_t *)&net_len);

      // Step 3: Validate length
      if (len == 0) {
        dc_log(DC_LOG_WARN, "Invalid nickname length: %d", len);
        do_socket_cleanup(new_client, args->socket_set, args->slot_taken, slot, player,
                          &args->clients[slot]);
        return LOOP_CONTINUE;
      }
      if (len >= sizeof(player->nick))
        len = (uint16_t)(sizeof(player->nick) - 1);

      // Step 4: Read nickname
      memset(player->nick, 0, sizeof(player->nick));
      if (recv_all_tcp(new_client, player->nick, len) != (int)len) {
        dc_log(DC_LOG_ERROR, "Failed to receive nickname.");
        do_socket_cleanup(new_client, args->socket_set, args->slot_taken, slot, player,
                          &args->clients[slot]);
        return LOOP_CONTINUE;
      }

      // Step 5: Null terminate
      player->nick[len] = '\0';
      verbose_printf("received nick: %s\n", player->nick);
      ensure_unique_nick(args->game_state, player, slot);
    }

    args->bots->seated[slot] = is_bot;

    /* The handshake timeout was deliberately short; in-game reads get the normal
     * one back, or a slow-but-legitimate client would be dropped mid-game. */
    tcpme_set_timeout(new_client, SOCKET_IO_TIMEOUT_MS);

    args->game_settings->client_id = slot;
    send_game_settings(args, new_client);
    broadcast_game_state(args);

    /* A client joining a running game missed the MSG_GAME_SELECT that was
     * broadcast at game-select time, so its game-name / deuces-wild
     * indicators stay blank. Send the current selection to just this
     * client; its existing MSG_GAME_SELECT handler populates both (#223). */
    if (!args->game_state->at_menu) {
      if (send_game_select(new_client, args->game_type, args->deuces_wild) < 0)
        dc_log(DC_LOG_ERROR, "[register_new_client] Failed to send game type to client %d", slot);
    }
  } else {
    printf("Server full. Rejecting connection.\n");
    close_with_reason(args, new_client, CLOSE_REASON_SERVER_FULL, true);
  }
  return LOOP_OK;
}


int run_server(const CliArgs_t *cli_args, Path_t *path) {
  GameState_t game_state = {0};
  ServerConfig_t config = init_game_state(&game_state, path, cli_args);
  GameSettings_t game_settings = init_game_settings(&config, cli_args);
  game_state.pot = 0;

  if (tcpme_init() != 0) {
    dc_log(DC_LOG_ERROR, "tcpme init failed: %s", tcpme_get_error());
    return 1;
  }

  char *host = config.bind_address;
  if (!cli_args->bind_address) {
    host = config.bind_address;
    if (strcmp(config.bind_address, "NULL") == 0)
      host = NULL;
  } else
    host = (char *)cli_args->bind_address;
  verbose_printf("Binding to: %s\n", (host) ? host : "(all interfaces)");
  uint16_t port = (cli_args->port != 0) ? cli_args->port : config.port;

  tcpme_socket_t server = tcpme_listen(host, port);
  if (!tcpme_socket_valid(server)) {
    dc_log(DC_LOG_ERROR, "tcpme_listen: %s", tcpme_get_error());
    tcpme_quit();
    return 1;
  }

  /* bind_address can be a name, and bots_expected_from() compares addresses. */
  char bound_ip[TCPME_ADDRSTRLEN];
  Bots_t bots;
  bots_init(&bots, host && tcpme_get_local_ip(server, bound_ip, sizeof(bound_ip)) ? bound_ip : NULL,
            port, config.bots);

  printf("Server listening on ");
  print_socket_addr(server);

  /* LAN discovery: answer queries so clients on the same network can find this
   * game without a registry server. Two responders share one select set: IPv4
   * (limited broadcast) and IPv6 (link-local multicast). Each is optional — if a
   * family's socket can't be opened (port in use, no IPv6), that family is simply
   * disabled and the game still runs. */
  /* Off via server.conf (lan_discovery=no) or --disable-lan-discovery /
   * DC_DISABLE_LAN_DISCOVERY. Left on, a test server would answer discovery
   * probes on the tester's real LAN. */
  const bool lan_discovery_on = config.lan_discovery && !cli_args->disable_lan_discovery;
  tcpme_socket_t discovery_sock =
      lan_discovery_on ? lan_discovery_open_responder(config.lan_discovery_port) : TCPME_INVALID_SOCKET;
  tcpme_socket_t discovery_sock6 =
      lan_discovery_on ? lan_discovery_open_responder6(config.lan_discovery_port)
                       : TCPME_INVALID_SOCKET;
  tcpme_set_t *discovery_set = NULL;
  if (tcpme_socket_valid(discovery_sock) || tcpme_socket_valid(discovery_sock6)) {
    discovery_set = tcpme_alloc_set(2);
    if (discovery_set) {
      if (tcpme_socket_valid(discovery_sock))
        tcpme_add_socket(discovery_set, discovery_sock);
      if (tcpme_socket_valid(discovery_sock6))
        tcpme_add_socket(discovery_set, discovery_sock6);
    }
  } else {
    dc_log(DC_LOG_ERROR, "LAN discovery disabled: %s", tcpme_get_error());
  }

  tcpme_socket_t clients[MAX_CLIENTS];
  for (int i = 0; i < MAX_CLIENTS; i++)
    clients[i] = TCPME_INVALID_SOCKET;
  /* Connections accepted but not yet through the handshake (#363). */
  PendingClient_t pending[MAX_PENDING_CLIENTS] = {0};
  int pending_count = 0;
  tcpme_set_t *pending_set = tcpme_alloc_set(MAX_PENDING_CLIENTS);
  ClosingList_t closing = {.set = tcpme_alloc_set(MAX_CLOSING_CLIENTS)};

  tcpme_set_t *socket_set = tcpme_alloc_set(MAX_CLIENTS + 1);
  if (!socket_set) {
    dc_log(DC_LOG_ERROR, "Failed to allocate socket set: %s", tcpme_get_error());
    /* The LAN-discovery set + sockets were opened just above; free them too so
       this early exit doesn't leak them. */
    if (discovery_set)
      tcpme_free_set(discovery_set);
    if (tcpme_socket_valid(discovery_sock))
      tcpme_close(discovery_sock);
    if (tcpme_socket_valid(discovery_sock6))
      tcpme_close(discovery_sock6);
    tcpme_close(server);
    tcpme_quit();
    return 1;
  }

  DH_Deck deck = DH_get_new_deck();

  if (!dc_test_mode)
    DH_pcg_srand_auto();
  else
    DH_pcg_srand(1, 1);

  maybe_log_day_header(cli_args->server_log_game_results_file);

  int game_started = 0;
  bool slot_taken[MAX_CLIENTS] = {false};
  /* Seats held for dropped players and the live per-session reconnect tokens
     (#112). Both are per-process and deliberately not persisted: a server
     restart forgets every hold, which is the documented limit of the feature. */
  HeldSeat_t held[MAX_CLIENTS] = {0};
  unsigned char session_token[MAX_CLIENTS][RECONNECT_TOKEN_LEN] = {{0}};
  uint32_t dealer_timeout_start = 0;
  uint32_t autodeal_start = 0;

  uint32_t last_ping_time = dc_get_ticks();
  uint32_t ping_times[MAX_CLIENTS] = {0};

  /* Ban list lives outside the loop so bans persist across game rounds. */
  char session_ban_list[64][TCPME_ADDRSTRLEN] = {{0}};
  int session_ban_count = 0;

  /* Action-timeout counts live outside the loop so they accumulate across
   * hands: a player who keeps timing out in different hands still reaches the
   * disconnect threshold. A real action resets that player's count to 0. */
  uint8_t session_player_timeouts[MAX_PLAYERS] = {0};

  /* One random id for the life of the process, so LAN clients can collapse the
   * several discovery replies they get (one per interface) into a single row.
   * It must live outside the loop: generating it per iteration gave the server a
   * new identity every couple of seconds, so a client's list grew a fresh row
   * per re-query until the entries timed out (#368). */
  const uint32_t instance_id = randombytes_random();

  while (!game_started) {
    ArgsBroadcastGameState_t args_broadcast_game_state = {
        .clients = clients,
        .socket_set = socket_set,
        .game_state = &game_state,
        .slot_taken = slot_taken,
        .cli_args = cli_args,
        .server_sock = &server,
        .game_settings = &game_settings,
        .config = &config,
        .game_type = 0,
        .starting_turn = NULL,
        .turn_id = 0,
        .ban_count = session_ban_count,
        .lan_discovery_sock = discovery_sock,
        .lan_discovery_sock6 = discovery_sock6,
        .lan_discovery_set = discovery_set,
        .lan_port = port,
        .instance_id = instance_id,
        .pending = pending,
        .pending_count = &pending_count,
        .pending_set = pending_set,
        .closing = &closing,
        .held = held,
        .session_token = session_token,
        .bots = &bots,
    };
    memcpy(args_broadcast_game_state.ban_list, session_ban_list, sizeof(session_ban_list));
    memcpy(args_broadcast_game_state.player_timeouts, session_player_timeouts,
           sizeof(session_player_timeouts));

    /* Answer any pending LAN discovery query (non-blocking), so the game is
     * findable even while the lobby is still empty. */
    service_lan_discovery(&args_broadcast_game_state, false);

    uint8_t active_clients = count_active_clients(slot_taken);
    int8_t *dealer_id = &game_state.dealer_id;

    ELoop_t ret = register_new_client(&args_broadcast_game_state);
    memcpy(session_player_timeouts, args_broadcast_game_state.player_timeouts,
           sizeof(session_player_timeouts));
    if (ret == LOOP_CONTINUE)
      continue;
    else if (ret == LOOP_BREAK)
      break;

    if (*dealer_id == -1) {
      for (int8_t i = 0; i < MAX_CLIENTS; i++) {
        if (slot_taken[i]) {
          *dealer_id = i;
          dc_log(DC_LOG_INFO, "Initial dealer set to player %d", i);
          break;
        }
      }
    }

    active_clients = count_active_clients(slot_taken);
    if (active_clients == 0) {
      dc_sleep_ms(10);
      continue;
    }

    if (active_clients > 0) {
      uint32_t now = dc_get_ticks();
      bool should_broadcast = false;
      if (now - last_ping_time >= 5000) {
        for (int i = 0; i < MAX_CLIENTS; i++) {
          if (!tcpme_socket_valid(clients[i]))
            continue;
          if (send_ping_request(clients[i]) < 0)
            dc_log(DC_LOG_ERROR, "[PING] Failed to send ping request to client %d", i);
        }
        last_ping_time = now;
        should_broadcast = true;
      }
      int recv_pings = tcpme_check_sockets(socket_set, 50);
      if (recv_pings == -1)
        fputs(tcpme_get_error(), stderr);
      else if (recv_pings != 0) {
        bool break_loop = false;
        for (int8_t i = 0; i < MAX_CLIENTS; i++) {
          if (!tcpme_socket_valid(clients[i]))
            continue;

          if (!tcpme_socket_ready(socket_set, clients[i]))
            continue;

          // Read the message size first (4 bytes)
          uint32_t size_net = 0;
          if (recv_frame_bounded(clients[i], &size_net, sizeof(size_net)) <= 0) {
            dc_log(DC_LOG_WARN, "[NET] Disconnection while reading size from client %d", i);
            remove_disconnected_player(&args_broadcast_game_state, i);
            continue;
          }

          uint32_t size = tcpme_get_be32((const uint8_t *)&size_net);
          if (size < OPCODE_SIZE || size > 65536) {
            dc_log(DC_LOG_WARN, "[NET] Invalid message size from client %d: %u", i, size);
            /* The payload is still unread, so the next frame would be misread. */
            remove_disconnected_player(&args_broadcast_game_state, i);
            continue;
          }

          // Read the payload (size bytes)
          uint8_t *buffer = malloc(size);
          if (!buffer) {
            dc_log(DC_LOG_ERROR, "[NET] Memory allocation failed for client %d", i);
            remove_disconnected_player(&args_broadcast_game_state, i);
            continue;
          }

          if (recv_frame_bounded(clients[i], buffer, size) <= 0) {
            dc_log(DC_LOG_WARN, "[NET] Disconnection while reading payload from client %d", i);
            free(buffer);
            remove_disconnected_player(&args_broadcast_game_state, i);
            continue;
          }

          // This breaks on FreeBSD, for example, the server will
          // incorrectly receive 0100 instead of the correct 0001
          // uint16_t opcode = (buffer[0] << 8) | buffer[1];
          //
          // Use this instead (also used in net.c).
          uint16_t opcode_be;
          memcpy(&opcode_be, buffer, sizeof(opcode_be));
          uint16_t opcode = tcpme_get_be16((const uint8_t *)&opcode_be);
          switch (opcode) {
          case MSG_PING_RESPONSE: {
            PingResponse *resp = ping_response__unpack(NULL, size - 2, buffer + 2);
            if (!resp) {
              dc_log(DC_LOG_ERROR, "[PING] Failed to unpack PingResponse from client %d", i);
            } else {
              now = dc_get_ticks();
              ping_times[i] = now - resp->timestamp;
              if (ping_times[i] >= PING_SPIKE_WARN_MS)
                dc_log(DC_LOG_WARN, "high ping from client %d: %ums", i, ping_times[i]);
              ping_response__free_unpacked(resp, NULL);
            }
            break;
          }

          case MSG_GAME_SELECT: {
            if (active_clients == 1) {
              fputs("The dealer sent a game but this option should be\n"
                    "disabled when there is only one active client\n",
                    stderr);
              break;
            }

            GameSelectPayload_t payload = {0};
            if (!get_game_select_payload(buffer, size, i, &payload))
              break;
            bool deuces_wild = payload.deuces_wild != 0;
            apply_table_rules(&game_settings, &payload.game_type, &deuces_wild);
            args_broadcast_game_state.game_type = payload.game_type;
            args_broadcast_game_state.deuces_wild = deuces_wild;

            if (i == *dealer_id) {
              /* tests/disconnect_at_deal.py waits for this line in the log file. */
              dc_log(DC_LOG_INFO, "Dealer selected game: %d (deuces wild: %d)", payload.game_type,
                     deuces_wild);

              break_loop = true;
              if (!dc_test_mode)
                discard_lobby_traffic(&args_broadcast_game_state);

              if (count_active_clients(slot_taken) < 2)
                break;

              init_game(&args_broadcast_game_state, &deck);
              /* Persist any new bans added during the game. */
              memcpy(session_ban_list, args_broadcast_game_state.ban_list,
                     sizeof(session_ban_list));
              session_ban_count = args_broadcast_game_state.ban_count;
              dealer_timeout_start = 0;
              autodeal_start = 0;
            } else {
              dc_log(DC_LOG_WARN, "Non-dealer client %d sent MSG_GAME_SELECT (ignored)", i);
            }
            break;
          }

          case MSG_KICK_PLAYER:
          case MSG_BAN_PLAYER:
          case MSG_ADD_BOT: {
            handle_admin_request(&args_broadcast_game_state, i, opcode,
                                 size > OPCODE_SIZE ? (int8_t)buffer[OPCODE_SIZE] : NO_TARGET);
            /* Persist any bans added in the lobby. */
            session_ban_count = args_broadcast_game_state.ban_count;
            memcpy(session_ban_list, args_broadcast_game_state.ban_list, sizeof(session_ban_list));
            break;
          }

          default:
            // Ignore or log
            dc_log(DC_LOG_WARN, "[NET] Unknown opcode %04X from client %d", opcode, i);
            break;
          }

          free(buffer);
          if (break_loop)
            break;
        }
      }
      if (should_broadcast)
        broadcast_ping_times(&args_broadcast_game_state, ping_times);
    }

    /* Players may have left while the messages above were handled. */
    active_clients = count_active_clients(slot_taken);
    if (active_clients > 1) {
      if (dealer_timeout_start == 0) {
        dealer_timeout_start = dc_get_ticks();
      } else if (dc_get_ticks() - dealer_timeout_start >= config.dealer_timeout_ms) {
        const int8_t timed_out_dealer = *dealer_id;
        *dealer_id = get_next_dealer(*dealer_id, slot_taken);
        dc_log(DC_LOG_INFO, "Dealer %d timed out selecting a game; dealer is now %d",
               timed_out_dealer, *dealer_id);
        dealer_timeout_start = 0;
        broadcast_game_state(&args_broadcast_game_state);
      }
    } else if (active_clients == 1)
      dealer_timeout_start = 0;

    if (cli_args->autodeal) {
      if (active_clients > 1) {
        if (autodeal_start == 0)
          autodeal_start = dc_get_ticks();
        else if (dc_get_ticks() - autodeal_start >= 6000) {
          printf("Auto-dealing: no game selected after 6 seconds\n");
          args_broadcast_game_state.game_type =
              game_choices[pcg32_boundedrand_r(&rng, MAX_CHOICES)].game_type;
          args_broadcast_game_state.deuces_wild = false;
          apply_table_rules(&game_settings, &args_broadcast_game_state.game_type,
                            &args_broadcast_game_state.deuces_wild);
          init_game(&args_broadcast_game_state, &deck);
          memcpy(session_ban_list, args_broadcast_game_state.ban_list, sizeof(session_ban_list));
          session_ban_count = args_broadcast_game_state.ban_count;
          dealer_timeout_start = 0;
          autodeal_start = 0;
        }
      } else
        autodeal_start = 0;
    }

    if (reassign_dealer_if_needed(&game_state, slot_taken))
      broadcast_game_state(&args_broadcast_game_state);

    memcpy(session_player_timeouts, args_broadcast_game_state.player_timeouts,
           sizeof(session_player_timeouts));
  }

  for (int i = 0; i < MAX_CLIENTS; i++) {
    if (slot_taken[i]) {
      tcpme_close(clients[i]);
    }
  }

  if (discovery_set)
    tcpme_free_set(discovery_set);
  if (tcpme_socket_valid(discovery_sock))
    tcpme_close(discovery_sock);
  if (tcpme_socket_valid(discovery_sock6))
    tcpme_close(discovery_sock6);

  tcpme_close(server);
  for (int i = 0; i < pending_count; i++)
    tcpme_close(pending[i].sock);
  tcpme_free_set(pending_set);
  while (closing.count > 0)
    closing_remove(&closing, 0);
  tcpme_free_set(closing.set);
  tcpme_free_set(socket_set);
  tcpme_quit();

  return 0;
}

/*
 round.c
 https://github.com/Dealer-s-Choice/dealers_choice

 MIT License

 Copyright (c) 2026 Andy Alt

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

/* The per-hand betting engine, the draw phase, and the showdown.  Split out of
 * server.c; the cross-file helpers it shares with server.c and variants.c are
 * declared in server_internal.h. */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dc_time.h"
#include "game.h"
#include "net.h"
#include "server.h"
#include "server_internal.h"
#include "util.h"

#define MAX_DISCARDS 4

/* Warn when a player's input arrives this late, as a percentage of
 * action_timeout. The server cannot tell a slow link from a player who is
 * thinking, and people often use more than half of their time (#380). */
#define LATE_INPUT_WARN_PERCENT 90

static void warn_if_input_late(const uint32_t start, const uint32_t limit_ms, const int8_t id,
                               const char *what) {
  const uint32_t waited = dc_get_ticks() - start;
  if (waited >= (uint64_t)limit_ms * LATE_INPUT_WARN_PERCENT / 100)
    dc_log(DC_LOG_WARN, "player %d's %s arrived after %ums, close to the %ums limit", id, what,
           waited, limit_ms);
}

/* A client's draw request: which hole cards it wants to discard. */
typedef struct {
  uint8_t discard_count;
  uint8_t discard_indices[MAX_DISCARDS];
} DrawRequestMsg_t;

static void server_handle_call(GameState_t *game_state, uint32_t *total_paid, const uint8_t turn_id,
                               uint32_t *total_bets_plus_raises) {
  uint32_t owed = *total_bets_plus_raises - *total_paid;
  game_state->player[turn_id].coins -= owed;
  *total_paid += owed;
  game_state->pot += owed;
}

void server_handle_ante(ArgsBroadcastGameState_t *args) {
  const uint32_t amount = args->config->ante;
  if (amount == 0)
    return;

  /* By index, not around the table from the dealer: a dealer who left after
   * choosing the game is never reached again, so that walk would not end. */
  for (int i = 0; i < MAX_PLAYERS; i++) {
    Player_t *p = &args->game_state->player[i];
    if (!p->in || !p->is_connected)
      continue;
    p->coins -= amount;
    args->game_state->pot += amount;
    broadcast_action_announce(args, p->id, ANNOUNCE_ANTED, amount);
  }
}

static void server_handle_bet(GameState_t *game_state, uint32_t *total_paid, const uint8_t turn_id,
                              const uint32_t amount, uint32_t *total_bets_plus_raises) {
  game_state->player[turn_id].coins -= amount;
  *total_paid += amount;
  *total_bets_plus_raises += amount;
  game_state->prev_bet_amount = amount;
  game_state->pot += amount;
}

// On Ubuntu 24.04 arm64: error: conflicting types for ‘raise’; so I've given
// this a more unique name now
static void server_handle_raise(GameState_t *game_state, uint32_t *total_paid,
                                const uint8_t turn_id, const uint32_t amount,
                                uint32_t *total_bets_plus_raises) {
  server_handle_call(game_state, total_paid, turn_id, total_bets_plus_raises);
  server_handle_bet(game_state, total_paid, turn_id, amount, total_bets_plus_raises);
  game_state->raises_remaining--;
}

void handle_sort_hand(POKEVAL_Hand_9 *real_hand, const bool is_lowball, const bool deuces_wild) {
  /* When deuces are wild, select the best 5-card hand using the wild-aware
   * evaluator so that a 2 is never dropped in favour of a higher non-wild
   * kicker when picking from a 6- or 7-card stud hand. */
  POKEVAL_Hand_5 tmp_hand = deuces_wild ? POKEVAL_hand5_from_hand7_wild(real_hand, DH_CARD_TWO)
                                        : POKEVAL_hand5_from_hand7(real_hand);
  /* The display variants keep face values in DH's 1..13 range; this hand goes
   * straight into the broadcast buffer, where POKEVAL_ACE would reach clients
   * and the JSON hand log as a face_val of 14. */
  if (!is_lowball)
    POKEVAL_sort_hand_display(&tmp_hand);
  else
    POKEVAL_sort_hand_lowball(&tmp_hand);
  memcpy(&real_hand->card[0], &tmp_hand.card[0], sizeof(tmp_hand.card));

  /* Ensure unused card slots are NULL */
  real_hand->card[5] = DH_card_null;
  real_hand->card[6] = DH_card_null;
  real_hand->card[7] = DH_card_null;
  real_hand->card[8] = DH_card_null;
}

ELoop_t handle_draw(ArgsBroadcastGameState_t *args, tcpme_socket_t sock, const int8_t id,
                    DH_Deck *deck) {
  verbose_puts("sending draw prompt");
  if (send_opcode(sock, MSG_DRAW_PROMPT) != 0) {
    fputs("Failed to send draw prompt\n", stderr);
    return LOOP_ERROR;
  }

  const Player_t *player = &args->game_state->player[id];
  DrawRequestMsg_t req;
  uint8_t buffer[32] = {0};
  bool timed_out = false;

  uint32_t wait_ms = args->game_settings->action_timeout_ms;
  uint32_t start = dc_get_ticks();
  for (;;) {
    uint32_t msg_size = 0;

    /* The player can also be removed by a kick, a ban or a failed send. */
    while (player->is_connected && args->game_state->player_count > 1 &&
           dc_get_ticks() - start < wait_ms) {
      register_new_client(args);
      int num_ready = tcpme_check_sockets(args->socket_set, 10);
      if (num_ready == -1) {
        dc_log(DC_LOG_ERROR, "tcpme_check_sockets: %s", tcpme_get_error());
        return LOOP_ERROR;
      }
      if (num_ready > 0) {
        if (tcpme_socket_ready(args->socket_set, sock)) {
          uint32_t size_net = 0;
          if (recv_frame_bounded(sock, &size_net, sizeof(size_net)) > 0) {
            msg_size = tcpme_get_be32((const uint8_t *)&size_net);
            break;
          } else {
            remove_disconnected_player(args, id);
            broadcast_game_state(args);
            return LOOP_BREAK;
          }
        } else {
          if (handle_disconnections(args))
            broadcast_game_state(args);
          if (args->game_state->player_count == 1)
            return LOOP_BREAK;
        }
      }
    }

    if (!player->is_connected || args->game_state->player_count <= 1)
      return LOOP_BREAK;

    if (msg_size == 0) {
      /* timed out — treat as stand pat, track consecutive timeouts */
      args->player_timeouts[id]++;
      const uint8_t m = args->config->action_timeout_max;
      if (m != 0 && !args->cli_args->disable_timeout && args->player_timeouts[id] == m) {
        printf("exceeded timeout threshold (%d): disconnecting %s\n", m, player->nick);
        remove_player(args, id, CLOSE_REASON_TIMED_OUT);
        return LOOP_BREAK;
      }
      /* It may still hold an earlier ping response. */
      memset(buffer, 0, sizeof(buffer));
      timed_out = true;
      break;
    }

    /* Payload buffer must fit both PING_RESPONSE (up to ~12 B) and
     * MSG_DRAW_REQUEST (exactly 7 B: 2 opcode + 1 count + 4 indices). */
    if (msg_size < 2 || msg_size > sizeof(buffer)) {
      dc_log(DC_LOG_WARN, "[handle_draw] Invalid message size: %u", msg_size);
      remove_disconnected_player(args, id);
      return LOOP_BREAK;
    }
    memset(buffer, 0, sizeof(buffer));
    if (recv_frame_bounded(sock, buffer, msg_size) <= 0) {
      remove_disconnected_player(args, id);
      broadcast_game_state(args);
      return LOOP_BREAK;
    }

    uint16_t opcode_be;
    memcpy(&opcode_be, buffer, sizeof(opcode_be));
    uint16_t opcode = tcpme_get_be16((const uint8_t *)&opcode_be);

    if (opcode == MSG_PING_RESPONSE)
      continue;

    if (is_admin_opcode(opcode)) {
      handle_admin_request(args, id, opcode,
                           msg_size > OPCODE_SIZE ? (int8_t)buffer[OPCODE_SIZE] : NO_TARGET);
      continue;
    }

    if (opcode == MSG_PLAYER_ACTION || opcode == MSG_GAME_SELECT) {
      dc_log(DC_LOG_INFO, "Ignored a late %s from player %d",
             opcode == MSG_PLAYER_ACTION ? "action" : "game choice", id);
      continue;
    }

    if (opcode != MSG_DRAW_REQUEST) {
      dc_log(DC_LOG_WARN, "[handle_draw] Unrecognised opcode 0x%04X", opcode);
      remove_disconnected_player(args, id);
      return LOOP_BREAK;
    }

    args->player_timeouts[id] = 0;
    break;
  }

  if (!timed_out)
    warn_if_input_late(start, wait_ms, id, "draw");

  req.discard_count = buffer[2];
  memcpy(req.discard_indices, &buffer[3], MAX_DISCARDS); // copy all 4

  /* These come from the client and are used as array indices below. */
  const GameChoice_t *choice = find_game_choice_by_type(args->game_type);
  bool valid = choice && req.discard_count <= MAX_DISCARDS;
  for (int i = 0; valid && i < req.discard_count; ++i) {
    valid = req.discard_indices[i] < choice->hand_size;
    for (int j = 0; j < i; ++j)
      valid = valid && req.discard_indices[i] != req.discard_indices[j];
  }
  if (!valid) {
    dc_log(DC_LOG_WARN, "[handle_draw] Invalid discards from player %d", id);
    remove_disconnected_player(args, id);
    return LOOP_BREAK;
  }

  // printf("Player wants to discard %u cards: ", req.discard_count);
  for (int i = 0; i < req.discard_count; ++i) {
    // printf("%u ", req.discard_indices[i]);
    DH_discard_card(deck, args->real_hand[id].card[req.discard_indices[i]]);
    args->real_hand[id].card[req.discard_indices[i]] = DH_deal_top_card(deck);
    // puts("");
  }

  broadcast_action_announce(args, id, ANNOUNCE_DREW, req.discard_count);

  if (req.discard_count > 0) {
    handle_sort_hand(&args->real_hand[id],
                     args->game_type == game_choices[CALIFORNIA_LOWBALL].game_type,
                     args->deuces_wild);
    send_new_hand(sock, &args->real_hand[id], MAX_HAND_SIZE);
  }

  return timed_out ? LOOP_CONTINUE : LOOP_OK;
}

static EPlayerAction_t handle_check(PlayerActionMsg_t *action) {
  action->str = "checked";
  action->verb = ANNOUNCE_CHECKED;
  return ACTION_CHECK;
}

static EPlayerAction_t handle_fold(GameState_t *game_state, POKEVAL_Hand_9 *real_hand,
                                   Player_t *turn, Player_t **starting_turn,
                                   PlayerActionMsg_t *action) {
  turn->in = false;
  for (int i = 0; i < MAX_HAND_SIZE; i++) {
    real_hand[turn->id].card[i] = DH_card_null;
    turn->hand.card[i] = DH_card_null;
  }
  game_state->player_count--;
  if (game_state->player_count > 1 && turn == *starting_turn)
    *starting_turn = get_next_player(game_state->player, turn->id);
  action->str = "folded";
  action->verb = ANNOUNCE_FOLDED;
  return ACTION_FOLD;
}

static bool has_paid_all_bets(const uint32_t total_paid, const uint32_t total_bets_plus_raises) {
  return total_paid == total_bets_plus_raises;
}

/* The clients only offer the amounts in the server's own list. */
static bool is_bet_amount(const ServerConfig_t *config, const uint32_t amount) {
  for (int i = 0; i < config->bet_amount_count; i++)
    if (config->bet_amounts[i] == amount)
      return true;
  return false;
}

void determine_winner(ArgsBroadcastGameState_t *args, RoundResults *results) {
  if (results->n_winners > 0)
    return;

  uint8_t pl_count = args->game_state->player_count;

  /* All players left the hand by showdown (e.g. disconnects): nothing to
   * compare or award.  Guards POKEVAL_compare_hands' assert(count > 0) and the
   * pot / n_winners divide below (a /0 in release where the assert is gone). */
  if (pl_count == 0)
    return;

  Player_t *ptr = *args->starting_turn;

  /* Do not truncate or sort hands here — clients display all dealt cards and
   * identify the best 5 themselves.  POKEVAL_compare_hands* already handles
   * 6- and 7-card hands via hand5_from_hand7 internally. */

  // When set to true, the opponents` cards will be revealed to all the players the next
  // time broadcast_game_state is called
  args->game_state->winner_declared = true;

  POKEVAL_NeedComparing *need_comparing = calloc_wrap(pl_count * sizeof(*need_comparing), 1);
  ptr = *args->starting_turn;
  for (uint8_t i = 0; i < pl_count; i++) {
    need_comparing[i].won = false;
    need_comparing[i].id = ptr->id;
    memcpy(&need_comparing[i].hand, &args->real_hand[ptr->id], sizeof(POKEVAL_Hand_9));
    ptr = get_next_player(args->game_state->player, ptr->id);
  }

  bool lowball = args->game_type == game_choices[CALIFORNIA_LOWBALL].game_type;
  if (args->game_type == game_choices[OMAHA].game_type)
    results->n_winners = POKEVAL_compare_hands_omaha(need_comparing, pl_count);
  else if (args->deuces_wild)
    results->n_winners = POKEVAL_compare_hands_wild(need_comparing, pl_count, DH_CARD_TWO);
  else
    results->n_winners = POKEVAL_compare_hands(need_comparing, pl_count, lowball);
  uint8_t winners = 0;

  uint32_t pot = args->game_state->pot;
  uint32_t share = pot / results->n_winners;
  uint32_t leftover = pot % results->n_winners;
  args->game_state->pot = leftover; // Remainder stays in the pot

  for (int i = 0; i < pl_count; i++) {
    if (!need_comparing[i].won)
      continue;

    results->id[winners++] = need_comparing[i].id;
    Player_t *winner = &args->game_state->player[need_comparing[i].id];
    winner->winner = true;

    short hand_rank = args->deuces_wild
                          ? POKEVAL_evaluate_hand_wild(need_comparing[i].hand_5, DH_CARD_TWO)
                          : POKEVAL_evaluate_hand(need_comparing[i].hand_5);
    char status_str[LEN_STATUS_STR];
    format_status(status_str, sizeof status_str, STATUS_WINS_WITH_HAND, winner->nick, share,
                  hand_rank);
    broadcast_status(args, STATUS_WINS_WITH_HAND, winner->nick, share, hand_rank);

    if (args->cli_args->server_log_game_results_file) {
      FILE *fp = fopen(args->cli_args->server_log_game_results_file, "a");
      if (!fp)
        dc_log(DC_LOG_ERROR, "fopen: %s", strerror(errno));
      else {
        fprintf(fp, "pot: %u<br>\n", pot);
        fprintf(fp, "%s\n\n", status_str);
        fclose(fp);
      }
    }
    winner->coins += share;
  }
  log_hands_json(args, need_comparing, pl_count, pot, false);
  free(need_comparing);
  broadcast_game_state(args);
}

void award_last_player_in_game(ArgsBroadcastGameState_t *args, Player_t *turn,
                               RoundResults *results) {
  if (!turn->is_connected || !turn->in) {
    // fprintf(stderr, "turn->id: %d | %d\n", turn->id, __LINE__);
    turn = get_next_player(args->game_state->player, 0);
    if (!turn)
      return;
  }
  turn->winner = true;
  char status_str[LEN_STATUS_STR] = {0};
  format_status(status_str, sizeof(status_str), STATUS_WINS, turn->nick, args->game_state->pot, 0);
  broadcast_status(args, STATUS_WINS, turn->nick, args->game_state->pot, 0);
  if (args->cli_args->server_log_game_results_file) {
    FILE *fp = fopen(args->cli_args->server_log_game_results_file, "a");
    if (!fp)
      dc_log(DC_LOG_ERROR, "fopen: %s", strerror(errno));
    else {
      fprintf(fp, "pot: %d<br>\n", args->game_state->pot);
      fprintf(fp, "%s\n\n", status_str);
      fclose(fp);
    }
  }

  args->game_state->winner_declared = true;
  results->n_winners = 1;
  // fprintf(stderr, "winner id from fold: %d\n", turn->id);
  results->id[0] = turn->id;
  log_hands_fold_json(args, turn, args->game_state->pot);
  turn->coins += args->game_state->pot;
  args->game_state->pot = 0;
  return;
}

/* No peek: the only face-up cards left with their player, so end the round and
 * let the next player turn one over. Once somebody has bet, the round goes on, so
 * that everyone pays the same. */
static bool nothing_to_bet_on(const ArgsBroadcastGameState_t *args, uint32_t total_bets) {
  return total_bets == 0 && no_peek_table_is_bare(args);
}

RoundResults handle_round_real(ArgsBroadcastGameState_t *args, uint32_t initial_bet,
                               int8_t initial_paid_id) {
  args->game_state->raises_remaining = args->config->max_raises;
  args->game_state->prev_bet_amount = initial_bet;

  Player_t *turn;

  RoundResults results = {0};

  turn = *args->starting_turn;
  args->game_state->round_opener_id = (int8_t)turn->id;
  uint32_t total_bets_plus_raises = initial_bet;
  uint32_t player_total_paid[MAX_PLAYERS] = {0};
  if (initial_paid_id >= 0 && initial_paid_id < MAX_PLAYERS)
    player_total_paid[initial_paid_id] = initial_bet;
  bool has_acted[MAX_PLAYERS] = {false};
  /* Kept between rounds and hands, so that a late answer never matches. 0 means that
   * a client did not send a number. */
  static uint8_t prompt_number;

  do {
    args->turn_id = turn->id;
    broadcast_turn_id(args);
    broadcast_game_state(args);

    uint32_t wait_ms = args->game_settings->action_timeout_ms;
    uint32_t start = dc_get_ticks();
    PlayerActionMsg_t action = {0};
    action.verb = ANNOUNCE_NONE;

    uint32_t owed = (player_total_paid[turn->id] < total_bets_plus_raises)
                        ? total_bets_plus_raises - player_total_paid[turn->id]
                        : 0;
    // In the bring-in round (initial_bet > 0) and before anyone has completed or
    // raised (total == initial_bet), use the more accurate Complete opcodes.
    bool bringin_round_unopened = (initial_bet > 0 && total_bets_plus_raises == initial_bet);
    uint16_t opcode;
    if (owed > 0)
      opcode = bringin_round_unopened ? MSG_CALL_COMPLETE_FOLD : MSG_CALL_RAISE_FOLD;
    else
      opcode = bringin_round_unopened ? MSG_COMPLETE_CHECK_FOLD : MSG_BET_CHECK_FOLD;
    if (++prompt_number == 0)
      prompt_number = 1;
    uint8_t prompt[5];
    tcpme_put_be32(prompt, owed);
    prompt[4] = prompt_number;
    if (send_message(args->clients[turn->id], opcode, prompt, sizeof(prompt)) != 0)
      fputs("Error sending action prompt", stderr);
    dc_log(DC_LOG_DEBUG, "sent action-prompt opcode 0x%04X (owed %u) to player %d", opcode, owed,
           turn->id);

    /* The turn player can also be removed by a kick, a ban or a failed send. */
    while (turn->is_connected && args->game_state->player_count > 1 &&
           !nothing_to_bet_on(args, total_bets_plus_raises) && dc_get_ticks() - start < wait_ms) {
      register_new_client(args);
      // fprintf(stderr, "Waiting for action from %d\n", args->turn_id);
      int n_ready = tcpme_check_sockets(args->socket_set, 100); // wait up to 100ms
      if (n_ready > 0) {
        // If this socket is ready (the player who's turn it is), they either
        // disconnected, or have sent an action.
        if (tcpme_socket_ready(args->socket_set, args->clients[turn->id])) {
          uint16_t kb_opcode = 0;
          int8_t kb_target = -1;
          ETurnMsg_t msg_type =
              recv_turn_player_msg(args->clients[turn->id], &action, &kb_opcode, &kb_target);
          if (msg_type == TURN_MSG_ADMIN) {
            /* Not a game action: keep waiting for one. */
            handle_admin_request(args, turn->id, kb_opcode, kb_target);
            continue;
          } else if (msg_type == TURN_MSG_NONE) {
            continue;
          } else if (msg_type == TURN_MSG_ACTION && action.prompt != 0 &&
                     action.prompt != prompt_number) {
            /* It answers an earlier prompt, which timed out or was withdrawn. */
            dc_log(DC_LOG_INFO, "Ignored a late action from player %d", turn->id);
            action = (PlayerActionMsg_t){.verb = ANNOUNCE_NONE};
            continue;
          } else if (msg_type == TURN_MSG_ACTION) {
            const bool has_amount = action.action == ACTION_BET || action.action == ACTION_RAISE;
            if (!has_amount)
              action.amount = 0;
            if (has_amount && !is_bet_amount(args->config, action.amount)) {
              dc_log(DC_LOG_WARN, "Invalid amount %" PRIu32 " received from player %d",
                     action.amount, turn->id);
              remove_disconnected_player(args, turn->id);
            } else if (opcode == MSG_BET_CHECK_FOLD || opcode == MSG_COMPLETE_CHECK_FOLD) {
              switch (action.action) {
              case ACTION_CHECK:
                handle_check(&action);
                break;
              case ACTION_BET:
                server_handle_bet(args->game_state, &player_total_paid[turn->id], turn->id,
                                  action.amount, &total_bets_plus_raises);
                action.str = (opcode == MSG_COMPLETE_CHECK_FOLD) ? "completed " : "bet ";
                action.verb =
                    (opcode == MSG_COMPLETE_CHECK_FOLD) ? ANNOUNCE_COMPLETED : ANNOUNCE_BET;
                break;
              case ACTION_FOLD:
                handle_fold(args->game_state, args->real_hand, turn, args->starting_turn, &action);
                break;
              default:
                dc_log(DC_LOG_WARN, "Invalid Action %u received for opcode 0x%04X from player %d",
                       action.action, opcode, turn->id);
                remove_disconnected_player(args, turn->id);
              }
            } else {
              switch (action.action) {
              case ACTION_CALL:
                server_handle_call(args->game_state, &player_total_paid[turn->id], turn->id,
                                   &total_bets_plus_raises);
                action.str = "called";
                action.verb = ANNOUNCE_CALLED;
                break;
              case ACTION_BET:
                // Complete: raise to full bet from the bring-in (MSG_CALL_COMPLETE_FOLD).
                if (opcode == MSG_CALL_COMPLETE_FOLD) {
                  server_handle_bet(args->game_state, &player_total_paid[turn->id], turn->id,
                                    action.amount, &total_bets_plus_raises);
                  action.str = "completed ";
                  action.verb = ANNOUNCE_COMPLETED;
                } else {
                  fputs("BET received unexpectedly; treating as call\n", stderr);
                  server_handle_call(args->game_state, &player_total_paid[turn->id], turn->id,
                                     &total_bets_plus_raises);
                  action.str = "called";
                  action.verb = ANNOUNCE_CALLED;
                }
                break;
              case ACTION_RAISE:
                if (args->game_state->raises_remaining > 0) {
                  if (action.amount < args->game_state->prev_bet_amount) {
                    dc_log(DC_LOG_ERROR,
                           "Raise amount %" PRIu32 " below minimum %" PRIu32
                           " from player %d; treating as call",
                           action.amount, args->game_state->prev_bet_amount, turn->id);
                    server_handle_call(args->game_state, &player_total_paid[turn->id], turn->id,
                                       &total_bets_plus_raises);
                    action.str = "called";
                    action.verb = ANNOUNCE_CALLED;
                  } else {
                    server_handle_raise(args->game_state, &player_total_paid[turn->id], turn->id,
                                        action.amount, &total_bets_plus_raises);
                    action.str = "raised ";
                    action.verb = ANNOUNCE_RAISED;
                  }
                } else {
                  fputs("Raise received; however, max raises has been reached. The client should "
                        "not be able to send a raise; treating as call\n",
                        stderr);
                  server_handle_call(args->game_state, &player_total_paid[turn->id], turn->id,
                                     &total_bets_plus_raises);
                  action.str = "called";
                  action.verb = ANNOUNCE_CALLED;
                }
                break;
              case ACTION_FOLD:
                handle_fold(args->game_state, args->real_hand, turn, args->starting_turn, &action);
                break;
              default:
                fputs("Invalid Action received\nThe client is writing checks their body "
                      "can't cash.\n",
                      stderr);
                remove_disconnected_player(args, turn->id);
              }
            }
          } else { /* TURN_MSG_DISCONNECT */
            remove_disconnected_player(args, args->turn_id);
            break;
          }
          break;
        } else {
          // There is data to be read, but not from the player whos turn it is, so probably
          // a disconnect by another client.
          handle_disconnections(args);
          if (args->game_state->player_count == 1)
            break;
          continue;
        }
      }
    }

    if (action.action != 0)
      warn_if_input_late(start, wait_ms, turn->id, "action");
    else if (args->game_state->player_count > 1 && nothing_to_bet_on(args, total_bets_plus_raises))
      break;

    char status_str[LEN_STATUS_STR] = {0};
    if (args->game_state->player_count > 1) {
      bool too_many_timeouts = false;
      if (turn->is_connected) {
        if (action.action == 0) {
          args->player_timeouts[turn->id]++;
          if (!has_paid_all_bets(player_total_paid[turn->id], total_bets_plus_raises)) {
            action.action =
                handle_fold(args->game_state, args->real_hand, turn, args->starting_turn, &action);
          } else if (owed == 0) {
            action.action = handle_check(&action);
          }
          const uint8_t m = args->config->action_timeout_max;
          too_many_timeouts =
              m != 0 && !args->cli_args->disable_timeout && args->player_timeouts[turn->id] == m;
        } else
          args->player_timeouts[turn->id] = 0;

        if (action.amount > 0)
          snprintf(status_str, sizeof status_str, "%s %s%d", turn->nick, action.str, action.amount);
        else
          snprintf(status_str, sizeof status_str, "%s %s", turn->nick, action.str);
      }

      if (action.verb != ANNOUNCE_NONE)
        broadcast_action_announce(args, turn->id, action.verb, action.amount);
      verbose_puts(status_str);

      /* After the announcement, which needs the nick that removal clears. */
      if (too_many_timeouts && turn->is_connected) {
        printf("exceeded timeout threshold (%d): disconnecting %s\n",
               args->config->action_timeout_max, turn->nick);
        remove_player(args, turn->id, CLOSE_REASON_TIMED_OUT);
      }

      // player_count might be 1 now, if a player folded due to an action timeout
      if (args->game_state->player_count == 1) {
        // broadcast_game_state(args);
        award_last_player_in_game(args, turn, &results);
        break;
      }

      if (nothing_to_bet_on(args, total_bets_plus_raises))
        break;

      /* Tracked per player: a count of turns would include players who have
       * since folded or left, and end the round before everyone had a turn. */
      has_acted[turn->id] = true;
      turn = get_next_player(args->game_state->player, turn->id);
      if (has_acted[turn->id] &&
          has_paid_all_bets(player_total_paid[turn->id], total_bets_plus_raises))
        break; // Everyone either checked or paid all bets and raises

      if (results.n_winners > 0) {
        break;
      }
    } else {
      if (action.verb != ANNOUNCE_NONE)
        broadcast_action_announce(args, turn->id, action.verb, action.amount);
      award_last_player_in_game(args, turn, &results);
      break;
    }
  } while (true);

  return results;
}

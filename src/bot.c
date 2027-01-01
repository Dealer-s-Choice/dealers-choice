/*
 bot.c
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

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <pokeval.h>
#include <sodium.h>

#include "bot.h"
#include "dc_time.h"
#include "game.h"
#include "globals.h"
#include "net.h"
#include "types.h"
#include "util.h"

/*
 * Choose which cards to discard for draw games.
 *
 * Returns the number of discards and fills discard_indices[] with the
 * 0-based indices of cards to throw away (relative to hand->card[]).
 *
 * Strategy (standard high-hand games):
 *   - Straight flush / flush / straight / full house / quads: stand pat
 *   - Trips: keep 3, draw 2
 *   - Two pair: keep 4, draw 1
 *   - One pair: keep pair, draw 3
 *   - 4-to-a-flush: keep 4 suited cards, draw 1
 *   - Otherwise: keep the single best card, draw 4
 *
 * Lowball (California lowball): keep unpaired cards with face <= 8
 * (ace counts low), discard everything else, up to 4 cards.
 */
static uint8_t bot_choose_discards(const POKEVAL_Hand_9 *hand, uint8_t hand_size, bool lowball,
                                   uint8_t *discard_indices) {
  /* Collect valid card indices */
  int valid[POKEVAL_HAND_SIZE];
  int n_valid = 0;
  for (int i = 0; i < hand_size && n_valid < POKEVAL_HAND_SIZE; i++) {
    if (!DH_is_card_null(hand->card[i]) && !DH_is_card_back(hand->card[i]))
      valid[n_valid++] = i;
  }
  if (n_valid == 0)
    return 0;

  /* Face counts [0..14]: index = face_val, ace-low = 1, ace-high = 14 */
  int face_count[15] = {0};
  /* Suit counts [0..3] */
  int suit_count[4] = {0};

  for (int k = 0; k < n_valid; k++) {
    DH_Card c = hand->card[valid[k]];
    face_count[c.face_val]++;
    suit_count[c.suit]++;
  }

  /* ---- Lowball strategy ---- */
  if (lowball) {
    /* Keep unpaired low cards (ace counts as 1, so face_val==1 is low).
     * Discard any card that is paired or has face > 8. */
    uint8_t n_discard = 0;
    for (int k = 0; k < n_valid; k++) {
      DH_Card c = hand->card[valid[k]];
      bool high = (c.face_val > 8); /* 9, T, J, Q, K are bad */
      bool paired = (face_count[c.face_val] > 1);
      if (high || paired)
        discard_indices[n_discard++] = (uint8_t)valid[k];
    }
    /* At most 4 cards can be discarded. If all 5 are bad, keep the lowest. */
    if (n_discard == POKEVAL_HAND_SIZE) {
      int lowest = 0;
      for (int k = 1; k < n_discard; k++)
        if (hand->card[discard_indices[k]].face_val < hand->card[discard_indices[lowest]].face_val)
          lowest = k;
      discard_indices[lowest] = discard_indices[--n_discard];
    }
    return n_discard;
  }

  /* ---- Standard high-hand strategy ---- */

  /* Find trips, pairs */
  int trip_face = -1;
  int pairs[2] = {-1, -1};
  int n_pairs = 0;

  for (int f = 1; f <= 14; f++) {
    if (face_count[f] == 3)
      trip_face = f;
    else if (face_count[f] == 2 && n_pairs < 2)
      pairs[n_pairs++] = f;
  }

  /* Check for 4 (or 5) cards of the same suit */
  int flush_suit = -1;
  for (int s = 0; s < 4; s++) {
    if (suit_count[s] >= 4) {
      flush_suit = s;
      break;
    }
  }

  /* Evaluate the full 5-card hand to detect straights/flushes */
  short rank = POKEVAL_rank_known_cards(hand, false, 0);

  /* Stand pat on any made hand of straight or better */
  if (rank >= POKEVAL_STRAIGHT)
    return 0;

  /* Trips: discard the two non-matching cards */
  if (trip_face >= 0) {
    uint8_t n_discard = 0;
    for (int k = 0; k < n_valid; k++) {
      if (hand->card[valid[k]].face_val != trip_face)
        discard_indices[n_discard++] = (uint8_t)valid[k];
    }
    return n_discard;
  }

  /* Two pair: discard the single kicker */
  if (n_pairs == 2) {
    uint8_t n_discard = 0;
    for (int k = 0; k < n_valid; k++) {
      int fv = hand->card[valid[k]].face_val;
      if (fv != pairs[0] && fv != pairs[1])
        discard_indices[n_discard++] = (uint8_t)valid[k];
    }
    return n_discard;
  }

  /* One pair: 50% keep pair only (draw 3), 50% keep pair + best kicker (draw 2) */
  if (n_pairs == 1) {
    bool keep_kicker = (pcg32_boundedrand_r(&rng, 2) == 0);
    int kicker_idx = -1;
    if (keep_kicker) {
      int kicker_val = -1;
      for (int k = 0; k < n_valid; k++) {
        int fv = hand->card[valid[k]].face_val;
        if (fv == pairs[0])
          continue;
        if (fv == DH_CARD_ACE)
          fv = POKEVAL_ACE;
        if (fv > kicker_val) {
          kicker_val = fv;
          kicker_idx = valid[k];
        }
      }
    }
    uint8_t n_discard = 0;
    for (int k = 0; k < n_valid; k++) {
      if (hand->card[valid[k]].face_val != pairs[0] && valid[k] != kicker_idx)
        discard_indices[n_discard++] = (uint8_t)valid[k];
    }
    return n_discard;
  }

  /* 4-to-a-flush: discard the one off-suit card */
  if (flush_suit >= 0) {
    uint8_t n_discard = 0;
    for (int k = 0; k < n_valid; k++) {
      if (hand->card[valid[k]].suit != flush_suit)
        discard_indices[n_discard++] = (uint8_t)valid[k];
    }
    return n_discard;
  }

  /* High card: find best card (ace counts high) */
  int best_idx = valid[0];
  int best_val = hand->card[valid[0]].face_val;
  if (best_val == DH_CARD_ACE)
    best_val = POKEVAL_ACE;
  for (int k = 1; k < n_valid; k++) {
    int fv = hand->card[valid[k]].face_val;
    if (fv == DH_CARD_ACE)
      fv = POKEVAL_ACE;
    if (fv > best_val) {
      best_val = fv;
      best_idx = valid[k];
    }
  }

  /* If holding an ace: 80% draw 3 (keep ace + 2nd best), 20% draw 4 (keep ace only) */
  int second_idx = -1;
  if (best_val == POKEVAL_ACE && pcg32_boundedrand_r(&rng, 100) >= 20) {
    int second_val = -1;
    for (int k = 0; k < n_valid; k++) {
      if (valid[k] == best_idx)
        continue;
      int fv = hand->card[valid[k]].face_val;
      if (fv == DH_CARD_ACE)
        fv = POKEVAL_ACE;
      if (fv > second_val) {
        second_val = fv;
        second_idx = valid[k];
      }
    }
  }

  uint8_t n_discard = 0;
  for (int k = 0; k < n_valid; k++) {
    if (valid[k] != best_idx && valid[k] != second_idx)
      discard_indices[n_discard++] = (uint8_t)valid[k];
  }
  return n_discard;
}

#define BOT_POLL_MS 10

/*
 * Best made-hand strength visible in any active opponent's face-up cards.
 *
 * Stud games expose 4–5 face-up cards per player and the bot is otherwise
 * blind to opponent strength.  Bluffing into a visible pair-or-better is
 * almost always a losing line in a 3-handed game, so we use this score to
 * short-circuit calls and bluffs the bot would otherwise make.
 *
 * Returns 0-4 on the same scale as the bot's own `strength`:
 *   0 = nothing visible / high card only
 *   1 = pair visible
 *   2 = two pair visible
 *   3 = trips OR 5-card flush visible
 *   4 = full house+ / quads / straight visible
 *
 * Wildcards: when deuces are wild, a visible 2 is counted as making the
 * count of every other face — i.e. an *optimistic* estimate of opponent
 * strength.  False positives just make the bot fold more, which is the
 * conservative direction.
 *
 * For games without face-up cards (draw, showdown, lowball)
 * every opponent contributes 0, so this acts as a no-op.  The board in
 * community games is skipped: it is in every player's hand, so it says
 * nothing about an opponent.
 */
static int compute_opp_visible_strength(const Player_t *players, int8_t my_id,
                                        const GameChoice_t *choice, bool deuces_wild) {
  int best = 0;
  for (int i = 0; i < MAX_PLAYERS; i++) {
    if (i == my_id || !players[i].in || !players[i].is_connected)
      continue;
    int face_count[15] = {0};
    int suit_count[4] = {0};
    int n_visible = 0;
    int wild_count = 0;
    for (int k = 0; k < MAX_HAND_SIZE; k++) {
      if (choice && choice->card_slot[k] == CARD_SLOT_COMMUNITY)
        continue;
      DH_Card c = players[i].hand.card[k];
      if (DH_is_card_null(c) || DH_is_card_back(c))
        continue;
      n_visible++;
      if (c.face_val == DH_CARD_TWO && deuces_wild) {
        wild_count++;
        continue;
      }
      if (c.face_val >= 1 && c.face_val <= 13)
        face_count[c.face_val]++;
      if (c.suit >= 0 && c.suit < 4)
        suit_count[c.suit]++;
    }
    if (n_visible == 0)
      continue;

    int pairs = 0, trips = 0, quads = 0;
    for (int f = 1; f <= 13; f++) {
      int c = face_count[f] + wild_count; /* wilds optimistically join any face */
      if (c >= 4)
        quads++;
      else if (c == 3)
        trips++;
      else if (c == 2)
        pairs++;
    }

    int s = 0;
    if (quads > 0)
      s = 4;
    else if (trips > 0 && pairs > 0)
      s = 4; /* visible full house */
    else if (trips > 0)
      s = 3;
    else if (pairs >= 2)
      s = 2;
    else if (pairs == 1)
      s = 1;

    /* Flush visible if any suit (plus wilds) has 5+ cards. */
    for (int su = 0; su < 4; su++) {
      if (suit_count[su] + wild_count >= 5 && s < 3)
        s = 3;
    }

    if (s > best)
      best = s;
  }
  return best;
}

/*
 * Lowball strength on the same 0-4 scale.  Lower hand = stronger in A-5
 * lowball, so this inverts the high-hand reading:
 *   4 = 7-high or better unpaired (very strong — likely the wheel or near it)
 *   3 = 8- or 9-high unpaired
 *   2 = T- to K-high unpaired
 *   1 = single pair
 *   0 = two pair or worse
 *
 * The bot was previously using POKEVAL_evaluate_hand (which ranks PAIR=1
 * as decent) for lowball betting decisions, which is the exact opposite
 * of correct.  Use this in the lowball branches instead.
 */
static int compute_lowball_strength(const DH_Card *cards, int n) {
  int face_count[15] = {0};
  int n_valid = 0;
  for (int i = 0; i < n; i++) {
    DH_Card c = cards[i];
    if (DH_is_card_null(c) || DH_is_card_back(c))
      continue;
    if (c.face_val >= 1 && c.face_val <= 13)
      face_count[c.face_val]++;
    n_valid++;
  }
  if (n_valid < 5)
    return 0;
  int max_face = 0;
  int pair_count = 0;
  int has_trips_or_more = 0;
  for (int f = 1; f <= 13; f++) {
    if (face_count[f] == 0)
      continue;
    if (face_count[f] >= 3)
      has_trips_or_more = 1;
    else if (face_count[f] == 2)
      pair_count++;
    /* Ace is low in California lowball (face_val=1 already represents low). */
    int v = f;
    if (v > max_face)
      max_face = v;
  }
  if (has_trips_or_more || pair_count >= 2)
    return 0;
  if (pair_count == 1)
    return 1;
  /* Unpaired — bin by high card. */
  if (max_face <= 7)
    return 4;
  if (max_face <= 9)
    return 3;
  return 2;
}

/* How promising a hand without a pair is while cards are still to come, from 0 to 5:
 * high cards, and cards that could grow into a flush or a straight. */
static int compute_prospects(const DH_Card *cards, int n) {
  int suit_count[4] = {0};
  int face_bits = 0; /* bit i = face value i present; an ace sets bits 1 and 14 */
  int best = 0, second = 0, n_seen = 0;
  for (int i = 0; i < n; i++) {
    const DH_Card c = cards[i];
    if (DH_is_card_null(c) || DH_is_card_back(c))
      continue;
    n_seen++;
    suit_count[c.suit]++;
    face_bits |= 1 << c.face_val;
    const int face = c.face_val == DH_CARD_ACE ? POKEVAL_ACE : c.face_val;
    face_bits |= 1 << face;
    if (face > best) {
      second = best;
      best = face;
    } else if (face > second) {
      second = face;
    }
  }

  int most_suited = 0, most_close = 0;
  for (int i = 0; i < 4; i++)
    if (suit_count[i] > most_suited)
      most_suited = suit_count[i];
  for (int low = 1; low <= 10; low++) {
    int close = 0;
    for (int f = low; f < low + 5; f++)
      close += (face_bits >> f) & 1;
    if (close > most_close)
      most_close = close;
  }

  const int enough = n_seen <= 2 ? 2 : 3;
  return (best == POKEVAL_ACE ? 2 : best >= DH_CARD_QUEEN) + (second >= 10) +
         (most_suited >= enough) + (most_close >= enough);
}

/* How often, in percent, to call with no pair. The better the prospects and the
 * smaller the bet is next to the pot, the more often. */
static int high_card_call_pct(int prospects, int pot_odds_pct, int active_opponents) {
  const int pct = 45 + 12 * prospects - pot_odds_pct - (active_opponents >= 3 ? 10 : 0);
  return pct < 0 ? 0 : pct;
}

/* Send a betting action, and log it with the reason if --verbose was given. */
static int play(ClientState_t *client_state, tcpme_socket_t sock, const char *nick, uint8_t action,
                uint32_t amount, const char *reason, ...) {
  if (verbose) {
    static const char *const did[] = {[ACTION_CHECK] = "checks",
                                      [ACTION_CALL] = "calls",
                                      [ACTION_BET] = "bets",
                                      [ACTION_RAISE] = "raises",
                                      [ACTION_FOLD] = "folds"};
    char why[128];
    va_list args;
    va_start(args, reason);
    vsnprintf(why, sizeof(why), reason, args);
    va_end(args);
    dc_log(DC_LOG_INFO, "%s %s: %s", nick, did[action], why);
  }
  return send_player_action(client_state, sock, action, amount);
}

/* The time at which a bot that starts to wait now may act. */
static uint32_t wait_until(int32_t delay_ms, uint32_t normal_min_ms, uint32_t normal_max_ms) {
  const uint32_t wait_ms =
      delay_ms != BOT_DELAY_NORMAL
          ? (uint32_t)delay_ms
          : normal_min_ms + pcg32_boundedrand_r(&rng, normal_max_ms - normal_min_ms + 1);
  return dc_get_ticks() + wait_ms;
}

int bot_run(const char *host, uint16_t port, const char *nick,
            unsigned char token[RECONNECT_TOKEN_LEN], int32_t delay_ms) {
  /* Not pcg_srand_auto(): it goes by the clock, and bots started in the same
   * second would all make the same choices. */
  uint64_t seed[2];
  randombytes_buf(seed, sizeof(seed));
  pcg32_srandom_r(&rng, seed[0], seed[1]);

  SocketContext_t socket_ctx = {0};
  if (!bot_connect(host, port, nick, token, &socket_ctx)) {
    dc_log(DC_LOG_ERROR, "%s: failed to join %s:%d", nick, host, port);
    return 1;
  }

  GameSettings_t game_settings = {0};
  {
    ERecvStatus_t s;
    do {
      s = recv_game_settings(socket_ctx.sock, socket_ctx.set, &game_settings);
      if (s == RECV_ERROR)
        break;
    } while (s == RECV_NOTHING);
    if (s != RECV_SUCCESS) {
      dc_log(DC_LOG_ERROR, "Failed to receive game settings");
      socket_cleanup(&socket_ctx);
      return 1;
    }
  }

  int8_t my_id = game_settings.client_id;
  printf("Assigned player ID: %d\n", my_id);

  GameState_t game_state = {0};
  ClientState_t client_state = {0};
  bool game_select_sent = false;
  uint32_t game_select_after = 0; /* dc_get_ticks() time after which we may deal */
  uint32_t action_after = 0;      /* dc_get_ticks() time after which we may act */
  bool was_aggressor = false;     /* true if we bet/raised this hand (for c-bet logic) */
  bool checked_strong = false;    /* true if we checked a strong hand to set up a check-raise */
  int draws_made = 0;             /* in this hand of a draw game */

  while (true) {
    dc_sleep_ms(BOT_POLL_MS);

    ERecvStatus_t status = recv_game_state(&socket_ctx, &game_state, &client_state, my_id);
    if (status == RECV_ERROR) {
      break; /* the server removed this bot, or stopped */
    }

    /* ---- Action delay timer ---- */
    bool any_action = (client_state.bet_check_fold || client_state.call_raise_fold ||
                       client_state.call_complete_fold || client_state.complete_check_fold ||
                       client_state.do_discard_draw);
    if (!any_action)
      action_after = 0;
    else if (action_after == 0)
      action_after = wait_until(delay_ms, 2000, 6000);

    /* Nothing received and no action timer has fired: nothing to do —
     * UNLESS we have a pending dealer game-select that's now due to
     * fire.  Without this exception, the bot would set
     * game_select_after on the broadcast it sees when the second
     * player joins, then `continue` past the deal trigger on every
     * subsequent iteration (recv returns RECV_NOTHING in the menu
     * lull), and the server's dealer_timeout would expire instead. */
    bool game_select_due = game_state.at_menu && game_state.dealer_id == my_id &&
                           !game_select_sent && game_select_after != 0 &&
                           dc_ticks_reached(dc_get_ticks(), game_select_after);
    if (status == RECV_NOTHING) {
      if ((!any_action || !dc_ticks_reached(dc_get_ticks(), action_after)) && !game_select_due)
        continue;
    }

    /* Reset the game-select guard each time the server returns to the menu */
    if (game_state.at_menu) {
      was_aggressor = false;
      checked_strong = false;
      draws_made = 0;
      if (!game_select_sent) {
        /* Schedule the wait before dealing, but only once per menu session and
           only when there is at least one other player. */
        int n_connected = 0;
        for (int i = 0; i < MAX_CLIENTS; i++) {
          if (game_state.player[i].is_connected)
            n_connected++;
        }
        if (game_select_after == 0 && n_connected >= 2)
          game_select_after = wait_until(delay_ms, 4000, 10000);
      } else {
        game_select_sent = false;
        game_select_after = 0;
      }
    }

    /* Game selection: send once we are the dealer, there are >= 2 players,
       and the random delay has elapsed. */
    if (game_state.at_menu && game_state.dealer_id == my_id && !game_select_sent &&
        game_select_after != 0 && dc_ticks_reached(dc_get_ticks(), game_select_after)) {
      uint8_t game_type = game_choices[pcg32_boundedrand_r(&rng, MAX_CHOICES)].game_type;
      bool deuces_wild = pcg32_boundedrand_r(&rng, 2) == 0;
      apply_table_rules(&game_settings, &game_type, &deuces_wild);
      if (send_game_select(socket_ctx.sock, game_type, deuces_wild) == 0) {
        printf("Selected game: %s%s\n", find_game_choice_by_type(game_type)->str,
               deuces_wild ? " (deuces wild)" : "");
        game_select_sent = true;
      }
      continue;
    }

    /* ---- Betting / discard actions — only after delay has elapsed ---- */
    if (!any_action || !dc_ticks_reached(dc_get_ticks(), action_after))
      continue;
    action_after = 0;

    /* Rank every card the bot is holding. The hand is often incomplete here
     * (betting starts before the last card is dealt), so this must not be one of
     * the POKEVAL_hand5_* selectors: they count empty slots as matching cards. */
    bool is_omaha = (client_state.game_choice && client_state.game_choice->g == OMAHA);
    short hand_rank = POKEVAL_rank_known_cards(&game_state.player[my_id].hand, is_omaha,
                                               client_state.deuces_wild ? DH_CARD_TWO : 0);

    /* Graduated hand strength:
     *   0 = high card
     *   1 = one pair
     *   2 = two pair
     *   3 = three of a kind / straight / flush
     *   4 = full house or better */
    int strength = 0;
    if (hand_rank >= POKEVAL_FULL_HOUSE)
      strength = 4;
    else if (hand_rank >= POKEVAL_THREE_OF_A_KIND)
      strength = 3;
    else if (hand_rank == POKEVAL_TWO_PAIR)
      strength = 2;
    else if (hand_rank == POKEVAL_PAIR)
      strength = 1;

    /* The high-hand evaluator above mis-reports strength for California
     * lowball (a pair is the worst possible result, not a marginal one).
     * Re-derive strength on a lowball-appropriate scale for that variant. */
    bool is_lowball =
        (client_state.game_choice && client_state.game_choice->g == CALIFORNIA_LOWBALL);
    if (is_lowball)
      strength = compute_lowball_strength(game_state.player[my_id].hand.card, MAX_HAND_SIZE);

    /* In no-peek the bot has not seen its unflipped cards. Seven cards usually
     * make a pair or better, so play them as a pair instead of as nothing. */
    bool has_unseen_cards = false;
    for (int i = 0; i < MAX_HAND_SIZE; i++)
      if (DH_is_card_back(game_state.player[my_id].hand.card[i]))
        has_unseen_cards = true;
    if (has_unseen_cards && strength < 1)
      strength = 1;

    /* Detect drawing hands for semi-bluff purposes.
     * Only meaningful when we don't already have a made hand (strength < 3).
     *   draw_strength 0 = no draw
     *   draw_strength 1 = open-ended straight draw (4 consecutive ranks)
     *   draw_strength 2 = flush draw (4 cards of the same suit)
     * Straights and flushes don't count in A-5 lowball, so leave
     * draw_strength at 0 for that variant — otherwise the bet/call
     * floors below would treat a four-flush as a semi-bluff opportunity
     * even though the made hand wouldn't beat any unpaired low. */
    int draw_strength = 0;
    if (strength < 3 && !is_lowball) {
      int suit_cnt[4] = {0};
      int face_bits = 0; /* bit i = face value i present; ace sets both bit 1 and bit 14 */
      for (int i = 0; i < MAX_HAND_SIZE; i++) {
        DH_Card c = game_state.player[my_id].hand.card[i];
        if (DH_is_card_null(c) || DH_is_card_back(c))
          continue;
        if (c.suit >= 0 && c.suit < 4)
          suit_cnt[c.suit]++;
        if (c.face_val >= 1 && c.face_val <= 13)
          face_bits |= (1 << c.face_val);
        if (c.face_val == DH_CARD_ACE)
          face_bits |= (1 << 14); /* ace also plays high */
      }
      for (int s = 0; s < 4; s++) {
        if (suit_cnt[s] == 4) {
          draw_strength = 2;
          break;
        }
      }
      if (draw_strength == 0) {
        for (int f = 1; f <= 10; f++) {
          int mask = (1 << f) | (1 << (f + 1)) | (1 << (f + 2)) | (1 << (f + 3));
          if ((face_bits & mask) == mask) {
            draw_strength = 1;
            break;
          }
        }
      }
    }

    /* Best made-hand strength visible in any opponent's face-up cards.
     * For non-stud games (no exposed cards) this is always 0. */
    int opp_visible_strength = compute_opp_visible_strength(
        game_state.player, my_id, client_state.game_choice, client_state.deuces_wild);

    /* Will our hand still change? */
    bool cards_to_come = false;
    if (client_state.game_choice) {
      cards_to_come = draws_made < client_state.game_choice->n_draws;
      for (int i = 0; i < client_state.game_choice->hand_size; i++)
        if (DH_is_card_null(game_state.player[my_id].hand.card[i]))
          cards_to_come = true;
    }

    /* Count opponents who are still active in this hand. */
    int active_opponents = 0;
    for (int i = 0; i < MAX_PLAYERS; i++) {
      if (i != my_id && game_state.player[i].in && game_state.player[i].is_connected)
        active_opponents++;
    }

    /* "We're drawing dead-ish" guard: an opponent's visible cards already
     * make a stronger hand than ours and we don't have a flush draw to
     * outrun it.  Don't bluff, don't call, just get out.  Unseen cards of our
     * own can still outrun it too. */
    bool outclassed_by_visible =
        (opp_visible_strength > strength && draw_strength < 2 && !has_unseen_cards);

    /* Pot odds: what fraction of (pot + call) the call represents (pct).
     * A lower value means better pot odds and more reason to call. */
    uint32_t call_cost = game_state.prev_bet_amount;
    int pot_odds_pct = (call_cost > 0 && (game_state.pot + call_cost) > 0)
                           ? (int)(100u * call_cost / (game_state.pot + call_cost))
                           : 0;

    const int prospects =
        cards_to_come ? compute_prospects(game_state.player[my_id].hand.card, MAX_HAND_SIZE) : 0;

    if (verbose)
      dc_log(DC_LOG_INFO,
             "%s's hand: strength=%d draw=%d prospects=%d opp_vis=%d opponents=%d to_call=%" PRIu32
             " pot=%" PRIu32 " pot_odds=%d%%",
             nick, strength, draw_strength, prospects, opp_visible_strength, active_opponents,
             call_cost, game_state.pot, pot_odds_pct);

    bool can_raise = (game_state.raises_remaining > 0);
    /* Pick the smallest configured amount that meets the minimum-raise requirement.
     * Falls back to the largest amount if none qualifies (shouldn't happen in practice). */
    uint32_t bet_amount = game_settings.bet_amounts[game_settings.bet_amount_count - 1];
    for (uint8_t i = 0; i < game_settings.bet_amount_count; i++) {
      if (game_settings.bet_amounts[i] >= game_state.prev_bet_amount) {
        bet_amount = game_settings.bet_amounts[i];
        break;
      }
    }

    /* Flags are set by the server sending the corresponding opcode directly to
       this client, so no need to check turn_id. */
    int rc = 0;
    if (client_state.bet_check_fold) {
      /* Base open-bet rates by strength.
       * High-hand games: 0=high card, 1=pair, ..., 4=full house+ — pair is
       *   marginal, two-pair is decent, trips+ is strong.
       * Lowball: 0=two-pair-or-worse, 1=pair, 2=10..K-high unpaired,
       *   3=8/9-high unpaired, 4=7-high or better unpaired — so the curve
       *   is steeper and we never bluff a paired hand.
       * Bonuses (high-hand only):
       *   +25% c-bet when we were the aggressor last round.
       *   flush draw: raise floor to 38% (semi-bluff).
       *   OESD:       raise floor to 22% (semi-bluff).
       *   multiway (3+ opponents): scale down by ~35% — bluffs work less often. */
      static const int base_open_pct_high[5] = {10, 20, 42, 65, 85};
      static const int base_open_pct_lowball[5] = {0, 0, 18, 60, 90};
      const int *base_open_pct = is_lowball ? base_open_pct_lowball : base_open_pct_high;
      int bet_pct = base_open_pct[strength];
      if (was_aggressor)
        bet_pct += 25;
      if (draw_strength == 2 && bet_pct < 38)
        bet_pct = 38;
      else if (draw_strength == 1 && bet_pct < 22)
        bet_pct = 22;
      if (active_opponents >= 3)
        bet_pct = bet_pct * 65 / 100;
      if (bet_pct > 95)
        bet_pct = 95;

      /* Don't open-bluff into an opponent who's already shown a stronger
       * hand on the board.  Always-check when outclassed. */
      if (outclassed_by_visible)
        bet_pct = 0;
      if (can_raise && (int)pcg32_boundedrand_r(&rng, 100) < bet_pct) {
        rc = play(&client_state, socket_ctx.sock, nick, ACTION_BET, bet_amount, "open, bet_pct=%d",
                  bet_pct);
        was_aggressor = true;
        checked_strong = false;
      } else {
        rc = play(&client_state, socket_ctx.sock, nick, ACTION_CHECK, 0, "%s",
                  outclassed_by_visible ? "open, outclassed by visible" : "open");
        /* Remember if we checked a strong hand — we may be setting up a check-raise. */
        checked_strong = (strength >= 3);
      }
      /* play() clears bet_check_fold and call_raise_fold */
    } else if (client_state.call_raise_fold) {
      /* If an opponent's visible cards already beat us, fold rather than
       * paying to chase.  Skip this guard when we're holding a flush draw
       * (handled by the standard call/raise logic below). */
      if (outclassed_by_visible) {
        rc = play(&client_state, socket_ctx.sock, nick, ACTION_FOLD, 0,
                  "outclassed by visible, opp_vis=%d", opp_visible_strength);
        was_aggressor = false;
        checked_strong = false;
      } else if (is_lowball) {
        /* Lowball has its own equity table — strength=2 here means
         * 10-K-high unpaired (marginal) and strength=1 means paired
         * (basically dead), neither of which lines up with the
         * high-hand strength=2 (\"two pair, good\") logic below.  Pair
         * equity also collapses much faster against multiple opponents
         * because every other unpaired hand beats us. */
        int eq;
        switch (strength) {
        case 4:
          eq = 90;
          break; /* 7-high or better — print money */
        case 3:
          eq = 65;
          break; /* 8/9-high */
        case 2:
          eq = (active_opponents <= 1) ? 38 : 25;
          break;
        case 1:
          eq = (active_opponents <= 1) ? 16 : 8;
          break; /* paired */
        default:
          eq = 4;
          break; /* two pair or worse */
        }
        if (strength >= 3 && can_raise && (int)pcg32_boundedrand_r(&rng, 100) < 55) {
          rc = play(&client_state, socket_ctx.sock, nick, ACTION_RAISE, bet_amount,
                    "lowball value, strength=%d", strength);
          was_aggressor = true;
        } else if (pot_odds_pct < eq) {
          rc = play(&client_state, socket_ctx.sock, nick, ACTION_CALL, 0,
                    "lowball, strength=%d pot_odds=%d%% eq=%d%%", strength, pot_odds_pct, eq);
        } else {
          rc = play(&client_state, socket_ctx.sock, nick, ACTION_FOLD, 0,
                    "lowball, strength=%d pot_odds=%d%% eq=%d%%", strength, pot_odds_pct, eq);
          was_aggressor = false;
        }
      } else if (checked_strong && can_raise) {
        /* Check-raise: we checked a strong hand last round hoping someone would bet.
         * They did — almost always raise, occasionally just call to keep them guessing. */
        checked_strong = false;
        if (pcg32_boundedrand_r(&rng, 100) < 88) {
          rc = play(&client_state, socket_ctx.sock, nick, ACTION_RAISE, bet_amount, "check-raise");
          was_aggressor = true;
        } else {
          rc = play(&client_state, socket_ctx.sock, nick, ACTION_CALL, 0, "check-raise disguise");
        }
      } else if (strength >= 4) {
        checked_strong = false;
        /* Monster: raise most of the time, otherwise call */
        if (can_raise && pcg32_boundedrand_r(&rng, 100) < 75) {
          rc = play(&client_state, socket_ctx.sock, nick, ACTION_RAISE, bet_amount, "monster");
          was_aggressor = true;
        } else {
          rc = play(&client_state, socket_ctx.sock, nick, ACTION_CALL, 0, "monster slow-play");
        }
      } else if (strength == 3) {
        checked_strong = false;
        /* Trips / straight / flush: raise half the time */
        if (can_raise && pcg32_boundedrand_r(&rng, 100) < 50) {
          rc = play(&client_state, socket_ctx.sock, nick, ACTION_RAISE, bet_amount,
                    "trips/str/flush");
          was_aggressor = true;
        } else {
          rc = play(&client_state, socket_ctx.sock, nick, ACTION_CALL, 0, "trips/str/flush");
        }
      } else if (strength == 2) {
        /* Two pair: call unless pot odds are poor; tighten with more opponents */
        int fold_pct = active_opponents * 4;
        if (pot_odds_pct > 45 || (int)pcg32_boundedrand_r(&rng, 100) < fold_pct) {
          rc = play(&client_state, socket_ctx.sock, nick, ACTION_FOLD, 0,
                    "two pair, pot_odds=%d%% fold_pct=%d", pot_odds_pct, fold_pct);
          was_aggressor = false;
        } else {
          rc = play(&client_state, socket_ctx.sock, nick, ACTION_CALL, 0, "two pair");
        }
      } else if (strength == 1) {
        /* One pair: pot-odds driven.  Approximate equity shrinks with more opponents.
         * With a flush draw on top, semi-bluff raise occasionally. */
        if (draw_strength == 2 && can_raise && pcg32_boundedrand_r(&rng, 100) < 25) {
          rc = play(&client_state, socket_ctx.sock, nick, ACTION_RAISE, bet_amount,
                    "pair+flush draw semi-bluff");
          was_aggressor = true;
        } else {
          int equity_pct = (active_opponents <= 1) ? 38 : (active_opponents == 2 ? 26 : 18);
          if (cards_to_come)
            equity_pct += 10; /* the pair can improve */
          if (pot_odds_pct > equity_pct) {
            rc = play(&client_state, socket_ctx.sock, nick, ACTION_FOLD, 0,
                      "pair, pot_odds=%d%% > equity=%d%%", pot_odds_pct, equity_pct);
            was_aggressor = false;
          } else {
            rc = play(&client_state, socket_ctx.sock, nick, ACTION_CALL, 0, "pair");
          }
        }
      } else {
        /* High card — bluff strategy:
         * Base:        raise 7%,  call (float) 20%, fold 73%.
         * C-bet line:  raise 22%, call 35%,         fold 43%.
         * Flush draw:  raise 30%+ (semi-bluff).
         * OESD:        raise 18%+ (semi-bluff).
         * Multiway:    halve raise pct, reduce float.
         * Cards to come: call more, see high_card_call_pct(). */
        int raise_pct = was_aggressor ? 22 : 7;
        int call_pct = was_aggressor ? 35 : 20;
        if (draw_strength == 2 && raise_pct < 30)
          raise_pct = 30;
        else if (draw_strength == 1 && raise_pct < 18)
          raise_pct = 18;
        if (active_opponents >= 3) {
          raise_pct = raise_pct / 2;
          call_pct = call_pct * 2 / 3;
        }
        if (cards_to_come) {
          const int pct = high_card_call_pct(prospects, pot_odds_pct, active_opponents);
          if (pct > call_pct)
            call_pct = pct;
        }
        int r = (int)pcg32_boundedrand_r(&rng, 100);
        if (can_raise && r < raise_pct) {
          rc = play(&client_state, socket_ctx.sock, nick, ACTION_RAISE, bet_amount,
                    "high card bluff, raise_pct=%d", raise_pct);
          was_aggressor = true;
        } else if (r < raise_pct + call_pct) {
          rc = play(&client_state, socket_ctx.sock, nick, ACTION_CALL, 0, "high card float");
        } else {
          rc = play(&client_state, socket_ctx.sock, nick, ACTION_FOLD, 0, "high card, call_pct=%d",
                    call_pct);
          was_aggressor = false;
        }
      }
    } else if (client_state.call_complete_fold) {
      /* Stud bring-in.  Mixed strategy: strong hands usually complete (raise) but
       * occasionally just call to disguise the hand; weak hands mostly fold but
       * sometimes bluff-complete or call.  Draw strength adds semi-bluff raises. */
      int raise_pct, call_pct;
      switch (strength) {
      case 4:
        raise_pct = 80;
        call_pct = 20;
        break; /* monster: slow-play 20% */
      case 3:
        raise_pct = 58;
        call_pct = 37;
        break; /* trips+: mix it up */
      case 2:
        raise_pct = 18;
        call_pct = 72;
        break; /* two pair: lean call */
      case 1:
        raise_pct = 10;
        call_pct = 68;
        break; /* pair: usually call */
      default:
        raise_pct = 7;
        call_pct = high_card_call_pct(prospects, pot_odds_pct, active_opponents);
        break;
      }
      if (draw_strength == 2)
        raise_pct += 15; /* flush draw: semi-bluff */
      else if (draw_strength == 1)
        raise_pct += 8;
      if (!can_raise) {
        call_pct += raise_pct;
        raise_pct = 0;
      }
      /* Bring-in is the cheapest entry; don't waste even that if an
       * opponent's exposed cards already make a stronger hand than ours
       * and we have nothing drawing.  This is the spot where 5-card stud
       * bots historically called bring-in with king-high vs a visible
       * pair, then folded on every later street — fold now and save it. */
      if (outclassed_by_visible) {
        rc = play(&client_state, socket_ctx.sock, nick, ACTION_FOLD, 0,
                  "bring-in, outclassed by visible, opp_vis=%d", opp_visible_strength);
        was_aggressor = false;
        client_state.call_complete_fold = false;
        if (rc != 0) {
          fputs("Failed to send action; disconnecting\n", stderr);
          break;
        }
        continue;
      }
      int r = (int)pcg32_boundedrand_r(&rng, 100);
      if (r < raise_pct) {
        rc = play(&client_state, socket_ctx.sock, nick, ACTION_BET, bet_amount,
                  "bring-in, raise_pct=%d", raise_pct);
        was_aggressor = true;
      } else if (r < raise_pct + call_pct) {
        rc = play(&client_state, socket_ctx.sock, nick, ACTION_CALL, 0, "bring-in");
      } else {
        rc = play(&client_state, socket_ctx.sock, nick, ACTION_FOLD, 0, "bring-in");
        was_aggressor = false;
      }
      client_state.call_complete_fold = false;
    } else if (client_state.complete_check_fold) {
      /* Bring-in player's free second action.  Never fold (it's free to check).
       * Strong hands usually complete (raise) but occasionally check to trap;
       * weaker hands mostly check with an occasional bluff-complete. */
      int raise_pct;
      switch (strength) {
      case 4:
        raise_pct = 82;
        break; /* monster: check-trap 18% */
      case 3:
        raise_pct = 55;
        break; /* trips: coin flip */
      case 2:
        raise_pct = 28;
        break; /* two pair: semi-aggressive */
      case 1:
        raise_pct = 14;
        break; /* pair: lean check */
      default:
        raise_pct = 8;
        break; /* high card: occasional bluff */
      }
      if (draw_strength == 2)
        raise_pct += 12;
      else if (draw_strength == 1)
        raise_pct += 6;
      if (!can_raise)
        raise_pct = 0;
      /* Free check — never bluff into a clearly stronger visible hand. */
      if (outclassed_by_visible)
        raise_pct = 0;
      if ((int)pcg32_boundedrand_r(&rng, 100) < raise_pct) {
        rc = play(&client_state, socket_ctx.sock, nick, ACTION_BET, bet_amount,
                  "free action, raise_pct=%d", raise_pct);
        was_aggressor = true;
      } else {
        rc = play(&client_state, socket_ctx.sock, nick, ACTION_CHECK, 0, "%s",
                  outclassed_by_visible ? "free action, outclassed by visible" : "free action");
      }
      client_state.complete_check_fold = false;
    } else if (client_state.do_discard_draw) {
      uint8_t discard_indices[MAX_HAND_SIZE] = {0};
      uint8_t hand_size =
          client_state.game_choice ? client_state.game_choice->hand_size : POKEVAL_HAND_SIZE;
      bool lowball =
          (client_state.game_choice && client_state.game_choice->g == CALIFORNIA_LOWBALL);
      uint8_t n_discards =
          bot_choose_discards(&game_state.player[my_id].hand, hand_size, lowball, discard_indices);
      if (verbose)
        dc_log(DC_LOG_INFO, "%s discards %d", nick, n_discards);
      rc = send_discards_request_new_cards(socket_ctx.sock, discard_indices, n_discards);
      client_state.do_discard_draw = false;
      draws_made++;
    }
    if (rc != 0) {
      fputs("Failed to send action; disconnecting\n", stderr);
      break;
    }
  }

  socket_cleanup(&socket_ctx);
  return 0;
}

/* no_peek_opener.c -- in 7-card no peek, betting needs a face-up card.
 *
 * The opener turns over the first card. When that player is kicked, folds, or is
 * kicked during another player's turn, the next player must turn one over before
 * the betting goes on. One card is enough: the hand that left is not the one to
 * beat. An answer to the prompt that was withdrawn does not count. */

#include "00_test.h"

#define N_CLIENTS 5

static SocketContext_t socket_context[N_CLIENTS];
static GameSettings_t game_settings[N_CLIENTS];
static GameState_t game_state[N_CLIENTS];
static ClientState_t client_state[N_CLIENTS];

static bool my_turn(int i) {
  return wait_for_turn(&socket_context[i], &game_state[i], &client_state[i],
                       game_settings[i].client_id, i, false);
}

static int cards_up(int viewer, int player) {
  int n = 0;
  for (int i = 0; i < 7; i++) {
    const DH_Card card = game_state[viewer].player[player].hand.card[i];
    n += !DH_is_card_back(card) && !DH_is_card_null(card);
  }
  return n;
}

static void act(int i, EPlayerAction_t action) {
  assert(send_player_action(&client_state[i], socket_context[i].sock, action, 0) == 0);
}

int main(void) {
  assert(tcpme_init() == 0);
  dc_test_mode = true;

  for (int i = 0; i < N_CLIENTS; i++) {
    assert(test_join(dc_test_port(), &socket_context[i], &game_settings[i]));
    dc_sleep_ms(n_ms);
  }
  assert(send_game_select(socket_context[0].sock, game_choices[SEVEN_CARD_NO_PEEK].game_type,
                          false) == 0);

  assert(my_turn(1));
  assert(cards_up(1, 1) == 1);
  assert(send_kick_player(socket_context[0].sock, 1) == 0);

  assert(my_turn(2));
  assert(cards_up(2, 2) == 1);
  act(2, ACTION_FOLD);

  assert(my_turn(3));
  assert(cards_up(3, 3) == 1);
  act(3, ACTION_CHECK);

  assert(my_turn(4));
  assert(cards_up(4, 4) == 0);
  const uint8_t withdrawn = client_state[4].action_prompt;
  assert(send_kick_player(socket_context[0].sock, 3) == 0);
  /* Well under the 30 s that player 4 has to act. */
  const uint32_t start = dc_get_ticks();
  while (cards_up(4, 4) == 0 && dc_get_ticks() - start < 10000) {
    assert(recv_game_state(&socket_context[4], &game_state[4], &client_state[4],
                           game_settings[4].client_id) != RECV_ERROR);
    dc_sleep_ms(20);
  }
  assert(cards_up(4, 4) == 1);

  /* If the fold counted, the hand would end and player 0 would get no turn. */
  while (client_state[4].action_prompt == withdrawn && dc_get_ticks() - start < 10000) {
    assert(recv_game_state(&socket_context[4], &game_state[4], &client_state[4],
                           game_settings[4].client_id) != RECV_ERROR);
    dc_sleep_ms(20);
  }
  const uint8_t current = client_state[4].action_prompt;
  assert(current != withdrawn);
  client_state[4].action_prompt = withdrawn;
  act(4, ACTION_FOLD);
  client_state[4].action_prompt = current;
  act(4, ACTION_CHECK);
  assert(my_turn(0));

  for (int i = 0; i < N_CLIENTS; i++)
    socket_cleanup(&socket_context[i]);
  tcpme_quit();
  return 0;
}

/* disconnects.c -- the server removes a client that sends a malformed lobby
 * message or an invalid discard, and a player who leaves during a draw does not
 * cost the others theirs.
 *
 * Five clients join. Client 3 sends a message too short to hold an opcode, and
 * client 4 sends part of a message and stops; both must be disconnected. The
 * other three play 5-card triple draw. The dealer is player 0, so player 1 is
 * first to draw, and leaves instead. Players 2 and 0 must still be asked. A late
 * bet during a draw and a late discard during betting are ignored, and so is a
 * second game choice, which a double click on a game can send. In the second
 * draw, player 2 discards a card position that is not in the hand, and
 * must be disconnected. */

#include "00_test.h"

#define N_CLIENTS 5

static SocketContext_t socket_context[N_CLIENTS];
static GameSettings_t game_settings[N_CLIENTS];
static GameState_t game_state[N_CLIENTS];
static ClientState_t client_state[N_CLIENTS];

static bool closed(int i) {
  return wait_for_close(&socket_context[i], &game_state[i], &client_state[i],
                        game_settings[i].client_id);
}

/* Wait until client i sees that it is its own move, in or out of a draw. */
static bool my_turn(int i, bool draw_phase) {
  return wait_for_turn(&socket_context[i], &game_state[i], &client_state[i],
                       game_settings[i].client_id, i, draw_phase);
}

static bool choose_game_again(int i) {
  const int sent = send_game_select(socket_context[i].sock,
                                    game_choices[FIVE_CARD_TRIPLE_DRAW].game_type, false);
  dc_sleep_ms(n_ms); /* the server reads it before the next message comes */
  return sent == 0;
}

int main(void) {
  assert(tcpme_init() == 0);
  dc_test_mode = true;

  for (int i = 0; i < N_CLIENTS; i++) {
    assert(test_join(dc_test_port(), &socket_context[i], &game_settings[i]));
    dc_sleep_ms(n_ms);
  }

  uint8_t short_frame[5] = {0};
  tcpme_put_be32(short_frame, 1);
  assert(send_all_tcp(socket_context[3].sock, short_frame, sizeof(short_frame)) == 0);
  assert(closed(3));

  uint8_t partial_frame[6] = {0};
  tcpme_put_be32(partial_frame, 10);
  assert(send_all_tcp(socket_context[4].sock, partial_frame, sizeof(partial_frame)) == 0);
  assert(closed(4));

  assert(send_game_select(socket_context[0].sock, game_choices[FIVE_CARD_TRIPLE_DRAW].game_type,
                          false) == 0);
  const int8_t order[] = {1, 2, 0};
  for (int i = 0; i < 3; i++) {
    assert(my_turn(order[i], false));
    assert(choose_game_again(order[i]));
    assert(send_player_action(&client_state[order[i]], socket_context[order[i]].sock, ACTION_CHECK,
                              0) == 0);
  }

  assert(my_turn(1, true));
  socket_cleanup(&socket_context[1]);

  const uint8_t discard_indices[MAX_HAND_SIZE] = {0};
  const int8_t still_to_draw[] = {2, 0};
  for (int i = 0; i < 2; i++) {
    const int8_t id = still_to_draw[i];
    assert(my_turn(id, true));
    assert(choose_game_again(id));
    assert(send_player_action(&client_state[id], socket_context[id].sock, ACTION_CHECK, 0) == 0);
    dc_sleep_ms(n_ms); /* the server reads it before the discard comes */
    send_discards_request_new_cards(socket_context[id].sock, discard_indices, 1);
  }
  for (int i = 0; i < 2; i++) {
    const int8_t id = still_to_draw[i];
    assert(my_turn(id, false));
    send_discards_request_new_cards(socket_context[id].sock, discard_indices, 1);
    dc_sleep_ms(n_ms);
    assert(send_player_action(&client_state[id], socket_context[id].sock, ACTION_CHECK, 0) == 0);
  }

  /* One past the last card of a five-card hand. */
  const uint8_t bad_indices[MAX_HAND_SIZE] = {5};
  assert(my_turn(2, true));
  send_discards_request_new_cards(socket_context[2].sock, bad_indices, 1);
  assert(closed(2));

  socket_cleanup(&socket_context[0]);
  socket_cleanup(&socket_context[2]);
  socket_cleanup(&socket_context[3]);
  socket_cleanup(&socket_context[4]);
  tcpme_quit();
  return 0;
}

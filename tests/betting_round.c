/* betting_round.c -- a betting round lasts until everyone still in has had a
 * turn, and the server checks what clients send during it.
 *
 * Four players play 5-card draw; the dealer is player 0. The dealer first asks
 * for a game that does not exist, which must be ignored. Players 1 and 2 fold,
 * and players 3 and 0 must still get their turns. Player 0 answers a bet with
 * another bet, which must be taken as a call. After the draw, player 3 bets an
 * amount that is not on the server's list and must be disconnected. */

#include "00_test.h"

#define N_CLIENTS 4

static SocketContext_t socket_context[N_CLIENTS];
static GameSettings_t game_settings[N_CLIENTS];
static GameState_t game_state[N_CLIENTS];
static ClientState_t client_state[N_CLIENTS];

static void wait_my_turn(int i, bool draw_phase) {
  assert(wait_for_turn(&socket_context[i], &game_state[i], &client_state[i],
                       game_settings[i].client_id, i, draw_phase));
}

static void act(int i, uint8_t action, uint32_t amount) {
  wait_my_turn(i, false);
  assert(send_player_action(&client_state[i], socket_context[i].sock, action, amount) == 0);
}

int main(void) {
  assert(SDL_Init(0) == 0);
  assert(tcpme_init() == 0);
  dc_test_mode = true;

  PlayerConfig_t player_config = get_player_config();
  CliArgs_t cli_args = {0};
  Path_t path = {0};
  for (int i = 0; i < N_CLIENTS; i++) {
    get_socket_context_and_run_client(&player_config, &cli_args, "127.0.0.1", dc_test_port(), NULL,
                                      NULL, &path, NULL, &socket_context[i]);
    assert(tcpme_socket_valid(socket_context[i].sock));
    recv_game_settings(socket_context[i].sock, socket_context[i].set, &game_settings[i]);
    SDL_Delay(n_ms);
  }

  const uint8_t no_such_game = 0xEE;
  assert(!find_game_choice_by_type(no_such_game));
  (void)send_game_select(socket_context[0].sock, no_such_game, false);
  assert(send_game_select(socket_context[0].sock, game_choices[FIVE_CARD_DRAW].game_type, false) ==
         0);

  act(1, ACTION_FOLD, 0);
  act(2, ACTION_FOLD, 0);
  act(3, ACTION_BET, 500);
  act(0, ACTION_BET, 500);

  const uint8_t discard_indices[MAX_HAND_SIZE] = {0};
  wait_my_turn(3, true);
  assert(game_state[3].player[0].coins == game_state[3].player[3].coins);
  send_discards_request_new_cards(socket_context[3].sock, discard_indices, 0);
  wait_my_turn(0, true);
  send_discards_request_new_cards(socket_context[0].sock, discard_indices, 0);

  act(3, ACTION_BET, 4000000000u);
  assert(wait_for_close(&socket_context[3], &game_state[3], &client_state[3],
                        game_settings[3].client_id));

  for (int i = 0; i < N_CLIENTS; i++)
    socket_cleanup(&socket_context[i]);
  tcpme_quit();
  SDL_Quit();
  return 0;
}

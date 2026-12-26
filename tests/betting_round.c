/* betting_round.c -- a betting round lasts until everyone still in has had a
 * turn.
 *
 * Four players play 5-card draw; the dealer is player 0. Players 1 and 2 fold,
 * and players 3 and 0 must still get their turns before the draw. */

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

  assert(send_game_select(socket_context[0].sock, game_choices[FIVE_CARD_DRAW].game_type, false) ==
         0);

  act(1, ACTION_FOLD, 0);
  act(2, ACTION_FOLD, 0);
  act(3, ACTION_BET, 500);
  act(0, ACTION_CALL, 0);
  wait_my_turn(3, true);

  for (int i = 0; i < N_CLIENTS; i++)
    socket_cleanup(&socket_context[i]);
  tcpme_quit();
  SDL_Quit();
  return 0;
}

/* kick_not_admin.c -- a player who did not give the server password must not be
 * able to kick anyone, not even on their own turn, which the server reads on a
 * path of its own. Test mode makes every client an admin, so this one runs
 * against a normal server. */

#include "00_test.h"

#define N_CLIENTS 2

static bool join_as_player(uint16_t port, SocketContext_t *out, GameSettings_t *settings) {
  const char nick[] = "player";
  uint8_t len_be[2];
  tcpme_put_be16(len_be, sizeof(nick) - 1);
  return test_open_session(port, out) && authenticate_with_server(out->sock, "wrong") == 0 &&
         send_all_tcp(out->sock, len_be, sizeof(len_be)) == 0 &&
         send_all_tcp(out->sock, nick, sizeof(nick) - 1) == 0 &&
         test_recv_settings(out, settings);
}

int main(void) {
  assert(tcpme_init() == 0);

  GameSettings_t settings[N_CLIENTS] = {0};
  GameState_t state[N_CLIENTS] = {0};
  ClientState_t client[N_CLIENTS] = {0};
  SocketContext_t sc[N_CLIENTS] = {0};
  for (int i = 0; i < N_CLIENTS; i++) {
    assert(join_as_player(dc_test_port(), &sc[i], &settings[i]));
    assert(settings[i].client_id == i);
  }

  /* The first to join deals, so the other has the first turn. */
  assert(send_game_select(sc[0].sock, game_choices[FIVE_CARD_DRAW].game_type, false) == 0);
  assert(wait_for_turn(&sc[1], &state[1], &client[1], 1, 1, false));
  assert(!state[1].player[0].is_admin && !state[1].player[1].is_admin);

  assert(send_kick_player(sc[1].sock, 0) == 0);
  assert(send_ban_player(sc[1].sock, 0) == 0);

  /* The game goes on: the check is still accepted and the turn reaches the
   * player who would have been kicked. */
  assert(send_player_action(&client[1], sc[1].sock, ACTION_CHECK, 0) == 0);
  assert(wait_for_turn(&sc[0], &state[0], &client[0], 0, 0, false));
  assert(state[0].player[0].is_connected && state[0].player[1].is_connected);

  for (int i = 0; i < N_CLIENTS; i++)
    socket_cleanup(&sc[i]);
  tcpme_quit();
  return 0;
}

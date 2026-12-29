/*
 * kick_ban.c — integration test for admin kick and ban functionality.
 *
 * In test mode, the server grants admin privileges to ALL connected clients.
 * This test verifies:
 *
 *   1. KICK  — MSG_KICK_PLAYER from the admin disconnects the target, with the reason.
 *   2. BAN   — MSG_BAN_PLAYER from the admin disconnects the target and adds
 *              their IP to the ban list.
 *   3. RECONNECT — a new connection from a banned IP is rejected by the server,
 *              and so is one that was waiting to join when the ban was made.
 *   4. TURN  — removing the player whose turn it is passes the turn at once,
 *              in a betting round and in a draw, not after the action timeout.
 *   5. DRAW  — an admin can kick during their own draw, and then still draw.
 *
 * Test layout (5 players, 5-card draw, one game pass):
 *
 *   - Dealer = 0, first turn = 1.
 *   - Admin (player 0) kicks player 1  →  player 1 RECV_ERROR, turn = 2.
 *   - Players 2, 3, 4 and 0 check, so the draw starts with player 2.
 *   - Admin (player 0) bans  player 2  →  player 2 RECV_ERROR, turn = 3.
 *     (The admin's messages are dispatched via handle_disconnections, which
 *      runs for any non-turn ready socket.)
 *   - Player 3, whose draw it is now, kicks player 4 and then draws.
 *   - A new connection from 127.0.0.1 is refused with the reason, both when the
 *     client sends its header first and when it only reads.
 */

#include "00_test.h"

#define N_CLIENTS 5

/*
 * Drain all pending messages for `n` clients.  Waits n_ms first so the server
 * has time to send everything, then reads each client until RECV_NOTHING.
 * Asserts that no client returns RECV_ERROR.
 */
static void drain_all(SocketContext_t *sc, GameState_t *gs, ClientState_t *cs, GameSettings_t *gset,
                      int n) {
  dc_sleep_ms(n_ms * 2);
  for (int i = 0; i < n; i++) {
    ERecvStatus_t s;
    do {
      s = recv_game_state(&sc[i], &gs[i], &cs[i], gset[i].client_id);
      if (s == RECV_ERROR) {
        fprintf(stderr, "[kick_ban] Unexpected RECV_ERROR for player %d\n", i);
        assert(false);
      }
    } while (s == RECV_SUCCESS);
  }
}

int main(int argc, char *argv[]) {
  (void)argc;
  (void)argv;
  if (tcpme_init() != 0) {
    fprintf(stderr, "[kick_ban] tcpme_init failed: %s\n", tcpme_get_error());
    return 1;
  }

  GameSettings_t game_settings[N_CLIENTS] = {0};
  GameState_t game_state[N_CLIENTS] = {0};
  ClientState_t client_state[N_CLIENTS] = {0};
  SocketContext_t socket_context[N_CLIENTS] = {0};

  dc_test_mode = true; /* deterministic mode; also grants admin to all clients */

  uint16_t test_port = dc_test_port();

  /* Connect N_CLIENTS (5) clients.  In test mode, all clients receive admin. */
  for (int i = 0; i < N_CLIENTS; i++) {
    assert(test_join(test_port, &socket_context[i], &game_settings[i]));
    dc_sleep_ms(n_ms);
  }

  /* Drain initial game states for all players. */
  drain_all(socket_context, game_state, client_state, game_settings, N_CLIENTS);

  int8_t dealer_id = game_state[0].dealer_id;
  fprintf(stderr, "[kick_ban] dealer_id=%d\n", dealer_id);
  assert(dealer_id == 0); /* first game → slot 0 is dealer */

  /* Dealer (player 0) selects 5-card draw. */
  assert(send_game_select(socket_context[dealer_id].sock,
                          game_choices[FIVE_CARD_DRAW].game_type, false) == 0);

  /* Drain all post-deal messages (broadcast_game_state, MSG_GAME_SELECT,
   * MSG_TURN_ID, broadcast_game_state for first turn) before the kick test. */
  drain_all(socket_context, game_state, client_state, game_settings, N_CLIENTS);

  int8_t turn_id = client_state[0].turn_id;
  fprintf(stderr, "[kick_ban] turn_id=%d\n", turn_id);
  assert(turn_id == 1); /* dealer=0 → first turn=1 */

  /* ─── KICK TEST ─────────────────────────────────────────────────────────
   * Admin (player 0, non-turn) kicks player 1, whose turn it is.
   * Server processes MSG_KICK_PLAYER via handle_disconnections.           */
  fprintf(stderr, "[kick_ban] kicking player 1...\n");
  assert(send_kick_player(socket_context[0].sock, 1) == 0);
  assert(wait_for_close(&socket_context[1], &game_state[1], &client_state[1],
                        game_settings[1].client_id));
  assert(socket_context[1].close_reason == CLOSE_REASON_KICKED);
  fprintf(stderr, "[kick_ban] PASS: player 1 kicked (RECV_ERROR)\n");

  /* Each remaining player checks when the turn reaches them. */
  const int8_t order[] = {2, 3, 4, 0};
  for (int i = 0; i < 4; i++) {
    const int8_t id = order[i];
    assert(wait_for_turn(&socket_context[id], &game_state[id], &client_state[id],
                         game_settings[id].client_id, id, false));
    assert(send_player_action(&client_state[id], socket_context[id].sock, ACTION_CHECK, 0) == 0);
  }
  assert(!game_state[0].player[1].is_connected);
  fprintf(stderr, "[kick_ban] PASS: turn passed on from the kicked player\n");

  /* ─── BAN TEST ──────────────────────────────────────────────────────────
   * The draw starts with player 2. The admin bans them before they draw.  */
  assert(wait_for_turn(&socket_context[0], &game_state[0], &client_state[0],
                       game_settings[0].client_id, 2, true));
  /* A second connection from the same IP, accepted but not yet joined. */
  tcpme_socket_t waiting_sock = tcpme_connect("127.0.0.1", test_port);
  assert(tcpme_socket_valid(waiting_sock));
  tcpme_set_timeout(waiting_sock, SOCKET_IO_TIMEOUT_MS);
  dc_sleep_ms(n_ms);
  fprintf(stderr, "[kick_ban] banning player 2...\n");
  assert(send_ban_player(socket_context[0].sock, 2) == 0);
  assert(wait_for_close(&socket_context[2], &game_state[2], &client_state[2],
                        game_settings[2].client_id));
  assert(socket_context[2].close_reason == CLOSE_REASON_BANNED);
  fprintf(stderr, "[kick_ban] PASS: player 2 banned (RECV_ERROR)\n");

  SocketContext_t waiting = {0};
  unsigned char token[RECONNECT_TOKEN_LEN] = {0};
  assert(!open_session(waiting_sock, 0, token, &waiting));
  assert(waiting.close_reason == CLOSE_REASON_BANNED);
  fprintf(stderr, "[kick_ban] PASS: waiting connection from banned IP rejected\n");

  assert(wait_for_turn(&socket_context[0], &game_state[0], &client_state[0],
                       game_settings[0].client_id, 3, true));
  assert(!game_state[0].player[2].is_connected);
  fprintf(stderr, "[kick_ban] PASS: draw passed on from the banned player\n");

  /* ─── KICK DURING THE ADMIN'S OWN DRAW ──────────────────────────────────
   * The server reads this player's messages in handle_draw.               */
  assert(wait_for_turn(&socket_context[3], &game_state[3], &client_state[3],
                       game_settings[3].client_id, 3, true));
  assert(send_kick_player(socket_context[3].sock, 4) == 0);
  assert(wait_for_close(&socket_context[4], &game_state[4], &client_state[4],
                        game_settings[4].client_id));
  assert(socket_context[4].close_reason == CLOSE_REASON_KICKED);
  dc_sleep_ms(n_ms);
  assert(wait_for_turn(&socket_context[0], &game_state[0], &client_state[0],
                       game_settings[0].client_id, 3, true));
  assert(send_discards_request_new_cards(socket_context[3].sock, NULL, 0) == 0);
  assert(wait_for_turn(&socket_context[0], &game_state[0], &client_state[0],
                       game_settings[0].client_id, 0, true));
  fprintf(stderr, "[kick_ban] PASS: player 3 kicked player 4 and then drew\n");

  /* ─── BAN RECONNECT TEST ────────────────────────────────────────────────
   * Player 2's IP (127.0.0.1) is now in the server's ban list.
   * The first connection goes through the client's join code. The second is a
   * raw socket that sends nothing, to see the server's side end cleanly after
   * the reason instead of with a reset.                                   */
  fprintf(stderr, "[kick_ban] testing reconnect from banned IP...\n");
  SocketContext_t refused = {0};
  assert(!test_open_session(test_port, &refused));
  assert(refused.close_reason == CLOSE_REASON_BANNED);

  tcpme_socket_t probe_sock = tcpme_connect("127.0.0.1", test_port);
  assert(tcpme_socket_valid(probe_sock));
  tcpme_set_timeout(probe_sock, SOCKET_IO_TIMEOUT_MS);
  const uint8_t want[] = {JOIN_REPLY_REFUSED, 0, 0, 0, 3, 0, MSG_CLOSE_REASON, CLOSE_REASON_BANNED};
  uint8_t got[sizeof(want)];
  assert(recv_all_tcp(probe_sock, got, sizeof(got)) == (int)sizeof(got));
  assert(memcmp(got, want, sizeof(want)) == 0);
  assert(tcpme_recv(probe_sock, got, 1) == 0);
  tcpme_close(probe_sock);
  fprintf(stderr, "[kick_ban] PASS: reconnect from banned IP refused with the reason\n");

  /* Clean up. */
  dc_sleep_ms(1000);
  for (int i = 0; i < N_CLIENTS; i++)
    socket_cleanup(&socket_context[i]);
  tcpme_quit();

  return 0;
}

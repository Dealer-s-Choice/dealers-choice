#include "00_test.h"

const uint32_t n_ms = 250;
int n_passes = 1;

bool wait_for_close(SocketContext_t *sc, GameState_t *gs, ClientState_t *cs, int8_t client_id) {
  const uint32_t start = dc_get_ticks();
  while (dc_get_ticks() - start < 10000) {
    ERecvStatus_t s = recv_game_state(sc, gs, cs, client_id);
    if (s == RECV_ERROR)
      return true;
    if (s == RECV_NOTHING)
      dc_sleep_ms(20);
  }
  return false;
}

/* The prompt to bet is a message of its own, sent after the turn. An action sent before
 * reading it would carry the number of an earlier prompt. */
static bool prompted(const ClientState_t *cs, int8_t client_id, bool draw_phase) {
  return cs->turn_id != client_id || draw_phase || cs->bet_check_fold || cs->call_raise_fold ||
         cs->call_complete_fold || cs->complete_check_fold;
}

bool wait_for_turn(SocketContext_t *sc, GameState_t *gs, ClientState_t *cs, int8_t client_id,
                   int8_t turn, bool draw_phase) {
  const uint32_t start = dc_get_ticks();
  while (dc_get_ticks() - start < 10000) {
    ERecvStatus_t s = recv_game_state(sc, gs, cs, client_id);
    if (s == RECV_ERROR)
      break;
    if (s == RECV_NOTHING) {
      if (cs->turn_id == turn && gs->draw_phase == draw_phase &&
          prompted(cs, client_id, draw_phase))
        return true;
      dc_sleep_ms(20);
    }
  }
  fprintf(stderr, "client %d: waited for turn %d draw %d; have turn %d draw %d\n", client_id, turn,
          draw_phase, cs->turn_id, gs->draw_phase);
  return false;
}

bool test_recv_settings(SocketContext_t *sc, GameSettings_t *settings) {
  const uint32_t start = dc_get_ticks();
  do {
    ERecvStatus_t s = recv_game_settings(sc->sock, sc->set, settings);
    if (s == RECV_SUCCESS)
      return true;
    if (s == RECV_ERROR)
      break;
    dc_sleep_ms(20);
  } while (dc_get_ticks() - start < 10000);
  fprintf(stderr, "no game settings received from the server\n");
  return false;
}

bool test_open_session(uint16_t port, SocketContext_t *out) {
  const uint32_t start = dc_get_ticks();
  do {
    tcpme_socket_t sock = tcpme_connect("127.0.0.1", port);
    if (tcpme_socket_valid(sock)) {
      tcpme_set_timeout(sock, SOCKET_IO_TIMEOUT_MS);
      unsigned char token[RECONNECT_TOKEN_LEN] = {0};
      return open_session(sock, 0, token, out);
    }
    dc_sleep_ms(100);
  } while (dc_get_ticks() - start < 10000);
  fprintf(stderr, "could not connect to the test server on port %d\n", port);
  return false;
}

bool test_join(uint16_t port, SocketContext_t *out, GameSettings_t *settings) {
  return test_open_session(port, out) && test_recv_settings(out, settings);
}

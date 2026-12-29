#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>

/* On Windows, SDL renames main to SDL_main, which rejects `int main(void)`. This
 * stops it, and must come before any SDL header. meson.build sets it for MSVC. */
#ifndef SDL_MAIN_HANDLED
#define SDL_MAIN_HANDLED
#endif

#ifndef DC_TEST_NO_GUI
#include "client.h"
#endif
#include "dc_config.h"
#include "dc_time.h"
#include "debug.h"
#include "game.h"
#include "net.h"
#include "server.h"
#include "util.h"

#define N_PLAYERS 3
#define STARTING_N_COINS 20000

extern const uint32_t n_ms;
extern int n_passes;

/* Read until the server closes this client's connection, for up to 10 s. */
bool wait_for_close(SocketContext_t *sc, GameState_t *gs, ClientState_t *cs, int8_t client_id);

/* Read until this client sees that it is `turn`'s move, in or out of a draw, for
 * up to 10 s: well under the 30 s action timeout. */
bool wait_for_turn(SocketContext_t *sc, GameState_t *gs, ClientState_t *cs, int8_t client_id,
                   int8_t turn, bool draw_phase);

/* Wait up to 10 s for the game settings, which carry this client's seat. */
bool test_recv_settings(SocketContext_t *sc, GameSettings_t *settings);

/* Connect and open a session. Retries for up to 10 s, since the server may still
 * be starting. A server in test mode then sends the game settings; a normal one
 * first expects the password and nick. */
bool test_open_session(uint16_t port, SocketContext_t *out);

/* Join a server in test mode the way the client does, without the client's
 * connecting screen, so these tests need no SDL, and receive the game settings.
 * tests/client_connect.c covers the client's own loop. */
bool test_join(uint16_t port, SocketContext_t *out, GameSettings_t *settings);

/* The port a socket test binds when DC_PORT isn't in the environment. tests/
 * meson.build owns port allocation and injects each test's unique port via
 * -DDC_TEST_DEFAULT_PORT, so a by-hand binary run picks the same port CI gave
 * it (and distinct tests never collide). This literal is only the safety net
 * for a test binary built without the define. */
#ifndef DC_TEST_DEFAULT_PORT
#define DC_TEST_DEFAULT_PORT 30000
#endif

/* Resolve the test server port: the DC_PORT env override when it names a valid
 * 1..65535 port, else the compile-time DC_TEST_DEFAULT_PORT. */
static inline uint16_t dc_test_port(void) {
  const char *env = getenv("DC_PORT");
  if (env) {
    unsigned long v = strtoul(env, NULL, 10);
    if (v > 0 && v <= 65535)
      return (uint16_t)v;
  }
  return DC_TEST_DEFAULT_PORT;
}

#define _MAIN_HEAD_                                                                                \
  int main(int argc, char *argv[]) {                                                               \
                                                                                                   \
    char *ptr_n_passes = getenv("DC_NPASSES");                                                     \
    if (ptr_n_passes)                                                                              \
      n_passes = atoi(ptr_n_passes);                                                               \
    else if (argc > 1)                                                                             \
      n_passes = atoi(argv[1]);

#define _MAIN_TAIL_                                                                                \
  return 0;                                                                                        \
  }

#define _SOCKET_CLEANUP_AND_NET_QUIT_                                                              \
  dc_sleep_ms(2000);                                                                               \
  for (int i = 0; i < N_PLAYERS; i++) {                                                            \
    socket_cleanup(&socket_context[i]);                                                            \
  }                                                                                                \
  tcpme_quit();

/* The player whose turn it is acts. These tests read a fixed number of messages at each
 * step, so the action prompt may still be unread: send no prompt number. */
#define _SEND_ACTION(action, amount)                                                               \
  do {                                                                                             \
    client_state[*turn_id].action_prompt = 0;                                                      \
    assert(send_player_action(&client_state[*turn_id], socket_context[*turn_id].sock, action,      \
                              amount) == 0);                                                       \
  } while (0)

#define _RECEIVE_GAME_STATE()                                                                      \
  dc_sleep_ms(n_ms);                                                                               \
  for (i = 0; i < N_PLAYERS; i++) {                                                                \
    recv_status = recv_game_state(&socket_context[i], &game_state[i], &client_state[i],            \
                                  game_settings[i].client_id);                                     \
    assert(recv_status != RECV_ERROR);                                                             \
    if (recv_status == RECV_NOTHING)                                                               \
      fprintf(stderr, "Received nothing\n");                                                       \
    assert(tcpme_socket_valid(socket_context[i].sock));                                            \
  }

/* Every client must have heard a real game state from the server before any test
 * logic runs. recv_game_state returning RECV_NOTHING leaves game_state[] as the
 * memset zeros it started as, and a zeroed dealer_id of 0 makes the dealer
 * assertion below pass vacuously -- the test then announces "Dealer 0 selecting
 * game" and sends MSG_GAME_SELECT as a dealer the server never named, which the
 * server logs as "Non-dealer client 0 sent MSG_GAME_SELECT (ignored)". The
 * failure then surfaces several asserts later against state the server never
 * populated. Requiring RECV_SUCCESS here turns that into a direct symptom
 * (#365). */
#define _REQUIRE_INITIAL_GAME_STATE()                                                              \
  for (int rq_i = 0; rq_i < N_PLAYERS; rq_i++) {                                                   \
    const uint32_t rq_start = dc_get_ticks();                                                      \
    ERecvStatus_t rq_status = RECV_NOTHING;                                                        \
    while (dc_get_ticks() - rq_start < 10000) {                                                    \
      rq_status = recv_game_state(&socket_context[rq_i], &game_state[rq_i], &client_state[rq_i],   \
                                  game_settings[rq_i].client_id);                                  \
      assert(rq_status != RECV_ERROR);                                                             \
      if (rq_status == RECV_SUCCESS)                                                               \
        break;                                                                                     \
      dc_sleep_ms(50);                                                                             \
    }                                                                                              \
    if (rq_status != RECV_SUCCESS) {                                                               \
      fprintf(stderr,                                                                              \
              "FATAL: no initial game state received from the server for client %d after 10s; "    \
              "the server never broadcast one (stalled, or the join did not complete)\n",          \
              rq_i);                                                                               \
      abort();                                                                                     \
    }                                                                                              \
  }

#define _SETUP_SOCKET_CONTEXT()                                                                    \
  if (tcpme_init() != 0) {                                                                         \
    fprintf(stderr, "tcpme_init failed: %s\n", tcpme_get_error());                                 \
    return 1;                                                                                      \
  }                                                                                                \
  GameSettings_t game_settings[N_PLAYERS] = {0};                                                   \
  GameState_t game_state[N_PLAYERS] = {0};                                                         \
  ClientState_t client_state[N_PLAYERS] = {0};                                                     \
  dc_test_mode = true;                                                                             \
  SocketContext_t socket_context[N_PLAYERS] = {0};                                                 \
                                                                                                   \
  ERecvStatus_t recv_status;                                                                       \
                                                                                                   \
  uint16_t test_port = dc_test_port();                                                             \
                                                                                                   \
  for (int i = 0; i < N_PLAYERS; i++) {                                                            \
    assert(test_join(test_port, &socket_context[i], &game_settings[i]));                           \
    dc_sleep_ms(n_ms);                                                                             \
  }                                                                                                \
                                                                                                   \
  _REQUIRE_INITIAL_GAME_STATE()                                                                    \
                                                                                                   \
  for (int game = 0; game < n_passes; game++) {                                                    \
    fprintf(stderr, "\n-#- game: %d\n", game);                                                     \
    dc_sleep_ms(n_ms);                                                                             \
    int i;                                                                                         \
                                                                                                   \
    _RECEIVE_GAME_STATE()                                                                          \
    _RECEIVE_GAME_STATE()                                                                          \
    _RECEIVE_GAME_STATE()                                                                          \
                                                                                                   \
    int8_t *dealer_id = &game_state[0].dealer_id;                                                  \
    const int expected_dealer_turn[] = {0, 1, 2};                                                  \
    assert(expected_dealer_turn[game] == *dealer_id);

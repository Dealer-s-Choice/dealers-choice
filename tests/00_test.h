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
#include "debug.h"
#include "game.h"
#include "net.h"
#include "server.h"
#include "util.h"

#define N_PLAYERS 3
#define STARTING_N_COINS 20000

extern const uint32_t n_ms;
extern int n_passes;

#ifndef DC_TEST_NO_GUI
/* Read until the server closes this client's connection, for up to 10 s. */
bool wait_for_close(SocketContext_t *sc, GameState_t *gs, ClientState_t *cs, int8_t client_id);

/* Read until this client sees that it is `turn`'s move, in or out of a draw, for
 * up to 10 s: well under the 30 s action timeout. */
bool wait_for_turn(SocketContext_t *sc, GameState_t *gs, ClientState_t *cs, int8_t client_id,
                   int8_t turn, bool draw_phase);
#endif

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
  SDL_Delay(2000);                                                                                 \
  for (int i = 0; i < N_PLAYERS; i++) {                                                            \
    socket_cleanup(&socket_context[i]);                                                            \
  }                                                                                                \
  tcpme_quit();                                                                                    \
  SDL_Quit();

#define _RECEIVE_GAME_STATE()                                                                      \
  SDL_Delay(n_ms);                                                                                 \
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
    const uint32_t rq_deadline = SDL_GetTicks() + 10000;                                           \
    ERecvStatus_t rq_status = RECV_NOTHING;                                                        \
    while (SDL_GetTicks() < rq_deadline) {                                                         \
      rq_status = recv_game_state(&socket_context[rq_i], &game_state[rq_i], &client_state[rq_i],   \
                                  game_settings[rq_i].client_id);                                  \
      assert(rq_status != RECV_ERROR);                                                             \
      if (rq_status == RECV_SUCCESS)                                                               \
        break;                                                                                     \
      SDL_Delay(50);                                                                               \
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
  if (SDL_Init(0) == -1) {                                                                         \
    fprintf(stderr, "SDL init failed: %s\n", SDL_GetError());                                      \
    return 1;                                                                                      \
  }                                                                                                \
  if (tcpme_init() != 0) {                                                                         \
    fprintf(stderr, "tcpme_init failed: %s\n", tcpme_get_error());                                 \
    SDL_Quit();                                                                                    \
    return 1;                                                                                      \
  }                                                                                                \
  GameSettings_t game_settings[N_PLAYERS] = {0};                                                   \
  GameState_t game_state[N_PLAYERS] = {0};                                                         \
  ClientState_t client_state[N_PLAYERS] = {0};                                                     \
  PlayerConfig_t player_config = get_player_config();                                              \
  CliArgs_t cli_args = {0};                                                                        \
                                                                                                   \
  dc_test_mode = true;                                                                             \
  SocketContext_t socket_context[N_PLAYERS] = {0};                                                 \
                                                                                                   \
  Path_t path = {0};                                                                               \
                                                                                                   \
  ERecvStatus_t recv_status;                                                                       \
                                                                                                   \
  uint16_t test_port = dc_test_port();                                                            \
                                                                                                   \
  for (int i = 0; i < N_PLAYERS; i++) {                                                            \
    get_socket_context_and_run_client(&player_config, &cli_args, "127.0.0.1", test_port, NULL,     \
                                      NULL, &path, NULL, &socket_context[i]);                      \
    assert(tcpme_socket_valid(socket_context[i].sock));                                            \
    recv_game_settings(socket_context[i].sock, socket_context[i].set, &game_settings[i]);          \
    SDL_Delay(n_ms);                                                                               \
  }                                                                                                \
                                                                                                   \
  _REQUIRE_INITIAL_GAME_STATE()                                                                    \
                                                                                                   \
  for (int game = 0; game < n_passes; game++) {                                                    \
    fprintf(stderr, "\n-#- game: %d\n", game);                                                     \
    SDL_Delay(n_ms);                                                                               \
    int i;                                                                                         \
                                                                                                   \
    _RECEIVE_GAME_STATE()                                                                          \
    _RECEIVE_GAME_STATE()                                                                          \
    _RECEIVE_GAME_STATE()                                                                          \
                                                                                                   \
    int8_t *dealer_id = &game_state[0].dealer_id;                                                  \
    const int expected_dealer_turn[] = {0, 1, 2};                                                  \
    assert(expected_dealer_turn[game] == *dealer_id);

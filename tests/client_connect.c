/* client_connect.c -- the client's own connect loop, which tries from a
 * background thread, joins a running server. The other tests that talk to a
 * server use test_join() instead, so they also build with -Dgui=false. */

#include "00_test.h"

int main(void) {
  assert(SDL_Init(0) == 0);
  assert(tcpme_init() == 0);
  dc_test_mode = true;

  PlayerConfig_t player_config = {.nick = "client_connect", .connect_attempts = 3};
  CliArgs_t cli_args = {0};
  Path_t path = {0};
  SocketContext_t socket_context = {0};
  get_socket_context_and_run_client(&player_config, &cli_args, "127.0.0.1", dc_test_port(), NULL,
                                    NULL, &path, NULL, &socket_context);
  assert(tcpme_socket_valid(socket_context.sock));

  /* The seat is only given out once the whole join has gone through. */
  GameSettings_t game_settings = {.client_id = -1};
  assert(test_recv_settings(&socket_context, &game_settings));
  assert(game_settings.client_id == 0);

  socket_cleanup(&socket_context);
  tcpme_quit();
  SDL_Quit();
  return 0;
}

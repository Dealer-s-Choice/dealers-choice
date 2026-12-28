/* client_connect.c -- the client's own connect loop, which tries from a
 * background thread. It joins a running server, and after a failure it asks
 * main() to show the connect screen again. The other tests that talk to a
 * server use test_join() instead, so they also build with -Dgui=false. */

#include "00_test.h"
#include "tcpme/tests/tcpme_test_helpers.h"

static int hang_up_thread(void *arg) {
  tcpme_socket_t peer;
  do
    peer = tc_accept_retry(*(tcpme_socket_t *)arg);
  while (!tcpme_socket_valid(peer));
  tcpme_close(peer);
  return 0;
}

static void test_failures_return_to_connect_screen(PlayerConfig_t *player_config,
                                                   const CliArgs_t *cli_args, Path_t *path) {
  /* Refused: nothing listens on loopback port 1. */
  assert(get_socket_context_and_run_client(player_config, cli_args, "127.0.0.1", 1, NULL, NULL,
                                           path, NULL, NULL));

  /* Accepted, then closed before the join is complete. */
  tcpme_socket_t listener = tcpme_listen("127.0.0.1", 0);
  assert(tcpme_socket_valid(listener));
  char addr[TCPME_ADDRPORTSTRLEN];
  assert(tcpme_get_local_addr(listener, addr, sizeof(addr)));
  SDL_Thread *thread = SDL_CreateThread(hang_up_thread, "hang_up", &listener);
  assert(thread);
  assert(get_socket_context_and_run_client(player_config, cli_args, "127.0.0.1",
                                           extract_port(addr), NULL, NULL, path, NULL, NULL));
  SDL_WaitThread(thread, NULL);
  tcpme_close(listener);
}

int main(void) {
  assert(SDL_Init(0) == 0);
  assert(tcpme_init() == 0);
  dc_test_mode = true;

  PlayerConfig_t player_config = {.nick = "client_connect", .connect_attempts = 1};
  CliArgs_t cli_args = {0};
  Path_t path = {0};
  test_failures_return_to_connect_screen(&player_config, &cli_args, &path);

  player_config.connect_attempts = 3;
  SocketContext_t socket_context = {.sock = TCPME_INVALID_SOCKET};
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

/* client_connect.c -- the client's own connect loop, which tries from a
 * background thread. It joins a running server, and after a failure it asks
 * main() to show the connect screen again and says why. The other tests that talk to a
 * server use test_join() instead, so they also build with -Dgui=false. */

#include "00_test.h"
#include "tcpme/tests/tcpme_test_helpers.h"

/* What a stand-in server sends to its one client before hanging up. */
typedef struct {
  tcpme_socket_t listener;
  const uint8_t *reply;
  int reply_len;
  bool read_first; /* a close with unread data would reset the connection */
} FakeServer_t;

static int fake_server_thread(void *arg) {
  FakeServer_t *fake = arg;
  tcpme_socket_t peer;
  do
    peer = tc_accept_retry(fake->listener);
  while (!tcpme_socket_valid(peer));
  if (fake->read_first) {
    GameProtocolHeader_t hdr;
    assert(recv_all_tcp(peer, &hdr, sizeof(hdr)) == (int)sizeof(hdr));
  }
  if (fake->reply_len > 0)
    assert(send_all_tcp(peer, fake->reply, (size_t)fake->reply_len) == 0);
  tcpme_close(peer);
  return 0;
}

static ECloseReason_t connect_to(PlayerConfig_t *player_config, const CliArgs_t *cli_args,
                                 Path_t *path, uint16_t port) {
  ECloseReason_t reason = CLOSE_REASON_NONE;
  assert(get_socket_context_and_run_client(player_config, cli_args, "127.0.0.1", port, NULL, NULL,
                                           path, NULL, NULL, &reason));
  return reason;
}

static void test_failures_return_to_connect_screen(PlayerConfig_t *player_config,
                                                   const CliArgs_t *cli_args, Path_t *path) {
  /* Refused: nothing listens on loopback port 1. */
  assert(connect_to(player_config, cli_args, path, 1) == CLOSE_REASON_UNREACHABLE);

  static const struct {
    uint8_t reply[8];
    int len;
    bool read_first;
    ECloseReason_t want;
  } cases[] = {
      {{0}, 0, false, CLOSE_REASON_JOIN_FAILED},
      {{JOIN_REPLY_VERSION_MISMATCH}, 1, true, CLOSE_REASON_VERSION_MISMATCH},
      {{JOIN_REPLY_REFUSED, 0, 0, 0, 3, 0, MSG_CLOSE_REASON, CLOSE_REASON_SERVER_FULL},
       8,
       true,
       CLOSE_REASON_SERVER_FULL},
      /* A reason from a newer server, and a frame that is cut short. */
      {{JOIN_REPLY_REFUSED, 0, 0, 0, 3, 0, MSG_CLOSE_REASON, 255},
       8,
       true,
       CLOSE_REASON_JOIN_FAILED},
      {{JOIN_REPLY_REFUSED, 0, 0, 0, 3}, 5, true, CLOSE_REASON_JOIN_FAILED},
  };
  tcpme_socket_t listener = tcpme_listen("127.0.0.1", 0);
  assert(tcpme_socket_valid(listener));
  char addr[TCPME_ADDRPORTSTRLEN];
  assert(tcpme_get_local_addr(listener, addr, sizeof(addr)));
  for (size_t i = 0; i < ARRAY_SIZE(cases); i++) {
    FakeServer_t fake = {listener, cases[i].reply, cases[i].len, cases[i].read_first};
    SDL_Thread *thread = SDL_CreateThread(fake_server_thread, "fake_server", &fake);
    assert(thread);
    const ECloseReason_t got = connect_to(player_config, cli_args, path, extract_port(addr));
    SDL_WaitThread(thread, NULL);
    if (got != cases[i].want)
      fprintf(stderr, "case %zu: reason %d, expected %d\n", i, got, cases[i].want);
    assert(got == cases[i].want);
  }
  tcpme_close(listener);
}

/* The real server, with every seat taken. */
static void test_full_server(PlayerConfig_t *player_config, const CliArgs_t *cli_args,
                             Path_t *path) {
  SocketContext_t seated[MAX_CLIENTS] = {0};
  GameSettings_t game_settings;
  /* Seat 0 is held for the client that just left, and goes to the last of these. */
  for (int i = 0; i < MAX_CLIENTS; i++)
    assert(test_join(dc_test_port(), &seated[i], &game_settings));
  assert(connect_to(player_config, cli_args, path, dc_test_port()) == CLOSE_REASON_SERVER_FULL);
  for (int i = 0; i < MAX_CLIENTS; i++)
    socket_cleanup(&seated[i]);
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
  ECloseReason_t reason;
  get_socket_context_and_run_client(&player_config, &cli_args, "127.0.0.1", dc_test_port(), NULL,
                                    NULL, &path, NULL, &socket_context, &reason);
  assert(tcpme_socket_valid(socket_context.sock));
  assert(reason == CLOSE_REASON_NONE);

  /* The seat is only given out once the whole join has gone through. */
  GameSettings_t game_settings = {.client_id = -1};
  assert(test_recv_settings(&socket_context, &game_settings));
  assert(game_settings.client_id == 0);

  socket_cleanup(&socket_context);
  test_full_server(&player_config, &cli_args, &path);
  tcpme_quit();
  SDL_Quit();
  return 0;
}

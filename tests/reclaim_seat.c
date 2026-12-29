/* reclaim_seat.c -- a player who comes back at another address of the same server
 * gets their seat back.
 *
 * Three clients join, and client 1 leaves. A new player must not get seat 1, which
 * is held. Client 1 then returns by IPv6, sees the same server id as before, and
 * presents the token it was given; it must get seat 1. */

#include "00_test.h"

static tcpme_socket_t connect_to(const char *host) {
  tcpme_socket_t sock = tcpme_connect(host, dc_test_port());
  if (tcpme_socket_valid(sock))
    tcpme_set_timeout(sock, SOCKET_IO_TIMEOUT_MS);
  return sock;
}

int main(void) {
  assert(tcpme_init() == 0);
  dc_test_mode = true;

  SocketContext_t first = {0}, leaver = {0}, third = {0}, newcomer = {0}, returned = {0};
  GameSettings_t settings;
  unsigned char token[RECONNECT_TOKEN_LEN] = {0};

  assert(test_join(dc_test_port(), &first, &settings));
  assert(settings.client_id == 0);

  assert(start_session(connect_to("127.0.0.1"), 0, &leaver));
  assert(claim_seat(&leaver, token));
  assert(test_recv_settings(&leaver, &settings));
  assert(settings.client_id == 1);
  assert(!reconnect_token_is_zero(token));

  assert(test_join(dc_test_port(), &third, &settings));
  assert(settings.client_id == 2);

  const uint32_t server_id = leaver.server_id;
  assert(third.server_id == server_id);
  socket_cleanup(&leaver);
  dc_sleep_ms(n_ms);

  assert(test_join(dc_test_port(), &newcomer, &settings));
  assert(settings.client_id == 3);

  tcpme_socket_t sock = connect_to("::1");
  if (!tcpme_socket_valid(sock)) {
    fprintf(stderr, "no IPv6 here: returning by IPv4\n");
    sock = connect_to("127.0.0.1");
  }
  assert(start_session(sock, 0, &returned));
  assert(returned.server_id == server_id);
  assert(claim_seat(&returned, token));
  assert(test_recv_settings(&returned, &settings));
  assert(settings.client_id == 1);

  socket_cleanup(&first);
  socket_cleanup(&third);
  socket_cleanup(&newcomer);
  socket_cleanup(&returned);
  tcpme_quit();
  return 0;
}

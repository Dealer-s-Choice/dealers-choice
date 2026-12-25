/*
 tests/sodium_compat.c

 Verifies that the authentication handshake completes successfully.

 A minimal server is run in a thread: it sends a nonce and receives the
 hash response.  The client side calls authenticate_with_server(), the
 real production function.  The server side just drains the bytes —
 the test asserts only that the handshake completes without error,
 exercising the protocol framing.
*/

#include <string.h>

#include "00_test.h"
#include "dc_time.h"
#include "tcpme/tests/tcpme_test_helpers.h" /* portable threads */

typedef struct {
  uint16_t port;
  int result;
} ServerArgs_t;

static TC_THREAD_FN server_thread(void *data) {
  ServerArgs_t *args = (ServerArgs_t *)data;
  args->result = -1;

  tcpme_socket_t server_sock = tcpme_listen("127.0.0.1", args->port);
  if (!tcpme_socket_valid(server_sock)) {
    fprintf(stderr, "server: listen failed: %s\n", tcpme_get_error());
    return TC_THREAD_RET;
  }

  tcpme_socket_t client = TCPME_INVALID_SOCKET;
  for (int i = 0; i < 50 && !tcpme_socket_valid(client); i++) {
    client = tcpme_accept(server_sock);
    dc_sleep_ms(50);
  }
  tcpme_close(server_sock);

  if (!tcpme_socket_valid(client)) {
    fprintf(stderr, "server: no client connected within timeout\n");
    return TC_THREAD_RET;
  }

  /* Send nonce — zeros are fine here; the server side only checks that
     HASH_SIZE bytes arrive, not whether they match. */
  unsigned char nonce[NONCE_SIZE];
  memset(nonce, 0, sizeof(nonce));
  if (send_all_tcp(client, nonce, NONCE_SIZE) != 0) {
    fprintf(stderr, "server: failed to send nonce\n");
    tcpme_close(client);
    return TC_THREAD_RET;
  }

  /* Receive the hash response — discard it; we only care that the client
     sends exactly HASH_SIZE bytes without hanging or erroring. */
  unsigned char hash[HASH_SIZE];
  int rc = recv_all_tcp(client, hash, HASH_SIZE);
  tcpme_close(client);

  args->result = (rc < 0) ? -1 : 0;
  return TC_THREAD_RET;
}

int main(int argc, char *argv[]) {
  (void)argc;
  (void)argv;
  if (tcpme_init() != 0) {
    fprintf(stderr, "tcpme_init failed: %s\n", tcpme_get_error());
    return 1;
  }

  uint16_t port = dc_test_port();

  ServerArgs_t server_args = {.port = port, .result = -1};
  tc_thread_t thread;
  assert(tc_thread_create(&thread, server_thread, &server_args) == 0);

  dc_sleep_ms(200);

  tcpme_socket_t sock = TCPME_INVALID_SOCKET;
  for (int i = 0; i < 20 && !tcpme_socket_valid(sock); i++) {
    sock = tcpme_connect("127.0.0.1", port);
    if (!tcpme_socket_valid(sock))
      dc_sleep_ms(100);
  }
  assert(tcpme_socket_valid(sock));

  int client_rc = authenticate_with_server(sock, "");
  tcpme_close(sock);

  tc_thread_join(thread);

  assert(client_rc == 0);
  assert(server_args.result == 0);

  fprintf(stderr, "sodium_compat: handshake OK (client=%d server=%d)\n", client_rc,
          server_args.result);

  tcpme_quit();
  return 0;
}

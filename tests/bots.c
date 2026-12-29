/*
 * bots.c -- bots that the server starts when an admin asks for one.
 *
 * In test mode every player is an admin. This test verifies that
 *
 *   1. a bot can be added, joins as a player, and is not an admin;
 *   2. a bot program that the server did not start is turned away;
 *   3. banning a bot removes it without banning its address;
 *   4. with the table full, a bot gives up its seat to a player, in the lobby and
 *      during a hand.
 */

#include "00_test.h"

#include "game.h"

#define N_CLIENTS 3

static SocketContext_t sc[N_CLIENTS];
static GameState_t gs[N_CLIENTS];
static ClientState_t cs[N_CLIENTS];
static GameSettings_t gset[N_CLIENTS];

static void drain(int n) {
  for (int i = 0; i < n; i++) {
    ERecvStatus_t s;
    while ((s = recv_game_state(&sc[i], &gs[i], &cs[i], gset[i].client_id)) == RECV_SUCCESS)
      ;
    assert(s == RECV_NOTHING);
  }
}

static int count_connected(void) {
  int n = 0;
  for (int i = 0; i < MAX_PLAYERS; i++)
    if (gs[0].player[i].is_connected)
      n++;
  return n;
}

static bool is_test_client(int seat, int n) {
  for (int i = 0; i < n; i++)
    if (gset[i].client_id == seat)
      return true;
  return false;
}

/* Keep `n` clients' connections read until player 0 sees `want` at the table. */
static bool wait_for_connected(int n, int want) {
  const uint32_t start = dc_get_ticks();
  while (dc_get_ticks() - start < 20000) {
    drain(n);
    if (count_connected() == want)
      return true;
    dc_sleep_ms(20);
  }
  fprintf(stderr, "[bots] waited for %d players, have %d\n", want, count_connected());
  return false;
}

static int find_bot(int n) {
  for (int i = 0; i < MAX_PLAYERS; i++)
    if (gs[0].player[i].is_connected && !is_test_client(i, n))
      return i;
  return -1;
}

int main(void) {
  assert(tcpme_init() == 0);
  const uint16_t port = dc_test_port();
  dc_test_mode = true;

  assert(test_join(port, &sc[0], &gset[0]));
  assert(wait_for_connected(1, 1));

  assert(send_add_bot(sc[0].sock) == 0);
  assert(wait_for_connected(1, 2));
  int bot = find_bot(1);
  assert(strcmp(gs[0].player[bot].nick, "Bot1") == 0);
  assert(gs[0].player[gset[0].client_id].is_admin);
  assert(!gs[0].player[bot].is_admin);

  unsigned char token[RECONNECT_TOKEN_LEN] = {1, 2, 3};
  SocketContext_t stranger = {0};
  assert(!bot_connect("127.0.0.1", port, "Bot9", token, &stranger));

  assert(send_ban_player(sc[0].sock, (int8_t)bot) == 0);
  assert(wait_for_connected(1, 1));

  /* All at once, before any of them has joined. */
  for (int i = 0; i < MAX_CLIENTS - 1; i++)
    assert(send_add_bot(sc[0].sock) == 0);
  assert(wait_for_connected(1, MAX_CLIENTS));
  /* There is no seat for this one. */
  assert(send_add_bot(sc[0].sock) == 0);

  /* Joining would fail here if the ban had been for the address. */
  assert(test_join(port, &sc[1], &gset[1]));
  dc_sleep_ms(500);
  drain(2);
  assert(count_connected() == MAX_CLIENTS);
  assert(gs[0].player[gset[1].client_id].is_admin); /* a player, not a bot */

  /* The dealer is player 0, who was here first. */
  assert(gs[0].dealer_id == gset[0].client_id);
  assert(send_game_select(sc[0].sock, game_choices[FIVE_CARD_DRAW].game_type, false) == 0);
  const uint32_t dealt = dc_get_ticks();
  while (gs[0].at_menu || !gs[0].player[gset[0].client_id].in || cs[0].turn_id < 0) {
    assert(dc_get_ticks() - dealt < 10000);
    drain(2);
    dc_sleep_ms(20);
  }

  assert(test_join(port, &sc[2], &gset[2]));
  dc_sleep_ms(500);
  drain(3);
  assert(count_connected() == MAX_CLIENTS);
  assert(gs[0].player[gset[2].client_id].is_admin);
  assert(!gs[0].player[gset[2].client_id].in); /* watches until the next hand */
  assert(gs[0].player[gset[0].client_id].in);

  for (int i = 0; i < N_CLIENTS; i++)
    socket_cleanup(&sc[i]);
  tcpme_quit();
  return 0;
}

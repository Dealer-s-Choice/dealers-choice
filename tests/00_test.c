#include "00_test.h"

const uint32_t n_ms = 250;
int n_passes = 1;

#ifndef DC_TEST_NO_GUI
bool wait_for_close(SocketContext_t *sc, GameState_t *gs, ClientState_t *cs, int8_t client_id) {
  const uint32_t deadline = SDL_GetTicks() + 10000;
  while (SDL_GetTicks() < deadline) {
    ERecvStatus_t s = recv_game_state(sc, gs, cs, client_id);
    if (s == RECV_ERROR)
      return true;
    if (s == RECV_NOTHING)
      SDL_Delay(20);
  }
  return false;
}

bool wait_for_turn(SocketContext_t *sc, GameState_t *gs, ClientState_t *cs, int8_t client_id,
                   int8_t turn, bool draw_phase) {
  const uint32_t deadline = SDL_GetTicks() + 10000;
  while (SDL_GetTicks() < deadline) {
    ERecvStatus_t s = recv_game_state(sc, gs, cs, client_id);
    if (s == RECV_ERROR)
      break;
    if (s == RECV_NOTHING) {
      if (cs->turn_id == turn && gs->draw_phase == draw_phase)
        return true;
      SDL_Delay(20);
    }
  }
  fprintf(stderr, "client %d: waited for turn %d draw %d; have turn %d draw %d\n", client_id, turn,
          draw_phase, cs->turn_id, gs->draw_phase);
  return false;
}
#endif

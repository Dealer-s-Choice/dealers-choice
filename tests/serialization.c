#include "00_test.h"

/* Round-trips every Player_t field the wire carries: identity, the four bool
 * flags, and the hand cards (face_val + suit). */
void test_player(void) {
  Player_t player = {0};
  player = (Player_t){.nick = "Foo",
                      .id = 1,
                      .coins = STARTING_N_COINS,
                      .in = true,
                      .winner = true,
                      .is_connected = true,
                      .is_admin = true};
  player.hand.card[0] = (DH_Card){.face_val = 10, .suit = 2};
  player.hand.card[1] = (DH_Card){.face_val = 13, .suit = 0};

  size_t size = 0;
  uint8_t *data = serialize_player(&player, &size);

  Player_t r = deserialize_player(data, size);

  free(data);

  assert(strcmp(r.nick, "Foo") == 0);
  assert(r.id == 1);
  assert(r.coins == STARTING_N_COINS);
  assert(r.in == true);
  assert(r.winner == true);
  assert(r.is_connected == true);
  assert(r.is_admin == true);
  assert(r.hand.card[0].face_val == 10 && r.hand.card[0].suit == 2);
  assert(r.hand.card[1].face_val == 13 && r.hand.card[1].suit == 0);
}

/* Round-trips every scalar GameState_t field plus two players with distinct
 * flags and cards, so a future field added to one side but not the other is
 * caught here. */
void test_game_state(void) {
  GameState_t game_state = (GameState_t){.pot = 500,
                                         .dealer_id = 2,
                                         .round_opener_id = 1,
                                         .at_menu = true,
                                         .player_count = 2,
                                         .raises_remaining = 3,
                                         .prev_bet_amount = 150,
                                         .winner_declared = true,
                                         .draw_phase = true,
                                         .player[0] = {.nick = "Foo",
                                                       .id = 0,
                                                       .coins = STARTING_N_COINS,
                                                       .in = true,
                                                       .is_admin = true},
                                         .player[1] = {.nick = "Bar",
                                                       .id = 1,
                                                       .coins = 42,
                                                       .winner = true}};
  game_state.player[1].hand.card[0] = (DH_Card){.face_val = 7, .suit = 3};

  uint32_t size = 0;
  uint8_t *data = serialize_game_state(&game_state, &size);

  GameState_t r = {0};
  bool ok = deserialize_game_state(data, size, &r);

  free(data);

  assert(ok);
  assert(r.pot == 500);
  assert(r.dealer_id == 2);
  assert(r.round_opener_id == 1);
  assert(r.at_menu == true);
  assert(r.player_count == 2);
  assert(r.raises_remaining == 3);
  assert(r.prev_bet_amount == 150);
  assert(r.winner_declared == true);
  assert(r.draw_phase == true);
  assert(strcmp(r.player[0].nick, "Foo") == 0);
  assert(r.player[0].id == 0);
  assert(r.player[0].coins == STARTING_N_COINS);
  assert(r.player[0].in && r.player[0].is_admin);
  assert(strcmp(r.player[1].nick, "Bar") == 0);
  assert(r.player[1].coins == 42);
  assert(r.player[1].winner == true);
  assert(r.player[1].hand.card[0].face_val == 7 && r.player[1].hand.card[0].suit == 3);
}

/* The client and the bot index arrays by player id, rank and suit, so values
 * from a hostile server must not survive the parse. */
void test_hostile_game_state(void) {
  GameState_t game_state = {0};
  game_state.player[1].id = 100;
  game_state.player[2].id = -3;
  DH_Card *sent = game_state.player[1].hand.card;
  sent[0] = (DH_Card){.face_val = 1000, .suit = 1};
  sent[1] = (DH_Card){.face_val = 5, .suit = 4};
  sent[2] = (DH_Card){.face_val = -7, .suit = 0};
  sent[3] = DH_card_back;
  sent[4] = DH_card_null;
  sent[5] = (DH_Card){.face_val = DH_CARD_KING, .suit = DH_SUIT_CLUBS};

  uint32_t size = 0;
  uint8_t *data = serialize_game_state(&game_state, &size);
  GameState_t r = {0};
  bool ok = deserialize_game_state(data, size, &r);
  free(data);

  assert(ok);
  for (int i = 0; i < MAX_PLAYERS; i++)
    assert(r.player[i].id == i);
  const DH_Card *got = r.player[1].hand.card;
  assert(DH_is_card_null(got[0]));
  assert(DH_is_card_null(got[1]));
  assert(DH_is_card_null(got[2]));
  assert(DH_is_card_back(got[3]));
  assert(DH_is_card_null(got[4]));
  assert(got[5].face_val == DH_CARD_KING && got[5].suit == DH_SUIT_CLUBS);
}

/* The settings as a client receives them. */
static GameSettings_t send_settings(uint8_t only_game, EDeucesRule_t rule) {
  GameSettings_t settings = {.client_id = 3, .only_game = only_game, .deuces_rule = rule};
  size_t size = 0;
  uint8_t *data = serialize_game_settings(&settings, &size);
  GameSettings_t r = deserialize_game_settings(data, size);
  free(data);
  assert(r.client_id == 3);
  return r;
}

void test_table_rules(void) {
  const uint8_t draw = game_choices[FIVE_CARD_DRAW].game_type;
  const uint8_t no_peek = game_choices[SEVEN_CARD_NO_PEEK].game_type;
  const uint8_t no_such_game = 0xFF;
  const struct {
    uint8_t only_game;
    EDeucesRule_t rule;
    uint8_t chosen;
    bool chosen_wild;
    uint8_t played;
    bool played_wild;
  } cases[] = {
      {0, DEUCES_DEALER, draw, true, draw, true},
      {0, DEUCES_DEALER, draw, false, draw, false},
      {0, DEUCES_DEALER, no_peek, true, no_peek, false},
      {0, DEUCES_OFF, draw, true, draw, false},
      {0, DEUCES_ON, draw, false, draw, true},
      {0, DEUCES_ON, no_peek, false, no_peek, false},
      {no_peek, DEUCES_DEALER, draw, true, no_peek, false},
      {draw, DEUCES_DEALER, no_peek, true, draw, true},
      {no_such_game, DEUCES_DEALER, draw, false, draw, false},
      {0, (EDeucesRule_t)9, draw, true, draw, true},
  };
  for (size_t i = 0; i < ARRAY_SIZE(cases); i++) {
    GameSettings_t settings = send_settings(cases[i].only_game, cases[i].rule);
    uint8_t game_type = cases[i].chosen;
    bool wild = cases[i].chosen_wild;
    apply_table_rules(&settings, &game_type, &wild);
    assert(game_type == cases[i].played);
    assert(wild == cases[i].played_wild);
  }
}

_MAIN_HEAD_

test_player();
test_game_state();
test_hostile_game_state();
test_table_rules();

_MAIN_TAIL_

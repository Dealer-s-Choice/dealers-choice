/* The bot counts ranks and suits in small arrays while choosing its discards. A
 * card back is legal on the wire, so a hostile server can deal them to the bot
 * in a draw game; they must not be counted. */

/* bot.c is a program, so take its static function by including it. */
#define main bot_main
#include "../src/bot.c"
#undef main

#include "00_test.h"

static void test_card_backs(bool lowball) {
  POKEVAL_Hand_9 hand;
  uint8_t discards[MAX_HAND_SIZE] = {0};
  for (int i = 0; i < MAX_HAND_SIZE; i++)
    hand.card[i] = DH_card_back;
  assert(bot_choose_discards(&hand, POKEVAL_HAND_SIZE, lowball, discards) == 0);

  /* One real card among the backs: a king, which lowball throws away. */
  hand.card[2] = (DH_Card){.face_val = DH_CARD_KING, .suit = DH_SUIT_CLUBS};
  uint8_t n = bot_choose_discards(&hand, POKEVAL_HAND_SIZE, lowball, discards);
  if (lowball)
    assert(n == 1 && discards[0] == 2);
}

_MAIN_HEAD_

test_card_backs(false);
test_card_backs(true);

_MAIN_TAIL_

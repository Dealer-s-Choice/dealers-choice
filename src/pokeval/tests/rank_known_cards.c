#include "00_test.h"

/* POKEVAL_rank_known_cards(): hands that are not complete yet. Empty slots and
 * card backs must never count as matching cards. */

#define C(f, s) {.face_val = (f), .suit = (s)}
#define BACK C(DH_CARD_BACK, DH_CARD_BACK)

/* Slots past n are empty, as the server sends them. */
static short rank(bool omaha, int32_t wild, const DH_Card *cards, size_t n) {
  POKEVAL_Hand_9 hand;
  for (size_t i = 0; i < 9; i++)
    hand.card[i] = i < n ? cards[i] : DH_card_null;
  return POKEVAL_rank_known_cards(&hand, omaha, wild);
}

#define EXPECT(want, omaha, wild, ...)                                                             \
  do {                                                                                             \
    const DH_Card cards_[] = {__VA_ARGS__};                                                        \
    assert(rank(omaha, wild, cards_, sizeof(cards_) / sizeof(cards_[0])) == (want));               \
  } while (0)

_MAIN_HEAD_

// Folded, or a no-peek hand with nothing flipped
assert(rank(false, 0, NULL, 0) == -1);
assert(rank(true, 0, NULL, 0) == -1);
EXPECT(-1, false, 0, BACK, BACK, BACK);
// Zeroed, as in a GameState_t that no server message has filled yet
EXPECT(-1, false, 0, C(0, 0), C(0, 0), C(0, 0), C(0, 0), C(0, 0));

// Four to a flush or straight is neither
EXPECT(POKEVAL_HIGH_CARD, false, 0, C(13, 0));
EXPECT(POKEVAL_HIGH_CARD, false, 0, C(7, 0), C(3, 1));
EXPECT(POKEVAL_PAIR, false, 0, C(1, 0), C(1, 1));
EXPECT(POKEVAL_HIGH_CARD, false, 0, C(5, 0), C(6, 0), C(7, 0), C(8, 0));
EXPECT(POKEVAL_TWO_PAIR, false, 0, C(9, 0), C(9, 1), C(4, 0), C(4, 2));

// Backs between known cards, below and above five known
EXPECT(POKEVAL_PAIR, false, 0, BACK, C(9, 0), BACK, C(9, 1), BACK);
EXPECT(POKEVAL_FLUSH, false, 0, C(1, 0), BACK, C(9, 0), C(4, 0), C(6, 0), C(12, 0), BACK);

// Deuces wild
EXPECT(POKEVAL_HIGH_CARD, false, DH_CARD_TWO, C(2, 0));
EXPECT(POKEVAL_PAIR, false, DH_CARD_TWO, C(2, 0), C(13, 0));
EXPECT(POKEVAL_THREE_OF_A_KIND, false, DH_CARD_TWO, C(2, 0), C(13, 0), C(13, 1));

// Omaha plays exactly two hole cards: three of a kind in the hole is a pair
EXPECT(POKEVAL_HIGH_CARD, true, 0, C(13, 0), C(9, 1), C(6, 1), C(3, 2));
EXPECT(POKEVAL_PAIR, true, 0, C(9, 0), C(9, 1), C(9, 2), C(4, 0));
EXPECT(POKEVAL_HIGH_CARD, true, 0, C(13, 0), C(9, 1), C(6, 1), C(3, 2), C(12, 3), C(7, 0), C(2, 1));
EXPECT(POKEVAL_FLUSH, true, 0, C(1, 0), C(9, 0), C(5, 2), C(4, 1), C(3, 0), C(12, 0), C(7, 0));

_MAIN_TAIL_

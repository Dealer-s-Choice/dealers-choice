/*
 widgets/card.h
 https://github.com/Dealer-s-Choice/dealers_choice

 MIT License

 Copyright (c) 2025,2026 Andy Alt

 Permission is hereby granted, free of charge, to any person obtaining a copy
 of this software and associated documentation files (the "Software"), to deal
 in the Software without restriction, including without limitation the rights
 to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 copies of the Software, and to permit persons to whom the Software is
 furnished to do so, subject to the following conditions:

 The above copyright notice and this permission notice shall be included in all
 copies or substantial portions of the Software.

 THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 SOFTWARE.

*/

#ifndef __CARD_WIDGET_H
#define __CARD_WIDGET_H

#include "ui_widget.h"
#include <SDL2/SDL_ttf.h>

#define SIZEOF_CARD_TEXT 20

/* A selected card is drawn this much higher, so that it stands out without relying on
 * color. With its border it fills the space below the dashboard: btn_hand_gap, less the
 * dashboard's edge (timer_border). */
#define CARD_SELECTED_RAISE 7

typedef struct {
  UIWidget_t base; /* base.hovered and base.selected are used for interaction */
  /* text[] is kept for debug / external observers; rendering goes through
   * card_text_atlas_get(face_val, suit) so the string itself is no longer
   * on the render hot path. */
  char text[SIZEOF_CARD_TEXT];
  /* Card identity used by the atlas lookup in card_widget_render.
   * Set by make_human_readable_card() when the card slot is populated;
   * unused when is_back or is_null. */
  int face_val;
  int suit;
  bool is_back;
  bool is_null;
  bool is_wild;
  bool is_winning;
  bool is_shaded; /* local player's own card that is hidden from other players
                   * (stud hole cards); drawn with a strip of the card back (#64) */
  bool my_card;   /* true when this card belongs to the local player */
  TTF_Font *font; /* kept for the card-back animated patterns that still
                   * compute glyph metrics; not used for face rendering. */
} CardWidget_t;

void card_widget_init(CardWidget_t *cw, TTF_Font *font);

/* Where the card is drawn: base.rect, or higher when it is selected. */
SDL_Rect card_widget_drawn_rect(const CardWidget_t *cw);

void card_widget_select_back_for_game(bool still_only);

/* Use one particular card back. False if there is none with that index. */
bool card_widget_select_back(int index);

/* Whether the card back in use is animated, so that it must be drawn every frame. */
bool card_widget_back_moves(void);

void card_widget_draw_back(SDL_Renderer *renderer, const SDL_Rect *card_rect);

#endif

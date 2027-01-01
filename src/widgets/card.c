/*
 widgets/card.c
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

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "card.h"
#include "card_text_atlas.h"
#include "deckhandler.h"
#include "globals_gui.h"
#include "graphics.h"
#include "util.h"

// Card back pattern/color selection
typedef struct {
  SDL_Color base_color;
  SDL_Color border_color;
  SDL_Color pattern_color;
  int pattern_type;
} CardBackStyle_t;

// pattern_type comments: 0: rays, 1: studs, 2: diagonal stripes, 3: fans, 4: crosshatch,
//                        5: lava lamp, 6: sunset, 7: horse, 8: ocean waves,
//                        9: cynodont, 10: prehistoric sea
enum { FIRST_ANIMATED_PATTERN = 5 }; /* from here on they change with the time */
static CardBackStyle_t card_back_styles[] = {
    {{0, 0, 128, 255}, {255, 255, 255, 255}, {200, 200, 255, 255}, 0},   // blue rays
    {{128, 0, 0, 255}, {255, 255, 255, 255}, {255, 200, 200, 255}, 0},   // red rays
    {{128, 0, 0, 255}, {255, 255, 255, 255}, {255, 200, 200, 255}, 1},   // red studs
    {{150, 96, 0, 255}, {255, 255, 255, 255}, {255, 244, 190, 255}, 1},  // amber studs
    {{0, 0, 128, 255}, {255, 255, 255, 255}, {200, 200, 255, 255}, 2},   // blue diagonal stripes
    {{128, 64, 0, 255}, {255, 255, 255, 255}, {255, 200, 128, 255}, 2},  // orange diagonal stripes
    {{74, 10, 28, 255}, {74, 10, 28, 255}, {236, 190, 92, 255}, 3},      // gold fans
    {{128, 0, 128, 255}, {255, 255, 255, 255}, {255, 200, 255, 255}, 4}, // purple crosshatch
    {{0, 0, 0, 255}, {0, 0, 0, 255}, {0, 0, 0, 255}, 5},                 // lava lamp (animated)
    {{0, 0, 0, 255}, {0, 0, 0, 255}, {0, 0, 0, 255}, 6},                 // sunset (animated)
    {{0, 0, 0, 255}, {0, 0, 0, 255}, {0, 0, 0, 255}, 7},                 // horse walking (animated)
    {{0, 0, 0, 255}, {0, 0, 0, 255}, {0, 0, 0, 255}, 8},                 // ocean waves (animated)
    {{0, 0, 0, 255}, {0, 0, 0, 255}, {0, 0, 0, 255}, 9},  // cynodont walking (animated)
    {{0, 0, 0, 255}, {0, 0, 0, 255}, {0, 0, 0, 255}, 10}, // prehistoric sea (animated)
};

static int selected_card_back = -1;

/* The only part of a card back to draw, or NULL for all of it. */
static const SDL_Rect *visible_part = NULL;

static void clip_to_card(SDL_Renderer *renderer, const SDL_Rect *card) {
  SDL_Rect clip = *card;
  if (visible_part)
    SDL_IntersectRect(card, visible_part, &clip);
  SDL_RenderSetClipRect(renderer, &clip);
}

void card_widget_select_back_for_game(bool still_only) {
  do
    selected_card_back = pcg32_boundedrand_r(&rng, ARRAY_SIZE(card_back_styles));
  while (still_only && card_widget_back_moves());
}

bool card_widget_select_back(int index) {
  if (index < 0 || index >= (int)ARRAY_SIZE(card_back_styles))
    return false;
  selected_card_back = index;
  return true;
}

static Uint8 mix(int from, int to, float amount) {
  return (Uint8)((float)from + (float)(to - from) * amount);
}

static SDL_Color mix_color(SDL_Color from, SDL_Color to, float amount) {
  return (SDL_Color){mix(from.r, to.r, amount), mix(from.g, to.g, amount),
                     mix(from.b, to.b, amount), 255};
}

/* Wax in a glass of liquid, lit from below. Each blob adds to a field that is
 * strongest at its centre, and there is wax wherever the sum passes a threshold,
 * so blobs that come close grow a neck and melt together. A pool at the bottom
 * and a thin layer at the top are part of the same field, so blobs rise out of
 * one and settle in the other. */
static void draw_lava_lamp(SDL_Renderer *renderer, const SDL_Rect *card) {
  static const struct {
    float speed, phase_y, phase_x, home_x, radius; /* the last two in card sizes */
  } blobs[] = {
      {0.42f, 0.0f, 1.3f, 0.20f, 0.17f}, {0.31f, 2.2f, 0.7f, 0.42f, 0.21f},
      {0.53f, 4.1f, 2.1f, 0.58f, 0.13f}, {0.37f, 5.3f, 4.2f, 0.80f, 0.19f},
      {0.61f, 1.2f, 3.0f, 0.70f, 0.10f},
  };
  /* Liquid, the glow around the wax, then the wax from its edge to its middle. */
  static const struct {
    float threshold;
    SDL_Color top, bottom;
  } bands[] = {
      {0.0f, {34, 6, 66, 255}, {128, 18, 92, 255}},
      {0.72f, {84, 12, 70, 255}, {176, 44, 62, 255}},
      {1.0f, {186, 26, 58, 255}, {236, 92, 14, 255}},
      {1.35f, {232, 52, 48, 255}, {255, 160, 26, 255}},
      {2.3f, {255, 98, 70, 255}, {255, 222, 92, 255}},
  };

  const float t = (float)SDL_GetTicks() * 0.001f;
  const float w = (float)card->w, h = (float)card->h;
  float x[ARRAY_SIZE(blobs)], y[ARRAY_SIZE(blobs)], stretch[ARRAY_SIZE(blobs)];
  for (size_t i = 0; i < ARRAY_SIZE(blobs); i++) {
    const float angle = t * blobs[i].speed + blobs[i].phase_y;
    x[i] = w * (blobs[i].home_x + 0.09f * sinf(t * blobs[i].speed * 0.6f + blobs[i].phase_x));
    y[i] = h * (0.53f + 0.50f * sinf(angle));
    stretch[i] = 1.0f + 0.5f * fabsf(cosf(angle)); /* longest when moving fastest */
  }

  for (int py = 0; py < card->h; py++) {
    const float depth = (float)py / h;
    const float pool = 0.10f / (1.04f - depth), ceiling = 0.035f / (0.04f + depth);
    size_t run_band = 0;
    int run_start = 0;
    for (int px = 0; px <= card->w; px++) {
      size_t band = 0;
      if (px < card->w) {
        float field = pool * pool + ceiling * ceiling;
        for (size_t i = 0; i < ARRAY_SIZE(blobs); i++) {
          const float r = blobs[i].radius * h;
          const float dx = (float)px - x[i], dy = ((float)py - y[i]) / stretch[i];
          field += r * r / (dx * dx + dy * dy + 1.0f);
        }
        while (band + 1 < ARRAY_SIZE(bands) && field > bands[band + 1].threshold)
          band++;
      }
      if (px > run_start && (band != run_band || px == card->w)) {
        const SDL_Color top = bands[run_band].top, bottom = bands[run_band].bottom;
        SDL_SetRenderDrawColor(renderer, mix(top.r, bottom.r, depth), mix(top.g, bottom.g, depth),
                               mix(top.b, bottom.b, depth), 255);
        SDL_RenderDrawLine(renderer, card->x + run_start, card->y + py, card->x + px - 1,
                           card->y + py);
        run_start = px;
      }
      run_band = band;
    }
  }

  SDL_SetRenderDrawColor(renderer, 20, 2, 38, 255);
  SDL_RenderDrawRect(renderer, card);
}

/* A line, because SDL scales a point down to nothing when the window is smaller than
 * the logical size. A rectangle one pixel wide or high vanishes in the same way. */
static void draw_dot(SDL_Renderer *renderer, int x, int y) {
  SDL_RenderDrawLine(renderer, x, y, x, y);
}

static void set_color(SDL_Renderer *renderer, SDL_Color c) {
  SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a);
}

/* An animal seen from the side, facing right. Positions are pixels from its left
 * end and heights are pixels above the ground. */
typedef struct {
  struct {
    int x, back, belly;
  } outline[14];
  int outline_count;
  int hip_x[2]; /* hind, front */
  int hip_h, knee_h;
  int knee_bend; /* how far the hind knees point forward and the elbows back */
  int stride, foot_len;
  float step_speed;
  SDL_Color coat, dark, pale, foot;
} Walker_t;

static void draw_walker_legs(SDL_Renderer *renderer, const Walker_t *a, int left, int ground,
                             float t, bool near_side) {
  for (int leg = 0; leg < 2; leg++) {
    /* A trot: each hind leg moves with the front leg of the other side. */
    const float phase = t * a->step_speed + ((leg == 1) != near_side ? (float)M_PI : 0.0f);
    const int swing = (int)((float)a->stride * sinf(phase));
    const int lift = cosf(phase) > 0.3f ? 1 : 0;
    const int hip = left + a->hip_x[leg] + (near_side ? 0 : 3);
    const int knee = hip + (leg == 0 ? a->knee_bend : -a->knee_bend) + swing / 2;
    const int foot = hip + swing;

    set_color(renderer, near_side ? a->coat : a->dark);
    for (int k = 0; k < 4; k++)
      gfx_draw_line(renderer, hip + k - 1, ground - a->hip_h, knee + (k + 1) / 2,
                    ground - a->knee_h - lift);
    for (int k = 0; k < 3; k++)
      gfx_draw_line(renderer, knee + k, ground - a->knee_h - lift, foot + k, ground - lift);
    set_color(renderer, near_side ? a->foot : a->dark);
    const SDL_Rect sole = {foot, ground - lift - 1, a->foot_len, 2};
    SDL_RenderFillRect(renderer, &sole);
  }
}

static void draw_walker(SDL_Renderer *renderer, const Walker_t *a, int left, int ground, float t) {
  draw_walker_legs(renderer, a, left, ground, t, false);
  for (int i = 0; i + 1 < a->outline_count; i++) {
    const int x0 = a->outline[i].x, x1 = a->outline[i + 1].x;
    for (int x = x0; x < x1; x++) {
      const float along = (float)(x - x0) / (float)(x1 - x0);
      const int back = ground - mix(a->outline[i].back, a->outline[i + 1].back, along);
      const int belly = ground - mix(a->outline[i].belly, a->outline[i + 1].belly, along);
      set_color(renderer, a->coat);
      SDL_RenderDrawLine(renderer, left + x, back, left + x, belly);
      set_color(renderer, a->dark);
      draw_dot(renderer, left + x, back);
      set_color(renderer, a->pale);
      draw_dot(renderer, left + x, belly);
    }
  }
  draw_walker_legs(renderer, a, left, ground, t, true);
}

/* Sky that changes from `top` to `horizon`, above a strip of ground. */
static void draw_scene(SDL_Renderer *renderer, const SDL_Rect *card, SDL_Color top,
                       SDL_Color horizon, SDL_Color ground, int ground_h) {
  for (int y = 0; y < card->h; y++) {
    const float d = (float)y / (float)card->h;
    SDL_SetRenderDrawColor(renderer, mix(top.r, horizon.r, d), mix(top.g, horizon.g, d),
                           mix(top.b, horizon.b, d), 255);
    SDL_RenderDrawLine(renderer, card->x, card->y + y, card->x + card->w - 1, card->y + y);
  }
  set_color(renderer, ground);
  const SDL_Rect strip = {card->x, card->y + card->h - ground_h, card->w, ground_h};
  SDL_RenderFillRect(renderer, &strip);
}

/* The left end of an animal that crosses the card from left to right, forever. */
static int walk_position(const SDL_Rect *card, int length, float t, float speed) {
  return card->x - length + (int)fmodf(t * speed, (float)(card->w + length));
}

static void draw_horse(SDL_Renderer *renderer, const SDL_Rect *card) {
  static const Walker_t horse = {
      .outline = {{6, 21, 17},
                  {8, 25, 14},
                  {12, 27, 13},
                  {18, 26, 13},
                  {26, 25, 13},
                  {32, 27, 12},
                  {36, 29, 13},
                  {39, 33, 18},
                  {42, 37, 23},
                  {45, 39, 28},
                  {48, 38, 29},
                  {52, 34, 27},
                  {56, 30, 25},
                  {58, 28, 26}},
      .outline_count = 14,
      .hip_x = {11, 33},
      .hip_h = 15,
      .knee_h = 8,
      .knee_bend = 0,
      .stride = 6,
      .foot_len = 4,
      .step_speed = 4.5f,
      .coat = {150, 84, 38, 255},
      .dark = {88, 46, 20, 255},
      .pale = {176, 112, 62, 255},
      .foot = {40, 28, 20, 255},
  };
  const SDL_Color hair = {38, 20, 10, 255};
  const float t = (float)SDL_GetTicks() * 0.001f;
  const int left = walk_position(card, 60, t, 14.0f);
  const int ground = card->y + card->h - 5;

  clip_to_card(renderer, card);
  draw_scene(renderer, card, (SDL_Color){96, 166, 226, 255}, (SDL_Color){196, 226, 240, 255},
             (SDL_Color){62, 142, 50, 255}, 11);
  SDL_SetRenderDrawColor(renderer, 40, 108, 34, 255);
  for (int x = 2; x < card->w; x += 7)
    gfx_draw_line(renderer, card->x + x, card->y + card->h - 11, card->x + x + 1,
                  card->y + card->h - 13);

  /* Behind the body, so that the tail grows out of the rump. */
  const int sway = (int)(2.0f * sinf(t * 1.8f));
  set_color(renderer, hair);
  for (int k = 0; k < 4; k++) {
    gfx_draw_line(renderer, left + 5 + k, ground - 24 + k / 2, left + 2 + k, ground - 17);
    gfx_draw_line(renderer, left + 2 + k, ground - 17, left + 1 + k + sway, ground - 7);
  }

  draw_walker(renderer, &horse, left, ground, t);

  set_color(renderer, hair);
  for (int k = 0; k < 4; k++) /* mane, then forelock */
    gfx_draw_line(renderer, left + 34 + k, ground - 29 + k, left + 43 + k / 2, ground - 40 + k);
  gfx_draw_line(renderer, left + 46, ground - 39, left + 48, ground - 36);
  set_color(renderer, horse.coat); /* ears */
  SDL_RenderDrawLine(renderer, left + 44, ground - 39, left + 44, ground - 42);
  SDL_RenderDrawLine(renderer, left + 45, ground - 39, left + 45, ground - 41);
  SDL_SetRenderDrawColor(renderer, 240, 232, 220, 255); /* blaze */
  gfx_draw_line(renderer, left + 51, ground - 34, left + 55, ground - 30);
  SDL_SetRenderDrawColor(renderer, 12, 8, 6, 255);
  const SDL_Rect eye = {left + 48, ground - 35, 2, 2};
  SDL_RenderFillRect(renderer, &eye);
  draw_dot(renderer, left + 56, ground - 27); /* nostril */
  SDL_RenderSetClipRect(renderer, visible_part);
}

/* A small, furry relative of the first mammals, with low, bent legs. */
static void draw_cynodont(SDL_Renderer *renderer, const SDL_Rect *card) {
  static const Walker_t cynodont = {
      .outline = {{0, 5, 4},
                  {6, 7, 5},
                  {13, 11, 7},
                  {18, 15, 6},
                  {24, 17, 5},
                  {34, 16, 5},
                  {40, 17, 6},
                  {44, 19, 9},
                  {47, 22, 11},
                  {51, 22, 11},
                  {54, 19, 11},
                  {59, 17, 12},
                  {60, 15, 13}},
      .outline_count = 13,
      .hip_x = {21, 40},
      .hip_h = 8,
      .knee_h = 4,
      .knee_bend = 3,
      .stride = 4,
      .foot_len = 6,
      .step_speed = 5.0f,
      .coat = {124, 74, 38, 255},
      .dark = {66, 36, 18, 255},
      .pale = {186, 134, 84, 255},
      .foot = {98, 56, 28, 255},
  };
  const float t = (float)SDL_GetTicks() * 0.001f;
  const int left = walk_position(card, 60, t, 12.0f);
  const int ground = card->y + card->h - 5;

  clip_to_card(renderer, card);
  draw_scene(renderer, card, (SDL_Color){236, 150, 84, 255}, (SDL_Color){250, 214, 150, 255},
             (SDL_Color){162, 96, 52, 255}, 9);
  SDL_SetRenderDrawColor(renderer, 70, 104, 44, 255);
  for (int x = 3; x < card->w; x += 13) /* ferns */
    for (int k = -3; k <= 3; k++)
      gfx_draw_line(renderer, card->x + x, ground - 4, card->x + x + k, ground - 9 + abs(k));

  draw_walker(renderer, &cynodont, left, ground, t);

  SDL_SetRenderDrawColor(renderer, 250, 240, 200, 255);
  const SDL_Rect eye = {left + 52, ground - 18, 2, 2};
  SDL_RenderFillRect(renderer, &eye);
  SDL_SetRenderDrawColor(renderer, 10, 8, 6, 255);
  draw_dot(renderer, left + 53, ground - 18);
  const SDL_Rect nose = {left + 58, ground - 16, 2, 2};
  SDL_RenderFillRect(renderer, &nose);
  set_color(renderer, cynodont.dark); /* mouth */
  SDL_RenderDrawLine(renderer, left + 52, ground - 13, left + 59, ground - 13);
  SDL_SetRenderDrawColor(renderer, 255, 250, 235, 255); /* canine tooth */
  SDL_RenderDrawLine(renderer, left + 56, ground - 12, left + 56, ground - 10);
  SDL_RenderSetClipRect(renderer, visible_part);
}

/* One character per pixel: g green, m dark green, l pale, t tan, d dark brown,
 * w white, k black. Any other character is transparent. */
static void draw_sprite(SDL_Renderer *renderer, const char *const *rows, int n_rows, int x, int y,
                        bool facing_left) {
  for (int row = 0; row < n_rows; row++) {
    const int width = (int)strlen(rows[row]);
    for (int col = 0; col < width; col++) {
      switch (rows[row][col]) {
      case 'g':
        SDL_SetRenderDrawColor(renderer, 104, 132, 70, 255);
        break;
      case 'm':
        SDL_SetRenderDrawColor(renderer, 58, 80, 42, 255);
        break;
      case 'l':
        SDL_SetRenderDrawColor(renderer, 206, 206, 146, 255);
        break;
      case 't':
        SDL_SetRenderDrawColor(renderer, 206, 146, 84, 255);
        break;
      case 'd':
        SDL_SetRenderDrawColor(renderer, 104, 58, 30, 255);
        break;
      case 'w':
        SDL_SetRenderDrawColor(renderer, 255, 250, 240, 255);
        break;
      case 'k':
        SDL_SetRenderDrawColor(renderer, 10, 10, 20, 255);
        break;
      default:
        continue;
      }
      draw_dot(renderer, x + (facing_left ? width - 1 - col : col), y + row);
    }
  }
}

/* A coiled shell with the animal's arms at its opening, on the right or left. */
static void draw_ammonite(SDL_Renderer *renderer, int cx, int cy, float t, bool facing_left) {
  const int radius = 8, dir = facing_left ? -1 : 1;
  SDL_SetRenderDrawColor(renderer, 246, 168, 150, 255);
  for (int i = 0; i < 5; i++)
    for (int k = 0; k < 8; k++) {
      const float wave = sinf(t * 3.0f - (float)k * 0.6f + (float)i) * (float)k * 0.14f;
      draw_dot(renderer, cx + dir * (6 + k), cy + 2 + i + (int)lroundf(wave));
    }
  for (int dy = -radius; dy <= radius; dy++) {
    for (int dx = -radius; dx <= radius; dx++) {
      const float dist = sqrtf((float)(dx * dx + dy * dy));
      if (dist > (float)radius + 0.3f)
        continue;
      const float turn = atan2f((float)dy, (float)(dir * dx)) / (2.0f * (float)M_PI);
      const float across = dist / 3.4f - turn + 2.0f; /* whole numbers lie on the coil's seam */
      const bool seam = across - floorf(across) < 0.30f || dist > (float)radius - 0.6f;
      const bool rib = (int)floorf((turn + 1.0f) * 16.0f) % 2 == 0 && dist > 3.0f;
      if (seam)
        SDL_SetRenderDrawColor(renderer, 112, 58, 34, 255);
      else if (rib)
        SDL_SetRenderDrawColor(renderer, 214, 152, 92, 255);
      else
        SDL_SetRenderDrawColor(renderer, 246, 214, 158, 255);
      draw_dot(renderer, cx + dx, cy + dy);
    }
  }
  SDL_SetRenderDrawColor(renderer, 246, 168, 150, 255); /* head and eye */
  const SDL_Rect head = {cx + (facing_left ? -8 : 6), cy + 2, 3, 5};
  SDL_RenderFillRect(renderer, &head);
  SDL_SetRenderDrawColor(renderer, 10, 10, 20, 255);
  draw_dot(renderer, cx + dir * 7, cy + 3);
}

/* A tiktaalik, an ammonite and a trilobite. */
static void draw_prehistoric_sea(SDL_Renderer *renderer, const SDL_Rect *card) {
  static const char *const tiktaalik[2][10] = {
      {"......................kk.......", "......................wkg......",
       ".m.......mmmm.......gggggggg...", "mmm...mmgggggmmm..gggggggggggg.",
       ".mmmmmggggggggggggggggggggggggg", "..mggggmggmggmggmggggggggglllll",
       "..mmmggggggggggggggggllllllll..", ".mm...lllgggllllllggglll.......",
       ".m......mggm.....mggm..........", ".......mmm......mmm............"},
      {"......................kk.......", "......................wkg......",
       ".........mmmm.......gggggggg...", "..m...mmgggggmmm..gggggggggggg.",
       "..mmmmggggggggggggggggggggggggg", "..mggggmggmggmggmggggggggglllll",
       "..mmmggggggggggggggggllllllll..", "..m...lllgggllllllggglll.......",
       ".........mggm.....mggm.........", "..........mmm......mmm........."},
  };
  static const char *const trilobite[2][6] = {
      {"....ddddd........", "..ddtdtdtddd...m.", ".dtdtdtdtdttkd.m.", "dtdtdtdtdttttdm..",
       "dddddddddddddd...", ".d.d.d.d.d.d....."},
      {"....ddddd........", "..ddtdtdtddd.....", ".dtdtdtdtdttkd.mm", "dtdtdtdtdttttdm..",
       "dddddddddddddd...", "..d.d.d.d.d.d...."},
  };
  const float t = (float)SDL_GetTicks() * 0.001f;
  const float w = (float)card->w, h = (float)card->h;
  const int gravel = card->y + card->h - 7;

  clip_to_card(renderer, card);
  draw_scene(renderer, card, (SDL_Color){64, 178, 214, 255}, (SDL_Color){12, 62, 122, 255},
             (SDL_Color){196, 164, 110, 255}, 7);
  for (int x = 0; x < card->w; x++) {
    SDL_SetRenderDrawColor(renderer, 214, 244, 250, 255); /* the surface */
    draw_dot(renderer, card->x + x, card->y + 2 + (int)lroundf(sinf((float)x * 0.25f + t * 1.5f)));
    if (x % 3 == 0) { /* pebbles */
      SDL_SetRenderDrawColor(renderer, 142, 108, 70, 255);
      draw_dot(renderer, card->x + x, gravel + 1 + x * 5 % 6);
    }
  }

  static const struct {
    int x, height;
  } plants[] = {{5, 24}, {9, 16}, {68, 14}, {73, 28}};
  for (size_t i = 0; i < ARRAY_SIZE(plants); i++) {
    for (int k = 0; k < plants[i].height; k++) {
      const float sway = sinf(t * 1.2f + (float)k * 0.22f + (float)i) * (float)k * 0.10f;
      const int x = card->x + plants[i].x * card->w / 80 + (int)lroundf(sway);
      SDL_SetRenderDrawColor(renderer, 34, (Uint8)(120 + k * 3), 62, 255);
      SDL_RenderDrawLine(renderer, x, gravel - k, x + 1, gravel - k);
      if (k % 4 == 2) /* a leaf, left and right in turn */
        gfx_draw_line(renderer, x, gravel - k, x + (k % 8 == 2 ? -3 : 4), gravel - k - 1);
    }
  }

  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
  for (int i = 0; i < 4; i++) { /* bubbles */
    const float rise = fmodf(t * 0.16f + (float)i * 0.27f, 1.0f);
    const SDL_Rect bubble = {card->x + card->w / 2 + (int)(3.0f * sinf(t * 2.0f + (float)i * 2.0f)),
                             gravel - (int)(rise * (h - 10.0f)), 2 + i % 2, 2 + i % 2};
    SDL_SetRenderDrawColor(renderer, 226, 246, 255, 170);
    SDL_RenderDrawRect(renderer, &bubble);
  }

  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);

  /* Each keeps to its own depth. An ammonite swims shell first. */
  draw_ammonite(renderer, card->x + (int)(w * (0.5f + 0.34f * sinf(t * 0.35f))),
                card->y + (int)(h * (0.27f + 0.05f * sinf(t * 1.4f))), t, cosf(t * 0.35f) > 0.0f);
  draw_sprite(renderer, trilobite[(int)(t * 4.0f) % 2], 6,
              card->x + (int)((w - 17.0f) * (0.5f + 0.45f * sinf(t * 0.21f + 2.0f))), gravel - 3,
              cosf(t * 0.21f + 2.0f) < 0.0f);
  draw_sprite(renderer, tiktaalik[(int)(t * 3.0f) % 2], 10,
              card->x + (int)((w - 31.0f) * (0.5f + 0.48f * sinf(t * 0.45f + 1.0f))),
              card->y + (int)(h * (0.54f + 0.04f * sinf(t * 0.9f))), cosf(t * 0.45f + 1.0f) < 0.0f);

  SDL_SetRenderDrawColor(renderer, 16, 34, 52, 255);
  SDL_RenderDrawRect(renderer, card);
  SDL_RenderSetClipRect(renderer, visible_part);
}

/* The shade at a point of the card: an index into the colours. The patterns are
 * designed for a card of ART_W by ART_H, and x and y are in that size. */
enum { ART_W = 80, ART_H = 50 };
typedef int (*ShadeAt_t)(float x, float y, float t);

/* Fill the card from a function. A pattern that does not move is worked out for the
 * first card, then kept, since only one card back is in use at a time. */
static void draw_shaded(SDL_Renderer *renderer, const SDL_Rect *card, const SDL_Color *colors,
                        ShadeAt_t shade_at, float t, bool moves) {
  static struct {
    ShadeAt_t shade_at;
    int w, h;
    Uint8 *shade;
  } kept;

  if (moves || kept.shade_at != shade_at || kept.w != card->w || kept.h != card->h) {
    if (kept.w != card->w || kept.h != card->h) {
      SDL_free(kept.shade);
      kept.shade = SDL_malloc((size_t)card->w * (size_t)card->h);
      kept.w = kept.shade ? card->w : 0;
      kept.h = card->h;
    }
    if (!kept.shade)
      return;
    kept.shade_at = shade_at;
    for (int row = 0; row < card->h; row++)
      for (int col = 0; col < card->w; col++)
        kept.shade[row * card->w + col] =
            (Uint8)shade_at(((float)col + 0.5f) * ART_W / (float)card->w,
                            ((float)row + 0.5f) * ART_H / (float)card->h, t);
  }

  /* Shade 0 is the background. Neighbours of one shade are drawn as one line, which
   * is much faster than drawing dots. */
  set_color(renderer, colors[0]);
  SDL_RenderFillRect(renderer, card);
  for (int row = 0; row < card->h; row++) {
    const Uint8 *shade = &kept.shade[row * card->w];
    for (int start = 0, end; start < card->w; start = end) {
      for (end = start + 1; end < card->w && shade[end] == shade[start]; end++)
        ;
      if (shade[start] == 0)
        continue;
      set_color(renderer, colors[shade[start]]);
      SDL_RenderDrawLine(renderer, card->x + start, card->y + row, card->x + end - 1,
                         card->y + row);
    }
  }
}

enum { TONES = 3 }; /* the steps from the first colour to the second in draw_two_tone() */

/* `amount` goes from 0 to 1 over the width of a soft edge. */
static int tone(float amount) {
  return (int)lroundf((TONES - 1) * fmaxf(0.0f, fminf(1.0f, amount)));
}

/* Dark rays on a light card, running from the bottom left corner to the top right
 * one. They spread out on the way, and are thinner the farther they spread. */
static int ray_shade(float x, float y, float t) {
  (void)t;
  x /= ART_W;
  y /= ART_H;
  const float along = (x + 1.0f - y) * 0.5f, side = (1.0f - y - x) * 0.5f;
  const float width = sqrtf(along * (1.0f - along));
  const float spread = width > 0.0f ? fminf(fabsf(side) / width, 1.0f) : 0.0f;
  const float ray = spread * 5.5f;
  const float off_center = fabsf(ray - roundf(ray)); /* 0.5 is halfway between two rays */
  const float edge = 0.48f - 0.38f * sqrtf(spread);

  return tone((off_center - edge) * width * 10.0f + 0.5f);
}

enum { STUD_CARD, STUD_SHADOW, STUD_DARK, STUD_MID, STUD_LIGHT, STUD_SHINE, STUD_SHADES };

/* Rows of round studs that stand out from the card, lit from the top left. */
static int stud_shade(float x, float y, float t) {
  (void)t;
  const float radius = 5.2f, step_x = 10.5f, step_y = 13.0f;
  const float px = x - ART_W / 2.0f, py = y - ART_H / 2.0f; /* from the middle */
  const float right = ART_W - x, below = ART_H - y;
  if (fminf(fminf(right, x), fminf(below, y)) < 2.0f) /* a raised edge */
    return fminf(x, y) < fminf(right, below) ? STUD_LIGHT : STUD_SHADOW;

  int shade = STUD_CARD;
  for (int row = -1; row <= 1; row++) {
    for (int col = -3; col <= 3; col++) {
      if ((row + col) % 2 != 0)
        continue;
      const float dx = (px - (float)col * step_x) / radius;
      const float dy = (py - (float)row * step_y) / radius;
      const float flat = dx * dx + dy * dy;
      if (flat <= 1.0f) {
        const float light = -0.50f * dx - 0.58f * dy + 0.64f * sqrtf(1.0f - flat);
        return light > 0.93f   ? STUD_SHINE
               : light > 0.66f ? STUD_LIGHT
               : light > 0.28f ? STUD_MID
                               : STUD_DARK;
      }
      const float sx = dx - 0.42f, sy = dy - 0.48f;
      if (sx * sx + sy * sy <= 1.0f)
        shade = STUD_SHADOW;
    }
  }
  return shade;
}

/* Rows of fans, each row in front of the one above it. */
static int fan_shade(float x, float y, float t) {
  (void)t;
  const float radius = ART_W / 6.0f, row_h = ART_H / 4.0f;
  for (int row = 5; row >= 0; row--) {
    const float up = ((float)row * row_h - y) / radius;
    if (up < 0.0f)
      continue;
    const float place = (x / radius + (float)(row % 2)) * 0.5f;
    const float side = (place - roundf(place)) * 2.0f;
    const float dist = sqrtf(side * side + up * up);
    if (dist > 1.0f)
      continue;
    if (dist > 0.70f) /* a dark gap, then the rim */
      return tone((dist - 0.86f) * 13.0f + 0.5f);
    if (dist < 0.24f)
      return TONES - 1;
    const float rib = atan2f(up, side) * 7.0f / (float)M_PI;
    return tone((0.25f - fabsf(rib - floorf(rib) - 0.5f)) * dist * 12.0f + 0.5f);
  }
  return 0;
}

static void draw_two_tone(SDL_Renderer *renderer, const SDL_Rect *card, ShadeAt_t shade_at,
                          SDL_Color from, SDL_Color to) {
  SDL_Color shades[TONES];
  for (int i = 0; i < TONES; i++)
    shades[i] = mix_color(from, to, (float)i / (TONES - 1));
  draw_shaded(renderer, card, shades, shade_at, 0.0f, false);
  set_color(renderer, from);
  SDL_RenderDrawRect(renderer, card);
}

static void draw_studs(SDL_Renderer *renderer, const SDL_Rect *card, SDL_Color base,
                       SDL_Color light) {
  const SDL_Color black = {0, 0, 0, 255}, white = {255, 255, 255, 255};
  const SDL_Color shades[STUD_SHADES] = {
      [STUD_CARD] = base,
      [STUD_SHADOW] = mix_color(base, black, 0.55f),
      [STUD_DARK] = mix_color(base, light, 0.12f),
      [STUD_MID] = mix_color(base, light, 0.42f),
      [STUD_LIGHT] = mix_color(base, light, 0.75f),
      [STUD_SHINE] = mix_color(light, white, 0.6f),
  };
  draw_shaded(renderer, card, shades, stud_shade, 0.0f, false);
}

enum { SEA_TROUGH, SEA_BACK, SEA_GLOW = 4, SEA_LACE, SEA_FOAM };

/* The sea from above, looking down at about 45 degrees, with waves rolling
 * towards the viewer. */
static int sea_shade(float x, float y, float t) {
  /* Farther water, at the top, looks smaller. */
  const float scale = 1.45f - 0.6f * y / ART_H;
  const float depth = y * scale;
  const float across = (x - ART_W / 2.0f) * scale;
  const float bend = sinf(across * 0.075f + t * 0.35f);
  const float ripple = sinf(across * 0.19f - depth * 0.11f + t * 0.9f);
  const float phase = depth / 21.0f - across * 0.008f - t * 0.32f + 0.20f * bend + 0.07f * ripple;
  const float wave = floorf(phase);
  const float p = phase - wave; /* 0 is a crest, and just above 0 is its front */
  /* How strongly this part of the crest breaks. */
  const float power = 0.5f + 0.5f * sinf(across * 0.06f + wave * 2.4f + t * 0.25f);

  if (p < 0.05f + 0.13f * power)
    return SEA_FOAM;
  if (p < 0.20f + 0.10f * power)
    return SEA_GLOW;
  if (p < 0.46f)
    return SEA_TROUGH;
  if (p > 1.0f - 0.34f * power && /* broken foam left behind the crest */
      sinf(across * 0.8f + p * 9.0f) + sinf(p * 38.0f - across * 0.45f) > 0.85f)
    return SEA_LACE;
  return SEA_BACK + (int)((p - 0.46f) / 0.54f * 2.99f);
}

static void draw_ocean_waves(SDL_Renderer *renderer, const SDL_Rect *card) {
  static const SDL_Color shades[] = {
      [SEA_TROUGH] = {8, 50, 98, 255},     [SEA_BACK] = {12, 72, 124, 255},
      [SEA_BACK + 1] = {20, 96, 148, 255}, [SEA_BACK + 2] = {34, 124, 170, 255},
      [SEA_GLOW] = {70, 168, 194, 255},    [SEA_LACE] = {150, 212, 220, 255},
      [SEA_FOAM] = {246, 252, 255, 255},
  };
  draw_shaded(renderer, card, shades, sea_shade, (float)SDL_GetTicks() * 0.001f, true);
  SDL_SetRenderDrawColor(renderer, 8, 36, 72, 255);
  SDL_RenderDrawRect(renderer, card);
}

static void fill_ellipse(SDL_Renderer *renderer, int cx, int cy, int rx, int ry) {
  for (int dy = -ry; dy <= ry; dy++) {
    const float up = (float)dy / ((float)ry + 0.5f);
    const int dx = (int)lroundf((float)rx * sqrtf(1.0f - up * up));
    SDL_RenderDrawLine(renderer, cx - dx, cy + dy, cx + dx, cy + dy);
  }
}

/* An afternoon, a sunset and a night in 30 seconds, then a quick dawn. */
static void draw_sunset(SDL_Renderer *renderer, const SDL_Rect *card) {
  static const struct {
    float at; /* 0 is the start of the 30 seconds, 1 is the end */
    SDL_Color top, horizon, cloud;
  } sky[] = {
      {0.00f, {62, 128, 212, 255}, {156, 204, 236, 255}, {246, 250, 255, 255}},
      {0.35f, {84, 122, 198, 255}, {212, 190, 200, 255}, {250, 240, 240, 255}},
      {0.55f, {126, 98, 170, 255}, {250, 180, 126, 255}, {252, 206, 190, 255}},
      {0.70f, {122, 56, 112, 255}, {252, 122, 40, 255}, {252, 146, 92, 255}},
      {0.80f, {52, 30, 80, 255}, {186, 66, 44, 255}, {142, 66, 88, 255}},
      {0.88f, {12, 12, 42, 255}, {52, 26, 56, 255}, {38, 26, 58, 255}},
      {0.95f, {6, 8, 28, 255}, {16, 16, 42, 255}, {18, 18, 44, 255}},
      {1.00f, {62, 128, 212, 255}, {156, 204, 236, 255}, {246, 250, 255, 255}},
  };
  static const struct {
    float speed, phase;
    int y, half_w;
  } clouds[] = {{0.025f, 0.10f, 11, 14}, {0.018f, 0.55f, 21, 9}};
  static const SDL_Point stars[] = {
      {5, 5}, {20, 8}, {35, 3}, {55, 12}, {70, 6}, {12, 18}, {45, 22}, {62, 15}, {28, 25},
  };
  const float t = (float)SDL_GetTicks() * 0.001f;
  const float ph = fmodf(t, 30.0f) / 30.0f;
  size_t n = 0;
  while (n + 2 < ARRAY_SIZE(sky) && ph >= sky[n + 1].at)
    n++;
  const float part = (ph - sky[n].at) / (sky[n + 1].at - sky[n].at);
  const SDL_Color top = mix_color(sky[n].top, sky[n + 1].top, part);
  const SDL_Color horizon = mix_color(sky[n].horizon, sky[n + 1].horizon, part);
  const SDL_Color cloud = mix_color(sky[n].cloud, sky[n + 1].cloud, part);
  const SDL_Color ground = {10, 12, 16, 255};

  clip_to_card(renderer, card);
  draw_scene(renderer, card, top, horizon, ground, 8);
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

  if (ph > 0.84f) { /* stars, each twinkling in its own time */
    const float shown = fminf((ph - 0.84f) / 0.06f, 1.0f) * fminf((1.0f - ph) / 0.04f, 1.0f);
    for (size_t i = 0; i < ARRAY_SIZE(stars); i++) {
      const float twinkle = 0.75f + 0.25f * sinf(t * 4.0f + (float)i * 2.3f);
      SDL_SetRenderDrawColor(renderer, 255, 255, 210, (Uint8)(255.0f * shown * twinkle));
      draw_dot(renderer, card->x + stars[i].x, card->y + stars[i].y);
    }
  }

  /* The sun comes in at the top left and sinks behind the hill on the right. */
  const int sun_x = card->x + (int)((0.15f + ph * 0.70f) * (float)card->w);
  const int sun_y = card->y - 8 + (int)(ph * 1.24f * (float)card->h);
  const float low = fmaxf(0.0f, fminf(1.0f, (ph - 0.35f) / 0.40f));
  const SDL_Color sun =
      mix_color((SDL_Color){255, 240, 150, 255}, (SDL_Color){255, 112, 24, 255}, low);
  if (ph < 0.90f) {
    for (int ring = 3; ring >= 1; ring--) { /* glow */
      SDL_SetRenderDrawColor(renderer, sun.r, sun.g, sun.b, 38);
      fill_ellipse(renderer, sun_x, sun_y, 5 + ring * 3, 5 + ring * 3);
    }
    set_color(renderer, sun);
    fill_ellipse(renderer, sun_x, sun_y, 5, 5);
  }

  for (size_t i = 0; i < ARRAY_SIZE(clouds); i++) {
    const int half_w = clouds[i].half_w;
    const float along = fmodf(clouds[i].phase + t * clouds[i].speed, 1.0f);
    const int x = card->x + (int)(along * (float)(card->w + half_w * 2)) - half_w;
    const int y = card->y + clouds[i].y;
    /* A lit top over a base that is closer to the colour of the sky. */
    for (int layer = 0; layer < 2; layer++) {
      set_color(renderer, layer ? cloud : mix_color(cloud, top, 0.35f));
      fill_ellipse(renderer, x, y + 1 - layer, half_w - layer * 2, 2);
      fill_ellipse(renderer, x - half_w / 3, y - 1 - layer, half_w / 3, 2 + half_w / 9);
      fill_ellipse(renderer, x + half_w / 4, y - 2 - layer, half_w / 3, 2 + half_w / 7);
    }
  }
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);

  set_color(renderer, ground);
  for (int px = 0; px < card->w; px++) {
    const float along = (float)px / (float)card->w;
    const int height = 7 + (int)lroundf(6.0f * along * along * (3.0f - 2.0f * along));
    SDL_RenderDrawLine(renderer, card->x + px, card->y + card->h - height, card->x + px,
                       card->y + card->h - 1);
  }
  const int tree_x = card->x + card->w / 6, tree_y = card->y + card->h - 7;
  const SDL_Rect trunk = {tree_x, tree_y - 5, 2, 6};
  SDL_RenderFillRect(renderer, &trunk);
  fill_ellipse(renderer, tree_x - 1, tree_y - 7, 5, 3);
  fill_ellipse(renderer, tree_x + 2, tree_y - 10, 4, 3);
  SDL_RenderSetClipRect(renderer, visible_part);
}

bool card_widget_back_moves(void) {
  const int style_idx = selected_card_back >= 0 ? selected_card_back : 0;
  return card_back_styles[style_idx].pattern_type >= FIRST_ANIMATED_PATTERN;
}

void card_widget_draw_back(SDL_Renderer *renderer, const SDL_Rect *card_rect) {
  const int style_idx = selected_card_back >= 0 ? selected_card_back : 0;
  CardBackStyle_t style = card_back_styles[style_idx];

  // Fill card with base color
  SDL_SetRenderDrawColor(renderer, style.base_color.r, style.base_color.g, style.base_color.b,
                         style.base_color.a);
  SDL_RenderFillRect(renderer, card_rect);

  // Draw border
  SDL_SetRenderDrawColor(renderer, style.border_color.r, style.border_color.g, style.border_color.b,
                         style.border_color.a);
  SDL_RenderDrawRect(renderer, card_rect);

  SDL_SetRenderDrawColor(renderer, style.pattern_color.r, style.pattern_color.g,
                         style.pattern_color.b, style.pattern_color.a);
  int spacing = 8;
  switch (style.pattern_type) {
  case 0: // rays
    draw_two_tone(renderer, card_rect, ray_shade, style.base_color, style.pattern_color);
    break;
  case 1: // studs
    draw_studs(renderer, card_rect, style.base_color, style.pattern_color);
    break;
  case 2: { // diagonal stripes (strictly inside border)
    // Offset by 1 to stay inside the border
    int left = card_rect->x + 1;
    int top = card_rect->y + 1;
    int right = card_rect->x + card_rect->w - 2;
    int bottom = card_rect->y + card_rect->h - 2;
    int w = right - left;
    int h = bottom - top;
    for (int x = -h; x <= w; x += spacing) {
      int x1 = left + (x < 0 ? 0 : x);
      int y1 = top + (x < 0 ? -x : 0);
      int x2 = left + (x + h <= w ? x + h : w);
      int y2 = top + (x + h <= w ? h : h - (x + h - w));
      gfx_draw_line(renderer, x1, y1, x2, y2);
    }
    break;
  }
  case 3: // art deco fans
    draw_two_tone(renderer, card_rect, fan_shade, style.base_color, style.pattern_color);
    break;
  case 4: { // crosshatch
    int left = card_rect->x + 1;
    int top = card_rect->y + 1;
    int right = card_rect->x + card_rect->w - 2;
    int bottom = card_rect->y + card_rect->h - 2;
    int w = right - left;
    int h = bottom - top;
    // Diagonal lines: top-left to bottom-right
    for (int x = -h; x <= w; x += spacing) {
      int x1 = left + (x < 0 ? 0 : x);
      int y1 = top + (x < 0 ? -x : 0);
      int x2 = left + (x + h <= w ? x + h : w);
      int y2 = top + (x + h <= w ? h : h - (x + h - w));
      gfx_draw_line(renderer, x1, y1, x2, y2);
    }
    // Diagonal lines: top-right to bottom-left
    for (int x = 0; x <= w + h; x += spacing) {
      int x1 = left + (x <= w ? x : w);
      int y1 = top + (x <= w ? 0 : x - w);
      int x2 = left + (x - h >= 0 ? x - h : 0);
      int y2 = top + (x - h >= 0 ? h : x);
      gfx_draw_line(renderer, x1, y1, x2, y2);
    }
    break;
  }
  case 5: // lava lamp (animated)
    draw_lava_lamp(renderer, card_rect);
    break;
  case 6: // sunset (animated)
    draw_sunset(renderer, card_rect);
    break;
  case 7: // horse walking (animated)
    draw_horse(renderer, card_rect);
    break;
  case 8: // ocean waves (animated)
    draw_ocean_waves(renderer, card_rect);
    break;
  case 9: // cynodont walking (animated)
    draw_cynodont(renderer, card_rect);
    break;
  case 10: // prehistoric sea (animated)
    draw_prehistoric_sea(renderer, card_rect);
    break;
  default:
    break;
  }
}

/* A strip of the card back along the bottom of a card that only the local player can see
 * (#64). It shows the middle of the back, where the pictures have their figures. */
static void draw_hidden_strip(SDL_Renderer *renderer, const SDL_Rect *card, int height) {
  const int top = card->y + card->h - height;
  const SDL_Rect strip = {card->x, top, card->w, height};
  const SDL_Rect back = {card->x, top + (height - card->h) / 2, card->w, card->h};
  visible_part = &strip;
  SDL_RenderSetClipRect(renderer, visible_part);
  card_widget_draw_back(renderer, &back);
  visible_part = NULL;
  SDL_RenderSetClipRect(renderer, NULL);

  SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
  SDL_RenderDrawLine(renderer, card->x, top - 1, card->x + card->w - 1, top - 1);
}

SDL_Rect card_widget_drawn_rect(const CardWidget_t *cw) {
  SDL_Rect rect = cw->base.rect;
  if (cw->base.selected)
    rect.y -= CARD_SELECTED_RAISE;
  return rect;
}

static void card_widget_render(UIWidget_t *w) {
  CardWidget_t *cw = (CardWidget_t *)w;
  SDL_Renderer *renderer = g_sdl_context->renderer;

  if (cw->is_null)
    return;
  if (cw->is_back) {
    card_widget_draw_back(renderer, &w->rect);
    return;
  }

  const SDL_Rect card = card_widget_drawn_rect(cw);

  // Draw white card box
  SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
  SDL_RenderFillRect(renderer, &card);

  // Highlight winning cards: gold tint + 3D bevel border (5× thickness).
  if (cw->is_winning) {
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 255, 200, 0, 110); // translucent gold fill
    SDL_RenderFillRect(renderer, &card);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);

    /* Raised-bevel effect drawn outside the card rect: bright gold on
     * top/left edges, dark brown on bottom/right edges.  t=0 is the ring
     * immediately adjacent to the card boundary; t=B-1 is the outermost. */
    const int B = 4;
    for (int t = 0; t < B; t++) {
      int x1 = card.x - t - 1;
      int y1 = card.y - t - 1;
      int x2 = card.x + card.w + t;
      int y2 = card.y + card.h + t;

      SDL_SetRenderDrawColor(renderer, 255, 215, 0, 255); // bright gold — highlight
      SDL_RenderDrawLine(renderer, x1, y1, x2, y1);       // top
      SDL_RenderDrawLine(renderer, x1, y1, x1, y2);       // left

      SDL_SetRenderDrawColor(renderer, 130, 80, 0, 255); // dark brown — shadow
      SDL_RenderDrawLine(renderer, x1, y2, x2, y2);      // bottom
      SDL_RenderDrawLine(renderer, x2, y1, x2, y2);      // right
    }
  }

  if (w->selected)
    mark_selected(renderer, &card);

  const int strip_h = cw->is_shaded ? card.h / 5 : 0;
  if (strip_h > 0)
    draw_hidden_strip(renderer, &card, strip_h);

  // Draw card border
  SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
  SDL_RenderDrawRect(renderer, &card);

  /* Look up the pre-rendered face + suit textures from the atlas built
   * at GUI startup.  Face is TTF-rendered with the suit colour baked
   * in; suit is loaded white-on-transparent from SVG and tinted here
   * via SDL_SetTextureColorMod.  The suit texture is oversized (96px
   * native) and rendered at a smaller display size below — SDL
   * downscales it cleanly each frame. */
  CardAtlasEntry_t entry;
  if (!card_text_atlas_get(cw->face_val, cw->suit, &entry)) {
    return;
  }
  int gap = 2;
  /* Suit display size: 3/5 of card height, square aspect.  Bigger
   * than the face letter so the suit reads at a glance, but with
   * enough card-edge margin not to feel crowded. */
  const int suit_disp = (g_layout_cfg.card_h * 3) / 5;
  int pair_w = entry.face_w + gap + suit_disp;
  int pair_x = card.x + (g_layout_cfg.card_w - pair_w) / 2;
  /* Keep at least a small left margin on wide faces ("10") that would
   * otherwise sit flush against the card border once centered.  When
   * we clamp, also pull the suit closer to the face so the card
   * doesn't crowd the right edge either. */
  const int min_left_margin = 5;
  if (pair_x - card.x < min_left_margin) {
    pair_x = card.x + min_left_margin;
    gap = 0;
  }
  const int face_area_h = g_layout_cfg.card_h - strip_h;
  SDL_Rect face_rect = {pair_x, card.y + (face_area_h - entry.face_h) / 2, entry.face_w,
                        entry.face_h};
  SDL_Rect suit_rect = {pair_x + entry.face_w + gap, card.y + (face_area_h - suit_disp) / 2,
                        suit_disp, suit_disp};
  SDL_RenderCopy(renderer, entry.face, NULL, &face_rect);
  if (cw->suit == DH_SUIT_HEARTS || cw->suit == DH_SUIT_DIAMONDS)
    SDL_SetTextureColorMod(entry.suit, 200, 0, 0);
  else
    SDL_SetTextureColorMod(entry.suit, 0, 0, 0);
  SDL_RenderCopy(renderer, entry.suit, NULL, &suit_rect);
}

static void card_widget_destroy(UIWidget_t *w) { free(w); }

void card_widget_init(CardWidget_t *cw, TTF_Font *font) {
  *cw = (CardWidget_t){0};
  cw->font = font;
  cw->base.rect.w = g_layout_cfg.card_w;
  cw->base.rect.h = g_layout_cfg.card_h;
  cw->base.render = card_widget_render;
  cw->base.destroy = card_widget_destroy;
}

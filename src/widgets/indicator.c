/*
 indicator.c
 https://github.com/Dealer-s-Choice/dealers_choice

 MIT License

 Copyright (c) 2026 Andy Alt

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

#include "graphics.h"
#include "indicator.h"
#include "text.h"
#include "ui_widget.h"

/* The pill is a grid of COLS by ROWS points: CAP columns for each round end, and
 * the rest for the straight part. From the top and from the bottom, the rows are:
 *   0  the outside of the border, transparent, so that the border ends softly
 *      (SDL does not antialias shapes)
 *   1  the border, which waves and fades
 *   2  the edge of the solid middle, which the text stays inside */
enum { CAP = 10, COLS = 2 * CAP + 26, ROWS = 9 };

/* Distances from the center, where 1 is half the pill's height. */
#define SOLID 0.72f
#define BORDER 0.94f
#define WAVE 0.17f
#define SOFT 0.30f

/* How far a color may move toward black (negative) or white. Within these limits,
 * white on DC_INDICATOR_WILD_BG and black on DC_INDICATOR_GAME_BG keep a contrast
 * of at least 5:1. */
#define DARKEST -0.30f
#define LIGHTEST 0.28f

/* Slow waves of light and shade at a point (x and y in units of the pill's height,
 * from its center) after t seconds. Between -1 and 1. */
static float flow(float x, float y, float t) {
  const float bend = 0.7f * sinf(1.1f * x - 0.5f * t);
  return 0.6f * sinf(1.7f * x + 2.2f * (y + bend) + 0.9f * t) +
         0.4f * sinf(2.9f * x - 1.6f * y - 0.6f * t);
}

static void indicator_render(UIWidget_t *w) {
  Indicator_t *ind = (Indicator_t *)w;
  const float ry = (float)w->rect.h / 2, rx = (float)w->rect.w / 2;
  const float cx = (float)w->rect.x + rx, cy = (float)w->rect.y + ry;
  const float straight = rx - ry; /* half the length between the round ends */
  const float t = ind->still ? 0 : (float)SDL_GetTicks() * 0.001f;

  SDL_Vertex v[COLS * ROWS];
  int idx[(COLS - 1) * (ROWS - 1) * 6];
  int n = 0;
  for (int i = 0; i < COLS; i++) {
    /* The angle goes from -90 to 0 degrees in the left end and from 0 to 90 in the
     * right one; between them it stays 0 while mid advances. */
    float mid = 0, angle = 0;
    if (i < CAP) {
      mid = -straight;
      angle = ((float)i / (CAP - 1) - 1) * (float)M_PI / 2;
    } else if (i >= COLS - CAP) {
      mid = straight;
      angle = (float)(i - (COLS - CAP)) / (CAP - 1) * (float)M_PI / 2;
    } else {
      mid = straight * (2.0f * (float)(i - CAP + 1) / (COLS - 2 * CAP + 1) - 1);
    }
    for (int j = 0; j < ROWS; j++) {
      const int from_edge = SDL_min(j, ROWS - 1 - j);
      const float side = SDL_clamp(2.0f * (float)(j - 2) / (ROWS - 5) - 1, -1.0f, 1.0f);
      /* The place on the edge, which is the same for the top and the bottom at the
       * tips, so that the waves meet there. */
      const float ex = mid / ry + sinf(angle), ey = side * cosf(angle);
      float radius = SOLID, alpha = 1;
      if (from_edge < 2) {
        const float wave =
            0.7f * sinf(1.4f * ex + 1.5f * ey - 1.6f * t) + 0.3f * sinf(2.3f * ex - ey + 1.1f * t);
        radius = BORDER + WAVE * wave;
        alpha = 0.55f + 0.45f * sinf(0.8f * ex - 1.3f * ey + 1.2f * t);
      }
      if (from_edge == 0) {
        radius += SOFT;
        alpha = 0;
      }
      const float dx = mid + radius * ry * sinf(angle), dy = side * radius * ry * cosf(angle);
      /* Lit from above. */
      float light = -0.12f * dy / ry + 0.18f * flow(dx / ry / 2, dy / ry / 2, t);
      light = SDL_clamp(light, DARKEST, LIGHTEST);
      if (from_edge < 2)
        light = 0.35f; /* a glow: there is no text on it */
      v[i * ROWS + j] =
          (SDL_Vertex){.position = {cx + dx, cy + dy},
                       .color = gfx_shade(ind->bg_color, light, (Uint8)(255 * alpha))};
      if (i > 0 && j > 0) {
        const int p = i * ROWS + j;
        const int quad[] = {p, p - 1, p - ROWS, p - 1, p - ROWS, p - ROWS - 1};
        SDL_memcpy(idx + n, quad, sizeof(quad));
        n += 6;
      }
    }
  }
  SDL_SetRenderDrawBlendMode(ind->renderer, SDL_BLENDMODE_BLEND);
  SDL_RenderGeometry(ind->renderer, NULL, v, COLS * ROWS, idx, n);
  SDL_SetRenderDrawBlendMode(ind->renderer, SDL_BLENDMODE_NONE);

  ind->text->base.rect.x = w->rect.x + (w->rect.w - ind->text->base.rect.w) / 2;
  ind->text->base.rect.y = w->rect.y + (w->rect.h - ind->text->base.rect.h) / 2;
  ui_widget_render(&ind->text->base);
}

static Indicator_t *indicator_init(const char *text, TTF_Font *font, SDL_Color bg_color,
                                   SDL_Color fg_color) {
  SDL_Renderer *renderer = g_sdl_context->renderer;
  if (!renderer || !text || !font)
    return NULL;

  Indicator_t *ind = calloc(1, sizeof(*ind));
  if (!ind)
    return NULL;

  ind->renderer = renderer;
  ind->bg_color = bg_color;

  ind->text = text_widget_create(text, font, fg_color);
  if (!ind->text) {
    free(ind);
    return NULL;
  }

  int text_w = ind->text->base.rect.w;
  int text_h = ind->text->base.rect.h;
  int pad_x = text_h;
  int pad_y = text_h / 3;
  ind->base.rect.w = text_w + pad_x * 2;
  ind->base.rect.h = text_h + pad_y * 2;

  ind->base.render = indicator_render;
  ind->base.destroy = text_wrapper_destroy;

  return ind;
}

Indicator_t *create_indicator_colored(const char *text, TTF_Font *font, SDL_Color bg_color,
                                      SDL_Color fg_color) {
  return indicator_init(text, font, bg_color, fg_color);
}

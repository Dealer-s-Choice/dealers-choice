/*
 diamond_button.c
 https://github.com/Dealer-s-Choice/dealers_choice

 MIT License

 Copyright (c) 2026 Andy Alt
 Written by Claude (Opus 4.8) at Andy's direction.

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

#include <stdlib.h>

#include "diamond_button.h"
#include "globals_gui.h"
#include "graphics.h"

/* Small horizontal inset so the left/right gem points stop just short of the
 * cell side margins (Andy: "almost to the margin"). Top/bottom points run the
 * full box height. */
#define DIAMOND_X_INSET 3

/* Half-extents of the rhombus the button draws / hit-tests against, derived
 * from the bounding rect. Shared by render and hit-test so the two never drift
 * out of agreement. */
static void diamond_extents(const SDL_Rect *rect, int *cx, int *cy, int *halfW, int *halfH) {
  *halfW = rect->w / 2 - DIAMOND_X_INSET;
  if (*halfW < 1)
    *halfW = 1;
  *halfH = rect->h / 2;
  if (*halfH < 1)
    *halfH = 1;
  *cx = rect->x + rect->w / 2;
  *cy = rect->y + rect->h / 2;
}

bool diamond_button_hit(const DiamondButtonWidget_t *b, int px, int py) {
  if (!b)
    return false;
  int cx, cy, halfW, halfH;
  diamond_extents(&b->base.rect, &cx, &cy, &halfW, &halfH);
  /* Rhombus test: |dx|/halfW + |dy|/halfH <= 1. Scaled to integers
   * (multiply through by halfW*halfH) to avoid float rounding at the edge. */
  long dx = labs((long)px - cx);
  long dy = labs((long)py - cy);
  return dx * halfH + dy * halfW <= (long)halfW * halfH;
}

/* Corners in the order top, right, bottom, left. */
static void diamond_corners(SDL_FPoint p[4], float cx, float cy, float halfW, float halfH) {
  p[0] = (SDL_FPoint){cx, cy - halfH};
  p[1] = (SDL_FPoint){cx + halfW, cy};
  p[2] = (SDL_FPoint){cx, cy + halfH};
  p[3] = (SDL_FPoint){cx - halfW, cy};
}

/* Fill the band between two diamonds, one colour for each of its four sides (top
 * right, bottom right, bottom left, top left). outer_alpha 0 fades the band out,
 * which smooths the edge of the gem: SDL does not antialias shapes. */
static void diamond_band(SDL_Renderer *r, const SDL_FPoint inner[4], const SDL_FPoint outer[4],
                         const SDL_Color side[4], Uint8 outer_alpha) {
  for (int i = 0; i < 4; i++) {
    const int next = (i + 1) % 4;
    const SDL_FPoint quad[4] = {inner[i], inner[next], outer[next], outer[i]};
    SDL_Color edge = side[i];
    edge.a = outer_alpha;
    gfx_fill_quad(r, quad, side[i], edge);
  }
}

static void diamond_button_render(UIWidget_t *w) {
  const DiamondButtonWidget_t *b = (const DiamondButtonWidget_t *)w;
  SDL_Renderer *r = g_sdl_context->renderer;

  int cx, cy, halfW, halfH;
  diamond_extents(&w->rect, &cx, &cy, &halfW, &halfH);

  const SDL_Color c = w->hovered ? gfx_shade(b->color, 0.35f, 255) : b->color;
  /* The rim is dark at rest and white under the mouse, so the hover does not
   * depend on a change of colour alone. */
  const SDL_Color rim =
      w->hovered ? (SDL_Color){255, 255, 255, 255} : gfx_shade(b->color, -0.75f, 255);
  const SDL_Color rims[4] = {rim, rim, rim, rim};
  /* Light comes from the top left. */
  const SDL_Color facets[4] = {gfx_shade(c, 0.15f, 255), gfx_shade(c, -0.28f, 255),
                               gfx_shade(c, -0.15f, 255), gfx_shade(c, 0.60f, 255)};

  /* From the outside in: a soft edge, the rim, four cut sides and a flat top. The
   * steps in x follow the diamond's slope, so each band is equally wide all round. */
  const float slope = (float)halfW / (float)halfH;
  SDL_FPoint soft[4], outer[4], girdle[4], top[4];
  diamond_corners(soft, cx, cy, halfW, halfH);
  diamond_corners(outer, cx, cy, halfW - slope, halfH - 1);
  diamond_corners(girdle, cx, cy, halfW - 2.5f * slope, halfH - 2.5f);
  diamond_corners(top, cx, cy, halfW * 0.5f, halfH * 0.5f);

  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
  diamond_band(r, outer, soft, rims, 0);
  diamond_band(r, girdle, outer, rims, 255);
  diamond_band(r, top, girdle, facets, 255);
  const SDL_FPoint face[4] = {top[3], top[0], top[1], top[2]};
  gfx_fill_quad(r, face, gfx_shade(c, 0.30f, 255), c);
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
}

static void diamond_button_destroy(UIWidget_t *w) { free(w); }

DiamondButtonWidget_t *diamond_button_create(int w, int h, SDL_Color color) {
  DiamondButtonWidget_t *b = calloc(1, sizeof(*b));
  if (!b)
    return NULL;
  b->color = color;
  b->base.rect.w = w;
  b->base.rect.h = h;
  b->base.render = diamond_button_render;
  b->base.destroy = diamond_button_destroy;
  return b;
}

/*
 graphics.h
 https://github.com/Dealer-s-Choice/dealers_choice

 MIT License

 Copyright (c) 2025 Andy Alt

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

#ifndef __GRAPHICS_H
#define __GRAPHICS_H

#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>

#include "net.h"
#include "types.h"

#define LOGICAL_WIDTH 1920
#define LOGICAL_HEIGHT 1080

// Some toolchains (e.g. gcc on Ubuntu 24.04) don't expose M_PI without
// _USE_MATH_DEFINES; provide a fallback for the rendering math.
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef enum {
  COLOR_WHITE,
  COLOR_LIGHTGRAY,
  COLOR_GRAY,
  COLOR_DARKGRAY,
  COLOR_BLACK,
  COLOR_RED,
  COLOR_GREEN,
  COLOR_TABLE_GREEN,
  COLOR_BLUE,
  COLOR_YELLOW,
  COLOR_CYAN,
  COLOR_MAGENTA,
  COLOR_ORANGE,
  COLOR_PURPLE,
  COLOR_BROWN,
  COLOR_PINK,
  COLOR_TEAL,
  COLOR_GOLD, // soft gold accent for headings on the felt (matches the web widget)
  COLOR_COUNT // keep this last
} EColorName_t;

SDL_Color get_color(EColorName_t name);
const char *get_color_name(EColorName_t name);

typedef struct {
  SDL_Renderer *renderer;
  SDL_Window *window;
} SdlContext_t;
extern SdlContext_t *g_sdl_context;

typedef struct {
  const char *file;
  const int ptsize;
} FontArgs_t;

enum {
  FONT_CARD,
  FONT_DEFAULT,
  FONT_DEFAULT_BOLD,
  FONT_BOLD,
  FONT_LINK,
  FONT_STATUS_MSG,
  FONT_TITLE,
  FONT_VERSION,
  FONT_WILD_SELECT,
  NUM_FONTS
};

// extern const FontArgs_t font_args[NUM_FONTS];

typedef struct {
  TTF_Font *fonts[NUM_FONTS];
} Font_t;

TTF_Font *open_font(const FontArgs_t *args);

void clear_screen(SDL_Renderer *renderer);

/* Load / free the shared felt background (data/images/felt.png) once for the
   whole GUI. Once loaded, clear_screen() stretches it over every screen, so no
   screen needs to load or draw its own felt. */
void felt_init(SDL_Renderer *renderer, const char *base_path);
void felt_destroy(void);

/* Load / free the shared app logo (data/images/dealers-choice_128x128.png) once.
   draw_logo() blits it into dst (a no-op if the logo failed to load), letting any
   screen show it without loading its own copy. */
void logo_init(SDL_Renderer *renderer, const char *base_path);
void logo_destroy(void);
void draw_logo(SDL_Renderer *renderer, SDL_Rect dst);
bool confirm_quit(TTF_Font *const *fonts);
void draw_nameplate(SDL_Renderer *r, SDL_Rect rect, uint8_t alpha);
/* Filled rounded rectangle in `color` (honors color.a). radius is clamped to half
   the smaller side, so passing rect.h/2 yields a pill/oval. */
void draw_round_rect(SDL_Renderer *r, SDL_Rect rect, int radius, SDL_Color color);
SDL_Texture *create_vignette_texture(SDL_Renderer *renderer);

void mark_selected(SDL_Renderer *renderer, const SDL_Rect *rect);

SDL_Texture *load_texture(SDL_Renderer *renderer, const char *path);

bool toggle_fullscreen(SdlContext_t *sdl_context);

/* Recompute g_viewport/g_center from the renderer and re-run layout_compute().
   Call after anything that changes the drawable size. */
void graphics_refresh_viewport(SdlContext_t *sdl_context);


// Transitional loading screen
void show_loading_screen(SDL_Renderer *renderer, TTF_Font *font, const char *message);

void draw_rect_border(SDL_Renderer *r, SDL_Rect rect);
void draw_3d_border(SDL_Renderer *r, SDL_Rect rect, int thickness);

/* The color t of the way from c to white (t > 0) or to black (t < 0), with the given
 * alpha. */
SDL_Color gfx_shade(SDL_Color c, float t, Uint8 alpha);

/* Fill the quadrilateral p, blending from color `a` along the edge p[0]-p[1] to
 * color `b` along the edge p[2]-p[3]. */
void gfx_fill_quad(SDL_Renderer *r, const SDL_FPoint p[4], SDL_Color a, SDL_Color b);

/* Pie slice of `sweep` radians, clockwise from 12 o'clock. */
void gfx_fill_wedge(SDL_Renderer *r, int cx, int cy, int radius, float sweep, SDL_Color color);

/* Fill rect, going from the color `top` to the color `bottom`. */
void gfx_fill_vgradient(SDL_Renderer *r, SDL_Rect rect, SDL_Color top, SDL_Color bottom);

/* A line in the current draw color, at least one pixel of the window wide. Use this in
 * place of SDL_RenderDrawLine for a line that is neither horizontal nor vertical: in a
 * window smaller than the logical size, SDL leaves out parts of those. */
void gfx_draw_line(SDL_Renderer *r, int x1, int y1, int x2, int y2);

/* Filled ellipse centered at (cx, cy), in the current draw color and blend mode. */
void gfx_fill_ellipse(SDL_Renderer *r, int cx, int cy, int rx, int ry);

#endif

/*
 graphics.c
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
#include <stdlib.h>

#include "graphics.h"
#include "layout.h"
#include "style.h"
#include "translate.h"
#include "ui_widget.h"
#include "util.h"
#include "widgets/button.h"
#include "widgets/text.h"

void show_loading_screen(SDL_Renderer *renderer, TTF_Font *font, const char *message) {
  (void)renderer;
  TextWidget_t *tw = text_widget_create(message, font, DC_TEXT_ON_DARK);
  if (!tw)
    return;
  int cx = 640 - tw->base.rect.w / 2;
  int cy = 360 - tw->base.rect.h / 2;
  ui_widget_place(&tw->base, cx, cy);
  ui_widget_render(&tw->base);
  ui_widget_destroy(&tw->base);
}

static const SDL_Color color_table[COLOR_COUNT] = {
    [COLOR_WHITE] = {255, 255, 255, 255}, [COLOR_LIGHTGRAY] = {200, 200, 200, 255},
    [COLOR_GRAY] = {128, 128, 128, 255},  [COLOR_DARKGRAY] = {64, 64, 64, 255},
    [COLOR_BLACK] = {0, 0, 0, 255},       [COLOR_RED] = {255, 0, 0, 255},
    [COLOR_GREEN] = {0, 255, 0, 255},     [COLOR_TABLE_GREEN] = {0, 125, 0, 255},
    [COLOR_BLUE] = {0, 0, 255, 255},      [COLOR_YELLOW] = {255, 255, 0, 255},
    [COLOR_CYAN] = {0, 255, 255, 255},    [COLOR_MAGENTA] = {255, 0, 255, 255},
    [COLOR_ORANGE] = {255, 165, 0, 255},  [COLOR_PURPLE] = {128, 0, 128, 255},
    [COLOR_BROWN] = {165, 42, 42, 255},   [COLOR_PINK] = {255, 192, 203, 255},
    [COLOR_TEAL] = {0, 128, 128, 255},    [COLOR_GOLD] = {233, 196, 106, 255},
};

static const char *color_names[COLOR_COUNT] = {
    "white",  "lightgray", "gray",    "darkgray", "black",  "red",   "green", "green_one", "blue",
    "yellow", "cyan",      "magenta", "orange",   "purple", "brown", "pink",  "teal",      "gold"};

SDL_Color get_color(EColorName_t name) {
  if (name < 0 || name >= COLOR_COUNT)
    return (SDL_Color){0, 0, 0, 255}; // fallback
  return color_table[name];
}

const char *get_color_name(EColorName_t name) {
  if (name < 0 || name >= COLOR_COUNT)
    return "unknown";
  return color_names[name];
}

/* Shared felt background, loaded once by felt_init(). When present, clear_screen
   stretches it over the whole logical area so every screen shows felt without
   loading its own. */
static SDL_Texture *g_felt_tex = NULL;

void felt_init(SDL_Renderer *renderer, const char *base_path) {
  char felt_path[4096];
  snprintf(felt_path, sizeof(felt_path), "%s/images/felt.png", base_path);
  g_felt_tex = load_texture(renderer, felt_path);
}

void felt_destroy(void) {
  if (g_felt_tex) {
    SDL_DestroyTexture(g_felt_tex);
    g_felt_tex = NULL;
  }
}

/* Shared app logo, loaded once by logo_init() and drawn by draw_logo(). */
static SDL_Texture *g_logo_tex = NULL;

void logo_init(SDL_Renderer *renderer, const char *base_path) {
  char logo_path[4096];
  snprintf(logo_path, sizeof(logo_path), "%s/images/dealers-choice_logo.png", base_path);
  g_logo_tex = load_texture(renderer, logo_path);
}

void logo_destroy(void) {
  if (g_logo_tex) {
    SDL_DestroyTexture(g_logo_tex);
    g_logo_tex = NULL;
  }
}

void draw_logo(SDL_Renderer *renderer, SDL_Rect dst) {
  if (!g_logo_tex)
    return;
  /* Dark rounded "coaster" behind the logo: the emblem's table is green, close to
     the felt, so without this it melts into the background. The badge frames it as
     a deliberate mark. */
  const int pad = dst.w / 8;
  const SDL_Rect badge = {dst.x - pad, dst.y - pad, dst.w + 2 * pad, dst.h + 2 * pad};
  draw_round_rect(renderer, badge, badge.w * 22 / 100, (SDL_Color){0, 0, 0, 130});
  SDL_RenderCopy(renderer, g_logo_tex, NULL, &dst);
}

void clear_screen(SDL_Renderer *renderer) {
  /* Black, not table-green. SDL_RenderClear covers the whole window while the
     felt below only fills the logical 1920x1080 area, so this colour is exactly
     what shows in the letterbox bars when the window is not 16:9 -- and flat
     green bands beside the felt read as a rendering glitch rather than as
     framing (#333). The windowed case no longer letterboxes at all now that the
     window is created 16:9, but fullscreen on a 16:10 or 4:3 display still
     must. */
  SDL_SetRenderDrawColor(renderer, get_color(COLOR_BLACK).r, get_color(COLOR_BLACK).g,
                         get_color(COLOR_BLACK).b, get_color(COLOR_BLACK).a);
  SDL_RenderClear(renderer);
  /* Stretch the felt over the clear; NULL dst fills the logical area. */
  if (g_felt_tex)
    SDL_RenderCopy(renderer, g_felt_tex, NULL, NULL);
}

bool confirm_quit(TTF_Font *const *fonts) {
  if (!g_sdl_context || !fonts)
    return false;

  SDL_Renderer *r = g_sdl_context->renderer;

  TextWidget_t *msg_tw =
      text_widget_create(_("Are you sure you want to quit?"), fonts[FONT_BOLD], DC_TEXT_ON_DARK);
  ButtonWidget_t *btn_cancel =
      button_widget_create_styled(_("Cancel"), &ROLE_CANCEL, fonts, (SDL_Keycode)0);
  ButtonWidget_t *btn_quit_w =
      button_widget_create_styled(_("Quit"), &ROLE_DANGER, fonts, (SDL_Keycode)0);

  if (!msg_tw || !btn_cancel || !btn_quit_w) {
    if (msg_tw)
      ui_widget_destroy(&msg_tw->base);
    if (btn_cancel)
      ui_widget_destroy(&btn_cancel->base);
    if (btn_quit_w)
      ui_widget_destroy(&btn_quit_w->base);
    return false;
  }

  const int pad = g_layout_cfg.confirm_quit_pad;
  const int btn_gap = g_layout_cfg.confirm_quit_btn_gap;
  const int dialog_w =
      SDL_max(msg_tw->base.rect.w + pad * 2,
              btn_cancel->base.rect.w + btn_gap + btn_quit_w->base.rect.w + pad * 2);
  const int dialog_h = pad + msg_tw->base.rect.h + pad + btn_cancel->base.rect.h + pad;
  SDL_Rect dialog = {g_center.x - dialog_w / 2, g_center.y - dialog_h / 2, dialog_w, dialog_h};

  ui_widget_place(&msg_tw->base, g_center.x - msg_tw->base.rect.w / 2, dialog.y + pad);

  const int btns_total_w = btn_cancel->base.rect.w + btn_gap + btn_quit_w->base.rect.w;
  const int btn_y = dialog.y + dialog_h - btn_cancel->base.rect.h - pad;
  ui_widget_place(&btn_cancel->base, g_center.x - btns_total_w / 2, btn_y);
  ui_widget_place(&btn_quit_w->base,
                  g_center.x - btns_total_w / 2 + btn_cancel->base.rect.w + btn_gap, btn_y);

  bool result = false;
  bool running = true;

  while (running) {
    int mx, my;
    SDL_GetMouseState(&mx, &my);
    float lx, ly;
    SDL_RenderWindowToLogical(r, mx, my, &lx, &ly);
    SDL_Point mouse_pos = {(int)lx, (int)ly};
    btn_cancel->base.hovered = SDL_PointInRect(&mouse_pos, &btn_cancel->base.rect);
    btn_quit_w->base.hovered = SDL_PointInRect(&mouse_pos, &btn_quit_w->base.rect);

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, 20, 20, 20, 255);
    SDL_RenderClear(r);
    SDL_SetRenderDrawColor(r, 60, 60, 60, 255);
    SDL_RenderFillRect(r, &dialog);
    draw_3d_border(r, dialog, 4);

    ui_widget_render(&msg_tw->base);
    ui_widget_render(&btn_cancel->base);
    ui_widget_render(&btn_quit_w->base);
    SDL_RenderPresent(r);
    SDL_Delay(16);

    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) {
        SDL_PushEvent(&e);
        result = true;
        running = false;
      } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
        if (SDL_PointInRect(&mouse_pos, &btn_quit_w->base.rect)) {
          result = true;
          running = false;
        } else if (SDL_PointInRect(&mouse_pos, &btn_cancel->base.rect)) {
          running = false;
        }
      } else if (e.type == SDL_KEYDOWN) {
        switch (e.key.keysym.sym) {
        case SDLK_ESCAPE:
          running = false;
          break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
          result = true;
          running = false;
          break;
        }
      }
    }
  }

  ui_widget_destroy(&msg_tw->base);
  ui_widget_destroy(&btn_cancel->base);
  ui_widget_destroy(&btn_quit_w->base);
  return result;
}

/* Everything below that is filled goes to SDL as triangles. Building a shape
 * from strips 1 logical pixel high fails in a window smaller than the logical
 * size (#390): the software renderer rounds such a rectangle down to nothing,
 * and translucent lines that land on the same row are blended twice. */

/* Fill `box`, its corners rounded with the radii rx and ry. Radii of half the
 * box give an ellipse. */
static void fill_rounded(SDL_Renderer *r, SDL_FRect box, float rx, float ry, SDL_Color color) {
  enum { ARC_STEPS = 16, N_RIM = 4 * (ARC_STEPS + 1) };
  SDL_Vertex v[N_RIM + 1];
  int idx[N_RIM * 3];

  v[N_RIM].position = (SDL_FPoint){box.x + box.w / 2, box.y + box.h / 2};
  for (int i = 0; i < N_RIM; i++) {
    const int corner = i / (ARC_STEPS + 1); /* clockwise from the top right */
    const int step = i % (ARC_STEPS + 1);
    const float a = (float)M_PI / 2 * ((float)(corner - 1) + (float)step / ARC_STEPS);
    const float cx = corner < 2 ? box.x + box.w - rx : box.x + rx;
    const float cy = corner == 1 || corner == 2 ? box.y + box.h - ry : box.y + ry;
    v[i].position = (SDL_FPoint){cx + rx * cosf(a), cy + ry * sinf(a)};
    idx[i * 3] = N_RIM;
    idx[i * 3 + 1] = i;
    idx[i * 3 + 2] = (i + 1) % N_RIM;
  }
  for (int i = 0; i <= N_RIM; i++) {
    v[i].color = color;
    v[i].tex_coord = (SDL_FPoint){0};
  }
  SDL_RenderGeometry(r, NULL, v, N_RIM + 1, idx, N_RIM * 3);
}

SDL_Color gfx_shade(SDL_Color c, float t, Uint8 alpha) {
  const float target = t > 0 ? 255.0f : 0.0f;
  const float k = fabsf(t);
  return (SDL_Color){(Uint8)(c.r + (target - c.r) * k), (Uint8)(c.g + (target - c.g) * k),
                     (Uint8)(c.b + (target - c.b) * k), alpha};
}

void gfx_fill_quad(SDL_Renderer *r, const SDL_FPoint p[4], SDL_Color a, SDL_Color b) {
  static const int idx[] = {0, 1, 2, 0, 2, 3};
  SDL_Vertex v[4];
  for (int i = 0; i < 4; i++)
    v[i] = (SDL_Vertex){.position = p[i], .color = i < 2 ? a : b};
  SDL_RenderGeometry(r, NULL, v, 4, idx, 6);
}

void draw_round_rect(SDL_Renderer *r, SDL_Rect rect, int radius, SDL_Color color) {
  const int maxr = (rect.w < rect.h ? rect.w : rect.h) / 2;
  if (radius > maxr)
    radius = maxr;
  if (radius < 0)
    radius = 0;
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
  fill_rounded(r, (SDL_FRect){(float)rect.x, (float)rect.y, (float)rect.w, (float)rect.h},
               (float)radius, (float)radius, color);
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
}

void draw_nameplate(SDL_Renderer *r, SDL_Rect rect, uint8_t alpha) {
  draw_round_rect(r, rect, g_layout_cfg.nameplate_radius, (SDL_Color){0, 0, 0, alpha});
}

SDL_Texture *create_vignette_texture(SDL_Renderer *renderer) {
  const int w = LOGICAL_WIDTH;
  const int h = LOGICAL_HEIGHT;

  SDL_Texture *tex =
      SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
  if (!tex)
    return NULL;
  SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);

  Uint32 *pixels = malloc((size_t)w * h * sizeof(Uint32));
  if (!pixels) {
    SDL_DestroyTexture(tex);
    return NULL;
  }

  const float cx = w / 2.0f;
  const float cy = h / 2.0f;

  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      float dx = (x - cx) / cx;
      float dy = (y - cy) / cy;
      float d = sqrtf(dx * dx + dy * dy) / sqrtf(2.0f); // 0 at center, 1 at corner
      float a = d * d * 220.0f;
      if (a > 220.0f)
        a = 220.0f;
      pixels[y * w + x] = (Uint32)((Uint8)a) << 24; // ARGB: black, varying alpha
    }
  }

  SDL_UpdateTexture(tex, NULL, pixels, w * (int)sizeof(Uint32));
  free(pixels);
  return tex;
}

void draw_felt_background(SDL_Renderer *renderer, SDL_Texture *felt) {
  /* Stretch a single full felt image over the whole screen. A tiled small
     texture shows a visible repeat across this wide layout; one stretched
     image (data/images/felt.png) has none. NULL dst fills the logical area. */
  SDL_RenderCopy(renderer, felt, NULL, NULL);
}

TTF_Font *open_font(const FontArgs_t *args) {
  TTF_Font *font = TTF_OpenFont(args->file, args->ptsize);
  if (font)
    return font;

  // fprintf(stderr, "Failed to load font (%s): %s\n", args->file, TTF_GetError());
  dc_log(DC_LOG_ERROR, "TTF_OpenFont: %s", SDL_GetError());
  exit(EXIT_FAILURE);
}

void mark_selected(SDL_Renderer *renderer, const SDL_Rect *rect) {
  const float outer_thickness = 4.0f;
  const float inner_thickness = 2.0f;

  SDL_FRect frect = {
      .x = (float)rect->x,
      .y = (float)rect->y,
      .w = (float)rect->w,
      .h = (float)rect->h,
  };

  // Outer border (yellow, expanding outward), for cards and for buttons that stay
  // pressed, such as Deuces Wild in the lobby. Against the felt it has a contrast of
  // 7:1. The black line below separates it from a white card.
  SDL_SetRenderDrawColor(renderer, 255, 221, 0, 255);
  for (float i = 0; i < outer_thickness; i += 1.0f) {
    SDL_FRect border = {frect.x - i, frect.y - i, frect.w + 2.0f * i, frect.h + 2.0f * i};
    SDL_RenderDrawRectF(renderer, &border);
  }

  // Inner border (black, shrinking inward)
  SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
  for (float i = 0; i < inner_thickness; i += 1.0f) {
    SDL_FRect border = {frect.x + i, frect.y + i, frect.w - 2.0f * i, frect.h - 2.0f * i};
    if (border.w > 0.0f && border.h > 0.0f) {
      SDL_RenderDrawRectF(renderer, &border);
    }
  }
}

SDL_Texture *load_texture(SDL_Renderer *renderer, const char *path) {
  if (!(IMG_Init(IMG_INIT_PNG) & IMG_INIT_PNG)) {
    SDL_Log("IMG_Init failed: %s", IMG_GetError());
    exit(EXIT_FAILURE);
  }

  SDL_Surface *surface = IMG_Load(path);
  if (!surface) {
    SDL_Log("IMG_Load failed: %s", IMG_GetError());
    exit(EXIT_FAILURE);
  }

  SDL_Texture *texture = SDL_CreateTextureFromSurface(renderer, surface);
  if (!texture) {
    SDL_Log("SDL_CreateTextureFromSurface failed: %s", SDL_GetError());
    exit(EXIT_FAILURE);
  }

  SDL_FreeSurface(surface);
  return texture;
}

bool toggle_fullscreen(SdlContext_t *c) {
  if (!c || !c->window) {
    SDL_Log("toggle_fullscreen: invalid context");
    return false;
  }
  const Uint32 flags = SDL_GetWindowFlags(c->window);
  const bool is_fs = (flags & SDL_WINDOW_FULLSCREEN_DESKTOP) != 0;
  const Uint32 new_mode = is_fs ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP;
  if (SDL_SetWindowFullscreen(c->window, new_mode) != 0) {
    SDL_Log("SDL_SetWindowFullscreen failed: %s", SDL_GetError());
    return false;
  }
  graphics_refresh_viewport(c);
  return true;
}

void graphics_refresh_viewport(SdlContext_t *c) {
  if (!c || !c->renderer)
    return;
  SDL_RenderGetViewport(c->renderer, &g_viewport);
  g_center.x = g_viewport.x + g_viewport.w / 2;
  g_center.y = g_viewport.y + g_viewport.h / 2;
  layout_compute();
}

/* Draw a 2-pixel-thick border using SDL_RenderFillRect so it survives
 * SDL_RenderSetLogicalSize scaling (SDL_RenderDrawRect is 1 logical pixel
 * wide and can disappear at sub-1:1 scale factors). */
void draw_rect_border(SDL_Renderer *r, SDL_Rect rect) {
  SDL_RenderFillRect(r, &(SDL_Rect){rect.x, rect.y, rect.w, 2});
  SDL_RenderFillRect(r, &(SDL_Rect){rect.x, rect.y + rect.h - 2, rect.w, 2});
  SDL_RenderFillRect(r, &(SDL_Rect){rect.x, rect.y, 2, rect.h});
  SDL_RenderFillRect(r, &(SDL_Rect){rect.x + rect.w - 2, rect.y, 2, rect.h});
}

/* Draw a rounded silver frame of `thickness` pixels outside `rect`, lit from the top left:
 * the top and left sides are bright outside and dark inside, and the other two sides the
 * reverse. */
void draw_3d_border(SDL_Renderer *r, SDL_Rect rect, int thickness) {
  enum { BANDS = 4 };
  /* gray from the outside to the inside of the top, right, bottom and left side */
  static const Uint8 gray[4][BANDS + 1] = {{170, 240, 226, 170, 110},
                                           {70, 76, 100, 140, 176},
                                           {52, 58, 82, 124, 164},
                                           {150, 216, 202, 152, 100}};
  const float x1 = (float)rect.x, y1 = (float)rect.y;
  const float x2 = x1 + (float)rect.w, y2 = y1 + (float)rect.h;

  for (int band = 0; band < BANDS; band++) {
    const float o = (float)(thickness * (BANDS - band)) / BANDS;
    const float i = (float)(thickness * (BANDS - band - 1)) / BANDS;
    /* outer and inner corners, clockwise from the top left */
    const SDL_FPoint out[4] = {
        {x1 - o, y1 - o}, {x2 + o, y1 - o}, {x2 + o, y2 + o}, {x1 - o, y2 + o}};
    const SDL_FPoint in[4] = {
        {x1 - i, y1 - i}, {x2 + i, y1 - i}, {x2 + i, y2 + i}, {x1 - i, y2 + i}};
    for (int side = 0; side < 4; side++) {
      const int next = (side + 1) % 4;
      const Uint8 a = gray[side][band], b = gray[side][band + 1];
      gfx_fill_quad(r, (SDL_FPoint[]){out[side], out[next], in[next], in[side]},
                    (SDL_Color){a, a, a, 255}, (SDL_Color){b, b, b, 255});
    }
  }
}

void gfx_fill_vgradient(SDL_Renderer *r, SDL_Rect rect, SDL_Color top, SDL_Color bottom) {
  const float x1 = (float)rect.x, y1 = (float)rect.y;
  const float x2 = x1 + (float)rect.w, y2 = y1 + (float)rect.h;
  gfx_fill_quad(r, (SDL_FPoint[]){{x1, y1}, {x2, y1}, {x2, y2}, {x1, y2}}, top, bottom);
}

void gfx_draw_line(SDL_Renderer *r, int x1, int y1, int x2, int y2) {
  SDL_Color color;
  SDL_GetRenderDrawColor(r, &color.r, &color.g, &color.b, &color.a);
  float scale = 1.0f;
  SDL_RenderGetScale(r, &scale, NULL);
  const float thick = scale < 1.0f ? 1.0f / scale : 1.0f;

  const bool flat = abs(x2 - x1) >= abs(y2 - y1);
  const bool swap = flat ? x1 > x2 : y1 > y2;
  const SDL_FPoint a = {(float)(swap ? x2 : x1), (float)(swap ? y2 : y1)};
  const SDL_FPoint b = {(float)(swap ? x1 : x2) + (flat ? 1.0f : 0.0f),
                        (float)(swap ? y1 : y2) + (flat ? 0.0f : 1.0f)};
  const float wx = flat ? 0.0f : thick, wy = flat ? thick : 0.0f;
  gfx_fill_quad(r, (SDL_FPoint[]){a, {a.x + wx, a.y + wy}, {b.x + wx, b.y + wy}, b}, color, color);
}

void gfx_fill_ellipse(SDL_Renderer *r, int cx, int cy, int rx, int ry) {
  if (rx <= 0 || ry <= 0)
    return;
  SDL_Color c;
  SDL_GetRenderDrawColor(r, &c.r, &c.g, &c.b, &c.a);
  const SDL_FRect box = {(float)(cx - rx), (float)(cy - ry), (float)(2 * rx + 1),
                         (float)(2 * ry + 1)};
  fill_rounded(r, box, box.w / 2, box.h / 2, c);
}

void gfx_fill_wedge(SDL_Renderer *r, int cx, int cy, int radius, float sweep, SDL_Color color) {
  enum { STEPS = 64 };
  SDL_Vertex v[STEPS + 2];
  int idx[STEPS * 3];

  v[0] = (SDL_Vertex){.position = {(float)cx + 0.5f, (float)cy + 0.5f}, .color = color};
  for (int i = 0; i <= STEPS; i++) {
    const float a = sweep * (float)i / STEPS;
    v[i + 1] = v[0];
    v[i + 1].position.x += (float)radius * sinf(a);
    v[i + 1].position.y -= (float)radius * cosf(a);
  }
  for (int i = 0; i < STEPS; i++) {
    idx[i * 3] = 0;
    idx[i * 3 + 1] = i + 1;
    idx[i * 3 + 2] = i + 2;
  }
  SDL_RenderGeometry(r, NULL, v, STEPS + 2, idx, STEPS * 3);
}

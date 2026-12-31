/*
 main.c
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

#include <canfigger.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h> // For setenv()
#include <string.h>

#include "cli.h"
#include "client.h"
#include "config.h"
#include "dc_config.h"
#include "game.h"
#include "globals_gui.h"
#include "graphics.h"
#include "hotkeys.h"
#include "lan_discovery.h"
#include "links.h"
#include "main.h"
#include "menus.h"
#include "util.h"
#include "widgets/button.h"
#include "widgets/card.h"
#include "widgets/card_text_atlas.h"
#include "widgets/checkbox.h"
#include "widgets/image.h"
#include "widgets/input.h"
#include "widgets/text.h"
#include <sodium.h>

/* --card-preview mode: open the SDL window, render the A and 10 of each
 * suit in a 2x4 grid on the green felt, with every card back below, and
 * wait for x / ESC / window close.  Lets you iterate on suit size, position,
 * and font without spinning up a server and a bot for every visual check. */
static int run_card_preview(SdlContext_t *sdl_context, Font_t *font, Path_t *path) {
  (void)path;
  static const struct {
    int face;
    int suit;
  } TEST_CARDS[8] = {
      {DH_CARD_ACE, DH_SUIT_SPADES},   {DH_CARD_ACE, DH_SUIT_HEARTS},
      {DH_CARD_ACE, DH_SUIT_DIAMONDS}, {DH_CARD_ACE, DH_SUIT_CLUBS},
      {DH_CARD_TEN, DH_SUIT_SPADES},   {DH_CARD_TEN, DH_SUIT_HEARTS},
      {DH_CARD_TEN, DH_SUIT_DIAMONDS}, {DH_CARD_TEN, DH_SUIT_CLUBS},
  };

  const int gap = 24;
  const int cw_w = g_layout_cfg.card_w;
  const int cw_h = g_layout_cfg.card_h;
  const int grid_w = 4 * cw_w + 3 * gap;
  const int grid_h = 2 * cw_h + gap;
  const int origin_x = LOGICAL_WIDTH / 2 - grid_w / 2;
  const int origin_y = LOGICAL_HEIGHT / 2 - grid_h / 2;

  CardWidget_t cards[8];
  for (int i = 0; i < 8; i++) {
    int row = i / 4;
    int col = i % 4;
    card_widget_init(&cards[i], font->fonts[FONT_CARD]);
    cards[i].base.rect.x = origin_x + col * (cw_w + gap);
    cards[i].base.rect.y = origin_y + row * (cw_h + gap);
    cards[i].face_val = TEST_CARDS[i].face;
    cards[i].suit = TEST_CARDS[i].suit;
  }

  CardWidget_t back;
  card_widget_init(&back, font->fonts[FONT_CARD]);
  back.is_back = true;
  const int backs_per_row = 7;
  const int backs_w = backs_per_row * cw_w + (backs_per_row - 1) * gap;

  bool running = true;
  while (running) {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
      if (ev.type == SDL_QUIT)
        running = false;
      else if (ev.type == SDL_KEYDOWN &&
               (ev.key.keysym.sym == SDLK_x || ev.key.keysym.sym == SDLK_ESCAPE))
        running = false;
      else if (ev.type == SDL_KEYDOWN &&
               (ev.key.keysym.sym == SDLK_F11 ||
                (ev.key.keysym.sym == SDLK_RETURN && (ev.key.keysym.mod & KMOD_ALT))))
        toggle_fullscreen(sdl_context);
    }

    clear_screen(sdl_context->renderer);

    for (int i = 0; i < 8; i++)
      cards[i].base.render(&cards[i].base);

    for (int i = 0; card_widget_select_back(i); i++) {
      back.base.rect.x = LOGICAL_WIDTH / 2 - backs_w / 2 + i % backs_per_row * (cw_w + gap);
      back.base.rect.y = origin_y + grid_h + 2 * gap + i / backs_per_row * (cw_h + gap);
      back.base.render(&back.base);
    }

    SDL_RenderPresent(sdl_context->renderer);
    SDL_Delay(16);
  }

  return 0;
}

/* Largest 16:9 box inside `factor` of the given area. */
static void fit_16_9(int avail_w, int avail_h, float factor, int *out_w, int *out_h) {
  int w = (int)(avail_w * factor);
  int h = (int)(avail_h * factor);
  if (w * 9 > h * 16)
    w = (h * 16 + 4) / 9;
  else
    h = (w * 9 + 8) / 16;
  *out_w = w;
  *out_h = h;
}

static void init_sdl_window(SdlContext_t *c, const char *title) {
  SDL_Rect bounds;

  /* Usable bounds excludes taskbars and docks, so the window can take a larger
     share of the screen without landing under a panel. Not implemented on every
     platform; fall back to the full display bounds. */
  if (SDL_GetDisplayUsableBounds(0, &bounds) != 0 && SDL_GetDisplayBounds(0, &bounds) != 0) {
    SDL_Log("SDL_GetDisplayUsableBounds/Bounds failed: %s", SDL_GetError());
    exit(EXIT_FAILURE);
  }

  /* Largest 16:9 box inside the target area. Sizing straight from the display
     bounds gave the window the DISPLAY's aspect, so on a 16:10 or 4:3 monitor the
     logical 1920x1080 content was letterboxed from the very first frame and the
     bars rendered as flat table-green bands (#333). */
  int w = 0, h = 0;
  fit_16_9(bounds.w, bounds.h, 0.8f, &w, &h);

  /* Everything is drawn into a 1920x1080 logical space and scaled to the window,
     so window height sets on-screen text size directly: the smallest UI text is
     ptsize 22, giving 22 * h / 1080 pixels. Below roughly 600 that lands under
     12px, where it is both small and losing contrast to antialiasing. A margin
     is a luxury a large display can afford and a small one cannot -- on a 1024x768
     screen the 0.8 factor costs the difference between about 9px and 11px -- so
     take more of the screen only when the result would otherwise be too small. */
  if (h < 600)
    fit_16_9(bounds.w, bounds.h, 0.95f, &w, &h);

  c->window = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h,
                               SDL_WINDOW_SHOWN | SDL_WINDOW_ALLOW_HIGHDPI);

  if (!c->window) {
    SDL_Log("SDL_CreateWindow failed: %s", SDL_GetError());
    exit(EXIT_FAILURE);
  }

  /* MUST be set BEFORE creating the renderer */
  SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0"); // nearest
  /* Draw lines as thin shapes. SDL 2.32.10 otherwise leaves gaps in the card backs when
   * the window is smaller than the logical size. */
  SDL_SetHint(SDL_HINT_RENDER_LINE_METHOD, "3");

  c->renderer =
      SDL_CreateRenderer(c->window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);

  /* sdl2-compat falls back to software drawing by itself; classic SDL2 does not. */
  if (!c->renderer) {
    SDL_Log("No hardware renderer (%s); using software drawing", SDL_GetError());
    c->renderer =
        SDL_CreateRenderer(c->window, -1, SDL_RENDERER_SOFTWARE | SDL_RENDERER_PRESENTVSYNC);
  }

  if (!c->renderer) {
    SDL_Log("SDL_CreateRenderer failed: %s", SDL_GetError());
    SDL_DestroyWindow(c->window);
    exit(EXIT_FAILURE);
  }

  if (SDL_RenderSetLogicalSize(c->renderer, LOGICAL_WIDTH, LOGICAL_HEIGHT) != 0) {
    SDL_Log("SDL_RenderSetLogicalSize failed: %s", SDL_GetError());
  }

  SDL_RenderGetViewport(c->renderer, &g_viewport);
  SDL_Log("Viewport: x=%d y=%d w=%d h=%d", g_viewport.x, g_viewport.y, g_viewport.w, g_viewport.h);

  g_center.x = g_viewport.x + g_viewport.w / 2;
  g_center.y = g_viewport.y + g_viewport.h / 2;
}

int main(int argc, char *argv[]) {
  Path_t path = {0};
  get_data_dir(&path);
#ifdef ENABLE_NLS
  const char *locale_dir = getenv("DEALERSCHOICE_LOCALEDIR");
  char data_locale_dir[sizeof path.data + sizeof "/locale"];
  if (!locale_dir) {
    /* A copy that runs from any folder has its translations with its data. */
    snprintf(data_locale_dir, sizeof data_locale_dir, "%s/locale", path.data);
    locale_dir = check_pathname_state(data_locale_dir) == PATH_EXISTS ? data_locale_dir
                                                                      : DEALERSCHOICE_LOCALEDIR;
  }

  setlocale(LC_ALL, "");
  bindtextdomain(DEALERSCHOICE_NAME, locale_dir);
  /* SDL_ttf wants UTF-8, whatever the system uses (Windows: often CP1252). */
  bind_textdomain_codeset(DEALERSCHOICE_NAME, "UTF-8");
  textdomain(DEALERSCHOICE_NAME);
#endif

  const CliArgs_t cli_args = parse_cli_args(argc, argv);

  if (SDL_Init(SDL_INIT_VIDEO) == -1) {
    dc_log(DC_LOG_ERROR, "SDL init failed: %s", SDL_GetError());
    return 1;
  }

  if (TTF_Init() == -1) {
    dc_log(DC_LOG_ERROR, "TTF_Init: %s", TTF_GetError());
    return -1;
  }

  SdlContext_t sdl_context = {0};
  init_sdl_window(&sdl_context, DEALERSCHOICE_FORMAL_NAME);
  g_sdl_context = &sdl_context;

  Font_t font;

  const FontArgs_t font_args[] = {
      [FONT_CARD] = {.file = "LiberationSans-Bold.ttf", .ptsize = 38},
      [FONT_DEFAULT] = {.file = "LiberationSans-Regular.ttf", .ptsize = 32},
      [FONT_DEFAULT_BOLD] = {.file = "LiberationSans-Bold.ttf", .ptsize = 32},
      [FONT_BOLD] = {.file = "LiberationSans-Bold.ttf", .ptsize = 26},
      [FONT_LINK] = {.file = "LiberationSans-Regular.ttf", .ptsize = 22},
      [FONT_STATUS_MSG] = {.file = "LiberationSans-Bold.ttf", .ptsize = 24},
      [FONT_TITLE] = {.file = "LiberationSerif-BoldItalic.ttf", .ptsize = 72},
      [FONT_VERSION] = {.file = "LiberationSans-Regular.ttf", .ptsize = 22},
      [FONT_WILD_SELECT] = {.file = "LiberationSans-Bold.ttf", .ptsize = 24},
  };

  for (int i = 0; i < NUM_FONTS; ++i) {
    char font_path[4096] = {0};
    snprintf(font_path, sizeof(font_path), "%s/%s", path.data, font_args[i].file);
    font.fonts[i] = open_font(&(FontArgs_t){font_path, font_args[i].ptsize});
    if (!font.fonts[i])
      return -1;
  }

  g_layout_cfg = get_layout_config(path.data);
  layout_init(TTF_FontHeight(font.fonts[FONT_STATUS_MSG]));

  PlayerConfig_t player_config = get_player_config();
  player_config.discovery_port_override = cli_args.discovery_port;
  /* --disable-registry-browser overrides the player.conf preference for this run. */
  if (cli_args.disable_registry_browser)
    player_config.registry_browser = false;
  if (!player_config.loaded) {
    dc_log(DC_LOG_ERROR, "Unable to load config");
    exit(EXIT_FAILURE);
  }
  init_hotkeys(&player_config);

  /* Pre-render all 52 card text textures once.  card_widget_render
   * looks them up by (face_val, suit); otherwise it would call
   * TTF_RenderUTF8_Blended + SDL_CreateTextureFromSurface every frame
   * for every card (~6M allocations per 4 min of gameplay before this
   * cache landed). */
  card_text_atlas_init(sdl_context.renderer, font.fonts[FONT_CARD], path.data);

  /* Load the shared felt once; clear_screen() then draws it on every screen. */
  felt_init(sdl_context.renderer, path.data);
  /* Shared app logo for the connect + lobby screens. */
  logo_init(sdl_context.renderer, path.data);

  if (cli_args.card_preview) {
    int rc = run_card_preview(&sdl_context, &font, &path);
    for (int i = 0; i < NUM_FONTS; ++i)
      TTF_CloseFont(font.fonts[i]);
    TTF_Quit();
    do_sdl_cleanup(&sdl_context);
    return rc;
  }

  /* Client networking + password hashing — only needed past this point. */
  if (sodium_init() < 0) {
    dc_log(DC_LOG_ERROR, "libsodium init failed");
    exit(1);
  }
  pcg_srand_auto();
  if (tcpme_init() != 0) {
    dc_log(DC_LOG_ERROR, "tcpme_init failed: %s", tcpme_get_error());
    return 1;
  }

#ifdef ENABLE_NLS
  if (strlen(player_config.language) != 0) {
#ifdef _WIN32
    _putenv_s("LANGUAGE", player_config.language);
#else
    setenv("LANGUAGE", player_config.language, 1);
#endif
    setlocale(LC_ALL, "");
#if defined(__linux__) && !defined(__GLIBC__)
    /* musl ignores LANGUAGE, but takes any name as a locale. */
    setlocale(LC_MESSAGES, player_config.language);
#endif
    bindtextdomain(DEALERSCHOICE_NAME, locale_dir);
    textdomain(DEALERSCHOICE_NAME);
  }
#endif

  LinkWidget_t *links[LINK_DEFS_COUNT];
  for (size_t i = 0; i < LINK_DEFS_COUNT; i++)
    links[i] = link_widget_create(_(LINK_DEFS[i].text), LINK_DEFS[i].url, font.fonts[FONT_LINK]);
  layout_links(links, LINK_DEFS_COUNT);

  char host_str[MAX_INPUT_LENGTH] = {0};
  snprintf(host_str, sizeof(host_str), "%s", (cli_args.host) ? cli_args.host : player_config.host);

  uint16_t port = (cli_args.port != 0) ? cli_args.port : player_config.port;
  bool loop_to_connect = true;
  bool first_connect = true;
  ECloseReason_t close_reason = CLOSE_REASON_NONE;
  while (loop_to_connect) {
    loop_to_connect = false;
    int connect_result;
    if (cli_args.auto_connect && first_connect) {
      connect_result = RUN_CLIENT;
    } else {
      do {
        connect_result = menu_display_connect(&player_config, host_str, &port, &sdl_context, &font,
                                              links, close_reason);
        if (connect_result == RUN_SETTINGS)
          menu_display_settings(&player_config, &sdl_context, &font, &path);
      } while (connect_result == RUN_SETTINGS);
    }

    if (connect_result == RUN_CLIENT) {
      bool went_back = get_socket_context_and_run_client(&player_config, &cli_args, host_str, port,
                                                         &sdl_context, &font, &path, links, NULL,
                                                         &close_reason);
      if (went_back) {
        SDL_Event peek;
        SDL_PumpEvents();
        /* Keys and clicks from while the join was blocking are not meant for
         * the connect screen. SDL_QUIT is outside this range. */
        SDL_FlushEvents(SDL_KEYDOWN, SDL_MOUSEWHEEL);
        if (SDL_PeepEvents(&peek, 1, SDL_PEEKEVENT, SDL_QUIT, SDL_QUIT) <= 0) {
          loop_to_connect = true;
          first_connect = false;
        }
      }
    }
  }

  for (size_t i = 0; i < LINK_DEFS_COUNT; i++)
    if (links[i])
      ui_widget_destroy(&links[i]->base);
  for (int i = 0; i < NUM_FONTS; ++i)
    TTF_CloseFont(font.fonts[i]);
  TTF_Quit();
  tcpme_quit();
  do_sdl_cleanup(&sdl_context);

  return 0;
}

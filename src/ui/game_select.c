/*
 game_select.c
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

/* The pre-game lobby / game-selection screen (handle_game_selection).  Split
 * out of client.c; cross-file helpers shared with client.c are declared in
 * client_internal.h. */

#include <canfigger.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "client.h"
#include "client_internal.h"
#include "game.h"
#include "globals_gui.h"
#include "graphics.h"
#include "hotkey_overlay.h"
#include "hotkeys.h"
#include "widgets/button.h"
#include "widgets/dealer.h"
#include "widgets/image.h"
#include "widgets/nick.h"
#include "widgets/ping.h"
#include "widgets/text.h"

#include "util.h"

/* False for every game but one on a server started with --game-type. */
static bool game_allowed(const GameSettings_t *settings, EMenuOption_t game) {
  return settings->only_game == 0 || settings->only_game == game_choices[game].game_type;
}

EGameSelResult_t handle_game_selection(const PlayerConfig_t *player_config,
                                       SocketContext_t *socket_context,
                                       const GameSettings_t *game_settings, GameState_t *game_state,
                                       ClientState_t *client_state, SdlContext_t *sdl_context,
                                       Font_t *font, SoundContext_t *sound_context,
                                       LinkWidget_t **links, const Path_t *path) {
  // (void)player_config;
  const int8_t my_id = game_settings->client_id;

  uint8_t n_clients = 0;

  ButtonWidget_t *game_choice_button[MAX_CHOICES] = {0};

  // TRANSLATORS: Name of a poker variant. Usually left untranslated.
  ButtonWidget_t *button_deuces_wild =
      button_widget_create_styled(_("Deuces Wild"), &ROLE_ALT, font->fonts, (SDL_Keycode)0);

  bool dealing = true;

  layout_links(links, LINK_DEFS_COUNT);

  static uint8_t saved_n_clients = 0;
  tcpme_socket_t sock = socket_context->sock;

  UIRegistry_t registry = {0};
  ui_register(&registry, &button_deuces_wild->base);

  for (int i = 0; i < MAX_CHOICES; i++) {
    game_choice_button[i] = button_widget_create_styled(_(game_choices[i].str), &ROLE_PRIMARY,
                                                        font->fonts, (SDL_Keycode)0);
    ui_register(&registry, &game_choice_button[i]->base);
  }

  /* Screen title, centered up top. Yellow text on a translucent black pill
     (drawn in the render loop) for contrast against the felt. */
  const char *title_str = _("Choose a Game");
  TextWidget_t *title_tw =
      text_widget_create(title_str, font->fonts[FONT_TITLE], get_color(COLOR_YELLOW));
  ui_register(&registry, &title_tw->base);
  title_tw->base.rect.x = (g_viewport.w - title_tw->base.rect.w) / 2;
  title_tw->base.rect.y = g_viewport.y + g_layout_cfg.margin;

  /* App logo to the left of the title, vertically centered on it. Smaller than
     the connect screen's copy (this screen is busier). */
  const int lobby_logo_sz = 56;
  /* Gap clears the title's black pill (padx 22) plus breathing room. */
  const SDL_Rect lobby_logo_dst = {title_tw->base.rect.x - lobby_logo_sz - 44,
                                   title_tw->base.rect.y +
                                       (title_tw->base.rect.h - lobby_logo_sz) / 2,
                                   lobby_logo_sz, lobby_logo_sz};

  /* Lay the variants out as labeled family columns spread across the width,
     instead of a flat 2-column grid. Presentational grouping only, keyed off the
     menu-option enum (game_choice_button[opt] is the button for option opt, since
     game_choices[] is in enum order). A new variant just slots into a family. */
  static const struct {
    const char *heading;
    EMenuOption_t members[5];
    int count;
  } groups[] = {
      {N_("Draw"),
       {FIVE_CARD_DRAW, FIVE_CARD_DOUBLE_DRAW, FIVE_CARD_TRIPLE_DRAW, CALIFORNIA_LOWBALL},
       4},
      {N_("Stud"), {FIVE_CARD_STUD, SIX_CARD_STUD, SEVEN_CARD_STUD, SEVEN_CARD_NO_PEEK}, 4},
      {N_("Community"), {TEXAS_HOLDEM, OMAHA}, 2},
      {N_("Showdown"), {FIVE_CARD_SHOWDOWN}, 1},
  };
  const int n_groups = (int)(sizeof(groups) / sizeof(groups[0]));

  const int row_gap = 12;
  const int top_y = title_tw->base.rect.y + title_tw->base.rect.h + g_layout_cfg.margin;

  /* A family with no allowed game gets no column and no heading. */
  bool group_shown[sizeof(groups) / sizeof(groups[0])] = {0};
  int n_columns = 0;
  for (int gi = 0; gi < n_groups; gi++) {
    for (int m = 0; m < groups[gi].count; m++)
      group_shown[gi] = group_shown[gi] || game_allowed(game_settings, groups[gi].members[m]);
    n_columns += group_shown[gi];
  }
  const int col_w = g_viewport.w / n_columns;

  TextWidget_t *group_heading[8] = {0};
  int gc_bottom = top_y;
  for (int gi = 0, column = 0; gi < n_groups; gi++) {
    if (!group_shown[gi])
      continue;
    const int col_cx = g_viewport.x + col_w * column++ + col_w / 2;
    const char *hd = _(groups[gi].heading);
    /* Black text on a translucent orange plate (drawn in the render loop below);
       the plate provides the contrast, so no per-heading drop shadow here. */
    group_heading[gi] = text_widget_create(hd, font->fonts[FONT_BOLD], get_color(COLOR_BLACK));
    ui_register(&registry, &group_heading[gi]->base);
    group_heading[gi]->base.rect.x = col_cx - group_heading[gi]->base.rect.w / 2;
    group_heading[gi]->base.rect.y = top_y;

    int y = top_y + group_heading[gi]->base.rect.h + row_gap;
    for (int m = 0; m < groups[gi].count; m++) {
      if (!game_allowed(game_settings, groups[gi].members[m]))
        continue;
      ButtonWidget_t *b = game_choice_button[groups[gi].members[m]];
      b->base.rect.x = col_cx - b->base.rect.w / 2;
      b->base.rect.y = y;
      y += b->base.rect.h + row_gap;
    }
    if (y > gc_bottom)
      gc_bottom = y;
  }

  const GameChoice_t *only_game = find_game_choice_by_type(game_settings->only_game);
  const bool wild_possible =
      game_settings->deuces_rule != DEUCES_OFF && (!only_game || only_game->deuces_wild_compatible);
  const bool wild_toggle = wild_possible && game_settings->deuces_rule == DEUCES_DEALER;

  /* Present Deuces Wild as a modifier: a "Wild card:" label beside the toggle,
     the two centered as one unit below the variant columns. If the server makes
     deuces wild there is nothing to toggle, and the label says so alone. */
  TextWidget_t *wild_label_tw = text_widget_create(wild_toggle ? _("Wild card:") : _("Deuces Wild"),
                                                   font->fonts[FONT_BOLD], DC_TEXT_ON_DARK);
  ui_register(&registry, &wild_label_tw->base);
  {
    const int gap = g_layout_cfg.margin / 2;
    const int combined =
        wild_label_tw->base.rect.w + (wild_toggle ? gap + button_deuces_wild->base.rect.w : 0);
    const int sx = g_viewport.x + (g_viewport.w - combined) / 2;
    const int row_y = gc_bottom + g_layout_cfg.margin;
    wild_label_tw->base.rect.x = sx;
    button_deuces_wild->base.rect.x = sx + wild_label_tw->base.rect.w + gap;
    button_deuces_wild->base.rect.y = row_y;
    wild_label_tw->base.rect.y =
        row_y + (button_deuces_wild->base.rect.h - wild_label_tw->base.rect.h) / 2;
  }

  NickWidget_t *nick_widgets[MAX_PLAYERS] = {0};
  DealerWidget_t *dealer_widgets[MAX_PLAYERS] = {0};
  int8_t selected_nick = -1;
  PingWidget_t *ping_widgets[MAX_PLAYERS] = {0};
  TextWidget_t *coins_widgets[MAX_PLAYERS] = {0};
  int32_t shown_coins[MAX_PLAYERS] = {0};
  UITable_t table = {0};
  bool table_needs_rebuild = true;

  TextWidget_t *connected_tw =
      text_widget_create(_("Players"), font->fonts[FONT_DEFAULT_BOLD], DC_TEXT_ON_DARK);
  ui_register(&registry, &connected_tw->base);

  // TRANSLATORS: Column heading in the lobby: how many coins each player has.
  TextWidget_t *coins_label_tw =
      text_widget_create(_("Coins"), font->fonts[FONT_DEFAULT_BOLD], DC_TEXT_ON_DARK);
  ui_register(&registry, &coins_label_tw->base);

  TextWidget_t *dealer_label_tw =
      text_widget_create(_("Dealer"), font->fonts[FONT_DEFAULT_BOLD], DC_TEXT_ON_DARK);
  ui_register(&registry, &dealer_label_tw->base);

  TextWidget_t *ping_label_tw =
      text_widget_create(_("Ping"), font->fonts[FONT_DEFAULT_BOLD], DC_TEXT_ON_DARK);
  ui_register(&registry, &ping_label_tw->base);

  char version_str[64] = {0};
  snprintf(version_str, sizeof(version_str), _("Version %s"), DEALERSCHOICE_VERSION);
  TextWidget_t *tw_version_lobby =
      text_widget_create(version_str, font->fonts[FONT_VERSION], DC_TEXT_ON_DARK);
  if (tw_version_lobby) {
    ui_widget_place(&tw_version_lobby->base, g_viewport.x + g_layout_cfg.margin,
                    g_viewport.y + g_viewport.h - tw_version_lobby->base.rect.h -
                        g_layout_cfg.margin);
    ui_register(&registry, &tw_version_lobby->base);
  }

  TextWidget_t *muted_tw = muted_label_create(font);
  if (muted_tw) {
    ui_widget_place(&muted_tw->base, g_viewport.x + g_layout_cfg.margin,
                    g_viewport.y + g_layout_cfg.margin);
    ui_register(&registry, &muted_tw->base);
  }

  TextWidget_t *waiting_players_tw = text_widget_create(_("Waiting for more players..."),
                                                        font->fonts[FONT_DEFAULT], DC_TEXT_ON_DARK);
  ui_register(&registry, &waiting_players_tw->base);
  waiting_players_tw->base.rect.x = g_center.x;
  waiting_players_tw->base.rect.y = g_layout.lobby.waiting_y;

  TextWidget_t *waiting_dealer_tw = text_widget_create(_("Waiting for dealer to select game..."),
                                                       font->fonts[FONT_DEFAULT], DC_TEXT_ON_DARK);
  ui_register(&registry, &waiting_dealer_tw->base);
  waiting_dealer_tw->base.rect.x = g_center.x;
  waiting_dealer_tw->base.rect.y = g_layout.lobby.waiting_y;

  ButtonWidget_t *btn_kick =
      button_widget_create_styled(_("Kick"), &ROLE_ALT, font->fonts, (SDL_Keycode)0);
  ButtonWidget_t *btn_ban =
      button_widget_create_styled(_("Ban"), &ROLE_ALT, font->fonts, (SDL_Keycode)0);
  btn_kick->base.rect.x = g_layout.lobby.kick_x;
  btn_kick->base.rect.y = g_layout.lobby.kick_y;
  btn_ban->base.rect.x =
      btn_kick->base.rect.x + btn_kick->base.rect.w + g_layout_cfg.kick_ban_btn_gap;
  btn_ban->base.rect.y = g_layout.lobby.kick_y;
  ButtonWidget_t *btn_add_bot =
      button_widget_create_styled(_("Add bot"), &ROLE_ALT, font->fonts, (SDL_Keycode)0);
  btn_add_bot->base.rect.x =
      btn_ban->base.rect.x + btn_ban->base.rect.w + g_layout_cfg.kick_ban_btn_gap;
  btn_add_bot->base.rect.y = g_layout.lobby.kick_y;
  ui_register(&registry, &btn_kick->base);
  ui_register(&registry, &btn_ban->base);
  ui_register(&registry, &btn_add_bot->base);

  ButtonWidget_t *btn_quit_lobby =
      button_widget_create_styled("X", &ROLE_DANGER, font->fonts, (SDL_Keycode)0);
  if (btn_quit_lobby) {
    btn_quit_lobby->base.rect.x =
        g_viewport.x + g_viewport.w - btn_quit_lobby->base.rect.w - g_layout_cfg.margin;
    btn_quit_lobby->base.rect.y = g_layout.menu.quit_y;
    ui_register(&registry, &btn_quit_lobby->base);
  }

  static bool was_connected[MAX_PLAYERS] = {0};

  EGameSelResult_t result = GAME_SEL_SUCCESS;

  bool show_keys_overlay = false; /* F1 "Keys" reference panel */

  char *back_img_path = canfigger_path_join(path->data, "images/arrow_back.png");
  ImageWidget_t *back_img = back_img_path
                                ? image_widget_create(back_img_path, g_layout_cfg.back_btn_size,
                                                      g_layout_cfg.back_btn_size)
                                : NULL;
  free(back_img_path);
  if (back_img) {
    back_img->base.rect.x = g_layout.menu.back_img_x;
    back_img->base.rect.y = g_layout.menu.back_img_y;
    ui_register(&registry, &back_img->base);
  }

  Uint32 anim_start = SDL_GetTicks();

  while (game_state->at_menu) {
    ERecvStatus_t recv_status = recv_game_state(socket_context, game_state, client_state, my_id);
    if (recv_status == RECV_ERROR) {
      result = GAME_SEL_ERROR;
      goto cleanup;
    }

    clear_screen(sdl_context->renderer);
    draw_logo(sdl_context->renderer, lobby_logo_dst);
    {
      SDL_Color title_pill = get_color(COLOR_BLACK);
      title_pill.a = 128;
      SDL_Rect tr = title_tw->base.rect;
      draw_round_rect(sdl_context->renderer, (SDL_Rect){tr.x - 22, tr.y - 8, tr.w + 44, tr.h + 16},
                      (tr.h + 16) / 2, title_pill);
    }

    int mx, my;
    SDL_GetMouseState(&mx, &my);

    float lx, ly;
    SDL_RenderWindowToLogical(sdl_context->renderer, mx, my, &lx, &ly);

    SDL_Point mouse_pos = {(int)lx, (int)ly};

    if (back_img) {
      float t = (SDL_GetTicks() - anim_start) / 1000.0f;
      if (t > 1.0f)
        t = 1.0f;
      int start_y = g_viewport.y + g_viewport.h * 2 / 3;
      int end_y = g_viewport.y + g_viewport.h - g_layout_cfg.back_btn_size - 20;
      back_img->base.rect.y = start_y + (int)(t * (end_y - start_y));
    }

    for (int i = 0; i < MAX_CHOICES; i++)
      game_choice_button[i]->base.hovered =
          SDL_PointInRect(&mouse_pos, &game_choice_button[i]->base.rect) &&
          game_choice_button[i]->interactive;

    button_deuces_wild->base.hovered =
        SDL_PointInRect(&mouse_pos, &button_deuces_wild->base.rect) &&
        button_deuces_wild->interactive;

    if (back_img)
      back_img->base.hovered = SDL_PointInRect(&mouse_pos, &back_img->base.rect);

    for (size_t i = 0; i < LINK_DEFS_COUNT; i++)
      links[i]->base.hovered = SDL_PointInRect(&mouse_pos, &links[i]->base.rect);

    bool joined[MAX_PLAYERS] = {0};
    bool left[MAX_PLAYERS] = {0};
    detect_player_changes(game_state, was_connected, joined, left);
    for (int i = 0; i < MAX_PLAYERS; i++) {
      if (left[i]) {
        UI_REMOVE(&registry, nick_widgets[i]);
        if (selected_nick == i)
          selected_nick = -1;

        UI_REMOVE(&registry, dealer_widgets[i]);
        UI_REMOVE(&registry, ping_widgets[i]);
        UI_REMOVE(&registry, coins_widgets[i]);
      }
      if (joined[i] || left[i])
        table_needs_rebuild = true;
    }

    static int8_t prev_dealer_id = -1;

    if (game_state->dealer_id != prev_dealer_id) {
      for (int i = 0; i < MAX_PLAYERS; i++) {
        if (dealer_widgets[i])
          dealer_widget_set(dealer_widgets[i], game_state->dealer_id == i);
      }
      if (game_state->dealer_id == my_id && player_config->turn_notify)
        ma_sound_start_checked(&sound_context->sounds[SND_MY_TURN].sound);
      prev_dealer_id = game_state->dealer_id;
    }

    // printf("game_state is connected %d\n", game_state->player[i].is_connected);
    if (table_needs_rebuild) {
      ui_table_begin(&table, g_viewport.w / 10, g_viewport.h / 2, 4);
      ui_table_add(&table, 0, 0, &connected_tw->base);
      ui_table_add(&table, 0, 1, &coins_label_tw->base);
      ui_table_add(&table, 0, 2, &dealer_label_tw->base);
      ui_table_add(&table, 0, 3, &ping_label_tw->base);

      n_clients = 0;
      int row = 1;

      /* One pass over the seats, starting with my own. Do not loop until back at
       * my seat: a bad server can say that it is not connected. */
      for (int n = 0; n < MAX_PLAYERS; n++) {
        const int id = (my_id + n) % MAX_PLAYERS;
        const Player_t *client = &game_state->player[id];
        if (!client->is_connected)
          continue;

        /* nick */
        if (!nick_widgets[id]) {
          nick_widgets[id] = nick_widget_create(client->nick, client->id, font->fonts[FONT_BOLD],
                                                get_color(COLOR_WHITE));
          nick_widgets[id]->highlight = (id == my_id);
          nick_widgets[id]->selectable = (game_state->player[my_id].is_admin && id != my_id);
          ui_register(&registry, &nick_widgets[id]->base);
        }

        /* coins: the amount is filled in below, where changes are followed */
        if (!coins_widgets[id]) {
          coins_widgets[id] = text_widget_create("0", font->fonts[FONT_BOLD], DC_TEXT_ON_DARK);
          ui_register(&registry, &coins_widgets[id]->base);
          shown_coins[id] = 0;
        }

        /* dealer indicator */
        if (!dealer_widgets[id]) {
          dealer_widgets[id] = dealer_widget_create(game_state->dealer_id == id);
          ui_register(&registry, &dealer_widgets[id]->base);
        }

        /* ping */
        if (!ping_widgets[id]) {
          ping_widgets[id] =
              ping_widget_create(client_state->ping_times[id], font->fonts[FONT_BOLD]);
          ui_register(&registry, &ping_widgets[id]->base);
        }

        /* table */
        ui_table_add(&table, row, 0, &nick_widgets[id]->base);
        ui_table_add(&table, row, 1, &coins_widgets[id]->base);
        ui_table_add(&table, row, 2, &dealer_widgets[id]->base);
        ui_table_add(&table, row, 3, &ping_widgets[id]->base);

        row++;
        n_clients++;
      }
      table.dirty = true; // force layout after rebuild
      table_needs_rebuild = false;
    }

    for (int i = 0; i < MAX_PLAYERS; i++) {
      if (!ping_widgets[i])
        continue;
      int old_w = ping_widgets[i]->base.rect.w;
      ping_widget_update(ping_widgets[i], client_state->ping_times[i]);
      if (ping_widgets[i]->base.rect.w != old_w)
        table.dirty = true;
    }

    for (int i = 0; i < MAX_PLAYERS; i++) {
      if (!coins_widgets[i] || shown_coins[i] == game_state->player[i].coins)
        continue;
      shown_coins[i] = game_state->player[i].coins;
      char coins_str[24];
      snprintf(coins_str, sizeof coins_str, "%" PRId32, shown_coins[i]);
      text_widget_set_text(coins_widgets[i], coins_str);
      table.dirty = true;
    }

    for (int i = 0; i < MAX_PLAYERS; i++) {
      if (!nick_widgets[i])
        continue;
      nick_widgets[i]->base.hovered = SDL_PointInRect(&mouse_pos, &nick_widgets[i]->base.rect);
    }

    bool admin = game_state->player[my_id].is_admin;
    btn_kick->base.enabled = admin && selected_nick >= 0;
    btn_kick->interactive = admin && selected_nick >= 0;
    btn_kick->base.hovered =
        btn_kick->interactive && SDL_PointInRect(&mouse_pos, &btn_kick->base.rect);
    btn_ban->base.enabled = admin && selected_nick >= 0;
    btn_ban->interactive = admin && selected_nick >= 0;
    if (btn_quit_lobby)
      btn_quit_lobby->base.hovered = SDL_PointInRect(&mouse_pos, &btn_quit_lobby->base.rect);
    btn_ban->base.hovered =
        btn_ban->interactive && SDL_PointInRect(&mouse_pos, &btn_ban->base.rect);
    btn_add_bot->base.enabled = admin && n_clients < MAX_CLIENTS;
    btn_add_bot->interactive = btn_add_bot->base.enabled;
    btn_add_bot->base.hovered =
        btn_add_bot->interactive && SDL_PointInRect(&mouse_pos, &btn_add_bot->base.rect);

    bool dealing_enabled = game_state->dealer_id == my_id && n_clients > 1;
    /* The server calls the deal off if too few players are left; without this
     * the "Dealing..." screen would stay up. */
    if (!dealing_enabled)
      dealing = true;
    bool dw = button_deuces_wild->base.selected;
    for (int i = 0; i < MAX_CHOICES; i++) {
      const bool allowed = game_allowed(game_settings, i);
      game_choice_button[i]->base.enabled = dealing && allowed;
      bool incompatible = dw && !game_choices[i].deuces_wild_compatible;
      game_choice_button[i]->interactive = dealing_enabled && allowed && !incompatible;
    }

    button_deuces_wild->interactive = dealing_enabled && wild_toggle;
    button_deuces_wild->base.enabled = dealing && wild_toggle;
    wild_label_tw->base.enabled = dealing && wild_possible;

    if (table.dirty) {
      /* Fixed column widths + left-justified player names, so the table keeps a
         steady size and the names don't jump around as players with different
         name lengths join and leave. Widths are sized for the SIZEOF_NICK cap. */
      table.col_align[0] = 1; /* Players column: left-justified */
      table.col_width[0] = 300;
      table.col_width[1] = 200;
      table.col_width[2] = 120;
      table.col_width[3] = 120;
      ui_table_layout(&table);
      table.dirty = false;
      table_needs_rebuild = false;
    }

    waiting_players_tw->base.enabled = dealing && (n_clients == 1);
    waiting_dealer_tw->base.enabled = dealing && (n_clients > 1 && game_state->dealer_id != my_id);

    /* Rounded translucent plate (~50% black) behind each group heading. */
    for (int gi = 0; gi < n_groups; gi++) {
      if (!group_heading[gi])
        continue;
      SDL_Rect hr = group_heading[gi]->base.rect;
      const int padx = 14, pady = 5;
      SDL_Color plate = get_color(COLOR_ORANGE);
      plate.a = 64;
      draw_round_rect(sdl_context->renderer,
                      (SDL_Rect){hr.x - padx, hr.y - pady, hr.w + 2 * padx, hr.h + 2 * pady},
                      g_layout_cfg.nameplate_radius, plate);
    }

    if (muted_tw)
      muted_tw->base.enabled = sound_is_muted();

    /* Frame the player list the same way as the connect-screen server list:
       header band, zebra striping, header underline, border. */
    ui_table_draw_styled_backdrop(&table, sdl_context->renderer);
    ui_render_all(&registry);

    // int wx, wy, rx, ry;
    // SDL_GetWindowSize(sdl_context->window, &wx, &wy);
    // SDL_GetRendererOutputSize(sdl_context->renderer, &rx, &ry);
    // SDL_Log("window: %dx%d  renderer output: %dx%d  logical: %dx%d",
    // wx, wy, rx, ry, LOGICAL_WIDTH, LOGICAL_HEIGHT);

    // int lw, lh;
    // SDL_RenderGetLogicalSize(sdl_context->renderer, &lw, &lh);
    // SDL_Log("logical size from renderer: %dx%d", lw, lh);

    /* Refresh mouse_pos immediately before event polling so click checks
     * use the most current position, not the one from the top of the frame. */
    {
      int rmx, rmy;
      SDL_GetMouseState(&rmx, &rmy);
      float rlx, rly;
      SDL_RenderWindowToLogical(sdl_context->renderer, rmx, rmy, &rlx, &rly);
      mouse_pos.x = (int)rlx;
      mouse_pos.y = (int)rly;
    }

    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      /* F1 toggles the read-only key list; while open it swallows other keys. */
      if (hotkey_overlay_handle_event(&e, &show_keys_overlay))
        continue;
      sound_handle_mute_key(&e, sound_context);
      switch (e.type) {

      case SDL_QUIT:
        SDL_PushEvent(&e);
        result = GAME_SEL_QUIT;
        goto cleanup;

      case SDL_MOUSEBUTTONDOWN: {
        if (e.button.button == SDL_BUTTON_LEFT) {
          if (btn_quit_lobby && SDL_PointInRect(&mouse_pos, &btn_quit_lobby->base.rect) &&
              confirm_quit(font->fonts)) {
            SDL_Event quit = {.type = SDL_QUIT};
            SDL_PushEvent(&quit);
            result = GAME_SEL_QUIT;
            goto cleanup;
          }
          if (back_img && SDL_PointInRect(&mouse_pos, &back_img->base.rect)) {
            result = GAME_SEL_BACK;
            goto cleanup;
          }
          /* Once a game is chosen, ignore the second half of a double click. */
          for (int i = 0; dealing && i < MAX_CHOICES; i++) {
            if (SDL_PointInRect(&mouse_pos, &game_choice_button[i]->base.rect) &&
                game_choice_button[i]->interactive && game_state->dealer_id == my_id) {
              if (send_game_select(sock, game_choices[i].game_type,
                                   button_deuces_wild->base.selected) == 0) {
                dealing = false;
                break;
              } else {
                result = GAME_SEL_ERROR;
                goto cleanup;
              }
            }
          }
          for (size_t i = 0; i < LINK_DEFS_COUNT; i++) {
            if (SDL_PointInRect(&mouse_pos, &links[i]->base.rect))
              if (SDL_OpenURL(links[i]->url) == -1)
                fputs(SDL_GetError(), stderr);
          }
          if (SDL_PointInRect(&mouse_pos, &button_deuces_wild->base.rect) &&
              button_deuces_wild->interactive) {
            button_deuces_wild->click.start_time = SDL_GetTicks();
            button_deuces_wild->base.selected = !button_deuces_wild->base.selected;
          }
          if (game_state->player[my_id].is_admin) {
            for (int8_t i = 0; i < MAX_PLAYERS; i++) {
              if (!nick_widgets[i] || !nick_widgets[i]->selectable)
                continue;
              if (SDL_PointInRect(&mouse_pos, &nick_widgets[i]->base.rect)) {
                if (selected_nick >= 0 && nick_widgets[selected_nick])
                  nick_widgets[selected_nick]->base.selected = false;
                if (selected_nick == i)
                  selected_nick = -1;
                else
                  selected_nick = i;
                if (selected_nick >= 0)
                  nick_widgets[selected_nick]->base.selected = true;
                break;
              }
            }
            if (btn_add_bot->interactive && SDL_PointInRect(&mouse_pos, &btn_add_bot->base.rect)) {
              btn_add_bot->click.start_time = SDL_GetTicks();
              send_add_bot(sock);
            } else if (selected_nick >= 0) {
              if (btn_kick->interactive && SDL_PointInRect(&mouse_pos, &btn_kick->base.rect)) {
                send_kick_player(sock, selected_nick);
                selected_nick = -1;
              } else if (btn_ban->interactive && SDL_PointInRect(&mouse_pos, &btn_ban->base.rect)) {
                send_ban_player(sock, selected_nick);
                selected_nick = -1;
              }
            }
          }
        }
      } break;
      case SDL_KEYDOWN:
        switch (e.key.keysym.sym) {

        case SDLK_ESCAPE:
          if (confirm_quit(font->fonts)) {
            SDL_Event quit = {.type = SDL_QUIT};
            SDL_PushEvent(&quit);
            result = GAME_SEL_QUIT;
            goto cleanup;
          }
          break;

        case SDLK_RETURN:
          if (e.key.keysym.mod & KMOD_ALT)
            toggle_fullscreen(sdl_context);
          break;

        case SDLK_F11:
          toggle_fullscreen(sdl_context);
          break;

        default:
          break;
        }
        break;
      default:
        break;
      }
    }

    if (dealing == true) {
      if (saved_n_clients < n_clients && saved_n_clients != 0)
        ma_sound_start_checked(&sound_context->sounds[SND_SERVER_JOIN].sound);
      saved_n_clients = n_clients;

      for (size_t i = 0; i < LINK_DEFS_COUNT; i++)
        ui_widget_render(&links[i]->base);

    } else {
      // Show dealing screen immediately after click
      show_loading_screen(sdl_context->renderer, font->fonts[FONT_TITLE], _("Dealing..."));
    }

    if (show_keys_overlay)
      hotkey_overlay_render(sdl_context->renderer, font, false);

    SDL_RenderPresent(sdl_context->renderer);
    SDL_Delay(16);
  }

cleanup:
  ui_destroy_all(&registry);
  return result;
}

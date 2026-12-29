/*
 hotkeys.c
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

#include "hotkeys.h"
#include "hotkey_table.h"

#include <stdio.h>
#include <string.h>

HotkeyConfig_t g_hotkey_cfg;

static SDL_Keycode resolve(const char *name, const char *label) {
  if (!name || !*name)
    return SDLK_UNKNOWN;
  SDL_Keycode kc = SDL_GetKeyFromName(name);
  if (kc == SDLK_UNKNOWN)
    dc_log(DC_LOG_ERROR, "init_hotkeys: unrecognised key name '%s' for %s", name, label);
  return kc;
}

/* For the keys that work at any time, so they would fire together with whatever
 * else is on the same key. The Hotkeys screen refuses such a clash, but a
 * player.conf written before the action existed gets its default key added
 * without a check. Clearing the name too keeps the Hotkeys screen and F1 in step. */
static void unbind_if_shared(SDL_Keycode *key, char *name, const char *config_key) {
  for (size_t i = 0; *key != SDLK_UNKNOWN && i < g_hotkey_def_count; i++) {
    const char *other = g_hotkey_defs[i].config_key;
    if (strcmp(other, config_key) != 0 && hotkey_for_config_key(other) == *key) {
      dc_log(DC_LOG_WARN, "%s is off: %s uses the same key", config_key, other);
      *key = SDLK_UNKNOWN;
      name[0] = '\0';
    }
  }
}

void init_hotkeys(PlayerConfig_t *cfg) {
  g_hotkey_cfg.check = resolve(cfg->hotkey_check, "hotkey_check");
  g_hotkey_cfg.bet = resolve(cfg->hotkey_bet, "hotkey_bet");
  g_hotkey_cfg.fold = resolve(cfg->hotkey_fold, "hotkey_fold");
  g_hotkey_cfg.call = resolve(cfg->hotkey_call, "hotkey_call");
  g_hotkey_cfg.raise = resolve(cfg->hotkey_raise, "hotkey_raise");
  g_hotkey_cfg.complete = resolve(cfg->hotkey_complete, "hotkey_complete");
  g_hotkey_cfg.discard = resolve(cfg->hotkey_discard, "hotkey_discard");
  g_hotkey_cfg.hand_rank = resolve(cfg->hotkey_hand_rank, "hotkey_hand_rank");
  g_hotkey_cfg.mute = resolve(cfg->hotkey_mute, "hotkey_mute");
  unbind_if_shared(&g_hotkey_cfg.mute, cfg->hotkey_mute, "hotkey_mute");
  unbind_if_shared(&g_hotkey_cfg.hand_rank, cfg->hotkey_hand_rank, "hotkey_hand_rank");
}

SDL_Keycode hotkey_for_config_key(const char *config_key) {
  if (!config_key)
    return SDLK_UNKNOWN;
  /* Mirrors the field assignments in init_hotkeys; the hotkey_table.h config_key
   * strings are the join between that table and these live bindings. */
  if (strcmp(config_key, "hotkey_check") == 0)
    return g_hotkey_cfg.check;
  if (strcmp(config_key, "hotkey_bet") == 0)
    return g_hotkey_cfg.bet;
  if (strcmp(config_key, "hotkey_fold") == 0)
    return g_hotkey_cfg.fold;
  if (strcmp(config_key, "hotkey_call") == 0)
    return g_hotkey_cfg.call;
  if (strcmp(config_key, "hotkey_raise") == 0)
    return g_hotkey_cfg.raise;
  if (strcmp(config_key, "hotkey_complete") == 0)
    return g_hotkey_cfg.complete;
  if (strcmp(config_key, "hotkey_discard") == 0)
    return g_hotkey_cfg.discard;
  if (strcmp(config_key, "hotkey_hand_rank") == 0)
    return g_hotkey_cfg.hand_rank;
  if (strcmp(config_key, "hotkey_mute") == 0)
    return g_hotkey_cfg.mute;
  return SDLK_UNKNOWN;
}

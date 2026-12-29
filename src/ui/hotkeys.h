/*
 hotkeys.h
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

#ifndef __HOTKEYS_H
#define __HOTKEYS_H

#include <SDL2/SDL.h>

#include "dc_config.h"

typedef struct {
  SDL_Keycode check;
  SDL_Keycode bet;
  SDL_Keycode fold;
  SDL_Keycode call;
  SDL_Keycode raise;
  SDL_Keycode complete;
  SDL_Keycode discard;
  SDL_Keycode hand_rank;
  SDL_Keycode mute;
} HotkeyConfig_t;

extern HotkeyConfig_t g_hotkey_cfg;

/* Fills g_hotkey_cfg from cfg. A hand_rank or mute key that another action also
 * uses is switched off, and its name in cfg is cleared. */
void init_hotkeys(PlayerConfig_t *cfg);

/* Resolve a hotkey table config_key (e.g. "hotkey_check") to the live keycode
 * currently bound in g_hotkey_cfg.  Returns SDLK_UNKNOWN if the key name is not
 * one of the configurable actions.  Lets the F1 overlay read the player's actual
 * bindings from the same shared table the docs use (src/ui/hotkey_table.h). */
SDL_Keycode hotkey_for_config_key(const char *config_key);

#endif

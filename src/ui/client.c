/*
 client.c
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

#include <canfigger.h>
#include <math.h>

#include <deckhandler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "client.h"
#include "client_internal.h"
#include "game.h"
#include "globals_gui.h"
#include "graphics.h"
#include "hotkeys.h"
#include "reconnect_store.h"
#include "widgets/button.h"
#include "widgets/card_text_atlas.h"
#include "widgets/dealer.h"
#include "widgets/image.h"
#include "widgets/indicator.h"
#include "widgets/nick.h"
#include "widgets/ping.h"
#include "widgets/step_scale.h"
#include "widgets/text.h"

#include "util.h"

#include <sodium.h>

// What's the max this needs to be to support the unicode suit symbol?
// SIZEOF_CARD_TEXT is defined in client.h

#define AUDIO_SLOW_WARN_MS 500 /* audio engine init/uninit blocking >= this (#307) */

#define MAX_COIN_IMAGES 16

void ma_sound_start_wrap(ma_sound *pSound, const char *file, const int line) {
  ma_result result = ma_sound_start(pSound);
  if (result != MA_SUCCESS) {
    dc_log(DC_LOG_ERROR, "[ma_sound_start] Failed (%s:%d) -> result = %d", file, line, result);
  }
}

static bool g_sound_muted = false;

bool sound_is_muted(void) { return g_sound_muted; }

TextWidget_t *muted_label_create(const Font_t *font) {
  // TRANSLATORS: Shown on screen while the player has muted the game.
  return text_widget_create(_("Sound off"), font->fonts[FONT_BOLD], DC_TEXT_ON_DARK);
}

static void apply_volume(SoundContext_t *sound_context) {
  ma_engine_set_volume(&sound_context->engine, g_sound_muted ? 0.0f : sound_context->volume);
}

void sound_handle_mute_key(const SDL_Event *event, SoundContext_t *sound_context) {
  if (event->type != SDL_KEYDOWN || event->key.repeat || g_hotkey_cfg.mute == SDLK_UNKNOWN ||
      event->key.keysym.sym != g_hotkey_cfg.mute)
    return;
  /* No sound to mute: volume 0 or --disable-audio. */
  if (!ma_engine_get_device(&sound_context->engine))
    return;
  g_sound_muted = !g_sound_muted;
  apply_volume(sound_context);
}

void detect_player_changes(const GameState_t *gs, bool was_connected[MAX_PLAYERS],
                           bool joined[MAX_PLAYERS], bool left[MAX_PLAYERS]) {
  for (int i = 0; i < MAX_PLAYERS; i++) {
    bool now = gs->player[i].is_connected;
    joined[i] = !was_connected[i] && now;
    left[i] = was_connected[i] && !now;
    was_connected[i] = now;
  }
}

/* NULL if the image can't be read. Not load_texture(), which ends the program:
 * the game can be played without a coin image. */
static SDL_Texture *load_coin_texture(SDL_Renderer *renderer, const char *base_path,
                                      const char *coin) {
  const char *subdir = "/images/";
  size_t len = strlen(base_path) + strlen(subdir) + strlen(coin) + 1;

  char *full_path = calloc_wrap(len, 1);
  snprintf(full_path, len, "%s%s%s", base_path, subdir, coin);

  SDL_Texture *tex = IMG_LoadTexture(renderer, full_path);
  if (!tex)
    dc_log(DC_LOG_ERROR, "Skipping coin image %s: %s", full_path, IMG_GetError());
  free(full_path);
  return tex;
}

typedef struct {
  SDL_Renderer *renderer;
  const char *base_path;
  SDL_Texture **out;
  size_t count, max_count;
} CoinLoad_t;

static bool load_one_coin(const char *name, void *data) {
  CoinLoad_t *load = data;
  if (load->count >= load->max_count) {
    dc_log(DC_LOG_ERROR, "Warning: more than %zu coin images found; increase MAX_COIN_IMAGES",
           load->max_count);
    return false;
  }
  char rel[512];
  snprintf(rel, sizeof rel, "coins/%s", name);
  SDL_Texture *tex = load_coin_texture(load->renderer, load->base_path, rel);
  if (tex)
    load->out[load->count++] = tex;
  return true;
}

/* Reads {base_path}/images/coins/, loads up to max_count .png files as
 * textures into out[]. Returns the number loaded. Warns if capped. */
static size_t load_coin_textures(SDL_Renderer *renderer, const char *base_path, SDL_Texture **out,
                                 size_t max_count) {
  const char *suffix = "/images/coins";
  char *dirpath = calloc_wrap(strlen(base_path) + strlen(suffix) + 1, 1);
  snprintf(dirpath, strlen(base_path) + strlen(suffix) + 1, "%s%s", base_path, suffix);

  CoinLoad_t load = {
      .renderer = renderer, .base_path = base_path, .out = out, .max_count = max_count};
  for_each_file(dirpath, ".png", load_one_coin, &load);
  free(dirpath);
  return load.count;
}

typedef struct {
  /* A copy: an abandoned attempt can still be resolving the name while the
   * player edits the original on the connect screen. */
  char host_str[MAX_INPUT_LENGTH];
  uint16_t port;
  tcpme_socket_t sock;
  SDL_atomic_t done;
  SDL_atomic_t releases;
} ConnectAttempt_t;

/* Called once by the thread when it finishes, and once by the main thread if it
 * gives up on the attempt. The second call cleans up, whichever side it is. */
static void connect_attempt_release(ConnectAttempt_t *ca) {
  if (SDL_AtomicAdd(&ca->releases, 1) == 0)
    return;
  if (tcpme_socket_valid(ca->sock))
    tcpme_close(ca->sock);
  SDL_free(ca);
}

static int connect_thread_fn(void *data) {
  ConnectAttempt_t *ca = data;
  ca->sock = tcpme_connect_timeout(ca->host_str, ca->port, CONNECT_TIMEOUT_MS);
  if (tcpme_socket_valid(ca->sock))
    tcpme_set_timeout(ca->sock, SOCKET_IO_TIMEOUT_MS);
  SDL_AtomicSet(&ca->done, 1);
  connect_attempt_release(ca);
  return 0;
}

typedef struct {
  ma_engine *engine;
  ma_result result;
  SDL_atomic_t done;
} AudioInitAttempt_t;

static int audio_init_thread_fn(void *data) {
  AudioInitAttempt_t *aa = data;
  uint32_t t0 = SDL_GetTicks();
  aa->result = ma_engine_init(NULL, aa->engine);
  uint32_t took = SDL_GetTicks() - t0;
  if (took >= AUDIO_SLOW_WARN_MS)
    dc_log(DC_LOG_WARN, "audio engine init took %ums (slow audio backend)", took);
  SDL_AtomicSet(&aa->done, 1);
  return 0;
}

/* ma_engine_uninit() never returns if the sound output was suspended or the
 * sound server went away: miniaudio's thread is waiting for it, and only
 * ma_engine_stop() wakes it. miniaudio's docs say it stops the device itself, but
 * that code is disabled because it could deadlock after the computer sleeps, so
 * this is limited to the backends that have a wakeup (PulseAudio, ALSA, WASAPI). */
static void audio_uninit(ma_engine *engine) {
  ma_device *device = ma_engine_get_device(engine);
  if (device && ma_device_get_context(device)->callbacks.onDeviceDataLoopWakeup)
    ma_engine_stop(engine);
  ma_engine_uninit(engine);
}

typedef struct {
  ma_engine *engine;
  SDL_atomic_t done;
} AudioUninitAttempt_t;

static int audio_uninit_thread_fn(void *data) {
  AudioUninitAttempt_t *au = data;
  uint32_t t0 = SDL_GetTicks();
  audio_uninit(au->engine);
  uint32_t took = SDL_GetTicks() - t0;
  if (took >= AUDIO_SLOW_WARN_MS)
    dc_log(DC_LOG_WARN, "audio engine uninit took %ums (slow audio backend)", took);
  SDL_AtomicSet(&au->done, 1);
  return 0;
}

/* miniaudio follows a changed or replugged output itself, but leaves the device
 * stopped after a driver error. Starting it again never helped with PulseAudio or
 * ALSA; Windows and macOS have not been tried. */
static void audio_restart_if_stopped(ma_engine *engine) {
  ma_device *device = ma_engine_get_device(engine);
  if (!device || ma_device_get_state(device) != ma_device_state_stopped)
    return;
  ma_result result = ma_engine_start(engine);
  dc_log(DC_LOG_WARN, "audio device had stopped; restart %s",
         result == MA_SUCCESS ? "succeeded" : "failed");
}

/* An engine that plays to nothing, so that the rest of the client needn't care
 * whether there is sound. */
static ma_result audio_init_silent(ma_engine *engine) {
  ma_engine_config config = ma_engine_config_init();
  config.noDevice = MA_TRUE;
  config.channels = 2;
  config.sampleRate = 48000;
  return ma_engine_init(&config, engine);
}

bool get_socket_context_and_run_client(PlayerConfig_t *player_config, const CliArgs_t *cli_args,
                                       const char *host_str, const uint16_t port,
                                       SdlContext_t *sdl_context, Font_t *font, Path_t *path,
                                       LinkWidget_t **links, SocketContext_t *out_socket_context,
                                       ECloseReason_t *reason) {
  SocketContext_t socket_context = {.sock = TCPME_INVALID_SOCKET};
  *reason = CLOSE_REASON_NONE;

  // Looking up the host name has no time limit, and connecting can take seconds.
  // Run each attempt on a background thread; heap-allocate the state so we
  // can safely SDL_DetachThread (rather than WaitThread) on cancel/timeout.
  // Per-attempt timeout keeps the counter advancing on slow/unreachable hosts.
  // It leaves time for a host's second address when the first does not answer.
  static const Uint32 ATTEMPT_TIMEOUT_MS = 2 * CONNECT_TIMEOUT_MS;
  static const Uint32 RETRY_INTERVAL_MS = 5000;

  ButtonWidget_t *btn_cancel = NULL;
  TextWidget_t *status_tw = NULL;
  if (sdl_context && font) {
    btn_cancel = button_widget_create_styled(_("Cancel"), &ROLE_PRIMARY, font->fonts, SDLK_ESCAPE);
    if (btn_cancel) {
      btn_cancel->base.rect.x = g_center.x - btn_cancel->base.rect.w / 2;
      btn_cancel->base.rect.y = g_center.y + 60;
    }
    char initial_status[256] = {0};
    snprintf(initial_status, sizeof(initial_status), _("Attempting connection to: %s... (%d/%d)"),
             host_str, 1, player_config->connect_attempts);
    status_tw = text_widget_create(initial_status, font->fonts[FONT_DEFAULT], DC_TEXT_ON_DARK);
    if (status_tw) {
      status_tw->base.rect.x = 10;
      status_tw->base.rect.y = g_center.y;
    }
  }

  bool cancelled = false;
  bool sdl_quit = false;
  uint8_t attempts;
  for (attempts = 0; attempts < player_config->connect_attempts; ++attempts) {
    if (status_tw && attempts > 0) {
      char tmp[256] = {0};
      snprintf(tmp, sizeof(tmp), _("Attempting connection to: %s... (%d/%d)"), host_str,
               attempts + 1, player_config->connect_attempts);
      text_widget_set_text(status_tw, tmp);
      status_tw->base.rect.x = 10;
      status_tw->base.rect.y = g_center.y;
    }

    ConnectAttempt_t *ca = SDL_malloc(sizeof(ConnectAttempt_t));
    if (!ca)
      break;
    snprintf(ca->host_str, sizeof(ca->host_str), "%s", host_str);
    ca->port = port;
    ca->sock = TCPME_INVALID_SOCKET;
    SDL_AtomicSet(&ca->done, 0);
    SDL_AtomicSet(&ca->releases, 0);

    SDL_Thread *thread = SDL_CreateThread(connect_thread_fn, "tcp_connect", ca);
    if (!thread) {
      // Fallback: blocking connect with no event handling this attempt
      ca->sock = tcpme_connect_timeout(host_str, port, CONNECT_TIMEOUT_MS);
      if (tcpme_socket_valid(ca->sock))
        tcpme_set_timeout(ca->sock, SOCKET_IO_TIMEOUT_MS);
      SDL_AtomicSet(&ca->done, 1);
    }

    Uint32 attempt_start = SDL_GetTicks();
    bool timed_out = false;

    while (!SDL_AtomicGet(&ca->done) && !cancelled && !sdl_quit) {
      if (SDL_GetTicks() - attempt_start >= ATTEMPT_TIMEOUT_MS) {
        timed_out = true;
        break;
      }
      if (sdl_context) {
        clear_screen(sdl_context->renderer);
        if (status_tw)
          status_tw->base.render(&status_tw->base);
        if (btn_cancel)
          ui_widget_render(&btn_cancel->base);
        SDL_RenderPresent(sdl_context->renderer);
      }
      SDL_Event e;
      while (SDL_PollEvent(&e)) {
        SDL_Point mp = {e.button.x, e.button.y};
        if (e.type == SDL_QUIT) {
          sdl_quit = true;
        } else if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) {
          cancelled = true;
        } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
          if (btn_cancel && SDL_PointInRect(&mp, &btn_cancel->base.rect))
            cancelled = true;
        } else if (e.type == SDL_MOUSEMOTION) {
          SDL_Point mmp = {e.motion.x, e.motion.y};
          if (btn_cancel)
            btn_cancel->base.hovered = SDL_PointInRect(&mmp, &btn_cancel->base.rect);
        }
      }
      SDL_Delay(16);
    }

    if (thread && !SDL_AtomicGet(&ca->done)) {
      // Cancelled or timed out while the thread was running: leave it behind.
      connect_attempt_release(ca);
      SDL_DetachThread(thread);
      thread = NULL;
    } else {
      // Thread finished normally; safe to wait and free.
      if (thread)
        SDL_WaitThread(thread, NULL);
      tcpme_socket_t s = ca->sock;
      SDL_free(ca);
      ca = NULL;
      if (tcpme_socket_valid(s)) {
        socket_context.sock = s;
        break;
      }
    }

    if (cancelled || sdl_quit)
      break;

    if (!timed_out)
      dc_log(DC_LOG_ERROR, "Attempt %d: Failed to connect to server: %s", attempts + 1,
             tcpme_get_error());

    // Wait out the remainder of RETRY_INTERVAL_MS, for a connect that fails
    // immediately (e.g. ECONNREFUSED). Skip on last attempt.
    if (attempts < (uint8_t)(player_config->connect_attempts - 1)) {
      Uint32 elapsed = SDL_GetTicks() - attempt_start;
      Uint32 wait_ms = elapsed < RETRY_INTERVAL_MS ? RETRY_INTERVAL_MS - elapsed : 0;
      Uint32 start = SDL_GetTicks();
      while (SDL_GetTicks() - start < wait_ms && !cancelled && !sdl_quit) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
          SDL_Point mp = {e.button.x, e.button.y};
          if (e.type == SDL_QUIT) {
            sdl_quit = true;
          } else if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) {
            cancelled = true;
          } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
            if (btn_cancel && SDL_PointInRect(&mp, &btn_cancel->base.rect))
              cancelled = true;
          } else if (e.type == SDL_MOUSEMOTION) {
            SDL_Point mmp = {e.motion.x, e.motion.y};
            if (btn_cancel)
              btn_cancel->base.hovered = SDL_PointInRect(&mmp, &btn_cancel->base.rect);
          }
        }
        SDL_Delay(16);
      }
    }
  }

  if (btn_cancel)
    ui_widget_destroy(&btn_cancel->base);
  if (status_tw)
    ui_widget_destroy(&status_tw->base);

  if (cancelled || sdl_quit) {
    /* The connection may have come through in the same moment. */
    if (tcpme_socket_valid(socket_context.sock))
      tcpme_close(socket_context.sock);
    return !sdl_quit;
  }
  if (!tcpme_socket_valid(socket_context.sock)) {
    printf("All %d attempts failed.\n", attempts);
    *reason = CLOSE_REASON_UNREACHABLE;
    return true;
  }

  tcpme_socket_t sock = socket_context.sock;
  {
    /* Reconnect with stack (#112). Present the token stored for this server and
       nick, then keep whatever the server issues back. The server is known by its
       id: one on the LAN can be listed by its IPv4 address one time and by an IPv6
       address the next. Loading from disk rather than a process-static covers the
       client having exited in between -- a crash, or the player closing it after a
       drop and starting it again.

       A stale or unknown token is not an error: the server forgets holds on
       expiry and on restart and falls through to a normal join, so there is
       nothing to handle here beyond storing the replacement. */
    unsigned char token[RECONNECT_TOKEN_LEN];
    bool opened = start_session(sock, 0, &socket_context);
    if (opened) {
      reconnect_store_load(socket_context.server_id, player_config->nick, token);
      opened = claim_seat(&socket_context, token);
      if (opened)
        reconnect_store_save(socket_context.server_id, player_config->nick, token);
      sodium_memzero(token, sizeof token);
    }
    if (!opened) {
      *reason = socket_context.close_reason;
      return true;
    }
  }

  if (!dc_test_mode) {
    const char *env_pw = getenv("DC_PASSWORD");
    const char *password = env_pw ? env_pw : player_config->password;
    if (authenticate_with_server(sock, password) < 0)
      dc_log(DC_LOG_ERROR, "Authentication attempt failed");

    GameState_t game_state = {0};
    GameSettings_t game_settings = {0};
    ClientState_t client_state = {0};
    char *nick = player_config->nick;
    uint16_t len = (uint16_t)strlen(nick);
    uint16_t net_len = SDL_SwapBE16(len);
    /* Short-circuit: if the length prefix fails, don't send the nick bytes --
     * the server would misparse them as the start of the next message. */
    if (send_all_tcp(sock, &net_len, sizeof(net_len)) != 0 ||
        send_all_tcp(sock, player_config->nick, len) != 0)
      dc_log(DC_LOG_ERROR, "Failed to send player nick to server");

    const Uint32 timeout = 2000;    // 2 seconds
    const Uint32 retry_delay = 100; // milliseconds per retry

    Uint32 start_time = SDL_GetTicks(); // milliseconds
    ERecvStatus_t recv_status;
    do {
      recv_status = recv_game_settings(sock, socket_context.set, &game_settings);
      if (recv_status == RECV_SUCCESS) {
        break;
      } else if (recv_status == RECV_ERROR) {
        dc_log(DC_LOG_ERROR, "Failed to receive game settings");
        goto join_failed;
      }

      SDL_Delay(retry_delay);
    } while (SDL_GetTicks() - start_time < timeout);

    start_time = SDL_GetTicks(); // milliseconds
    do {
      recv_status =
          recv_game_state(&socket_context, &game_state, &client_state, game_settings.client_id);

      if (recv_status == RECV_SUCCESS) {
        break;
      } else if (recv_status == RECV_ERROR) {
        dc_log(DC_LOG_ERROR, "Failed to receive initial game state");
        goto join_failed;
      }

      SDL_Delay(retry_delay);
    } while (SDL_GetTicks() - start_time < timeout);
    if (recv_status != RECV_SUCCESS)
      goto join_failed;

    bool went_back_result = false;
    bool audio_sdl_quit = false;
    size_t i;
    size_t n_sounds_init = 0;
    size_t n_coin_sounds_init = 0;
    size_t n_coin_images = 0;
    SDL_Texture *coin_textures[MAX_COIN_IMAGES] = {NULL};
    SoundContext_t sound_context = {0};
    ma_result audio_result;
    if (player_config->volume == 0 || cli_args->disable_audio) {
      audio_result = audio_init_silent(&sound_context.engine);
    } else {
      // ma_engine_init blocks for about 10 seconds when the sound server can't be
      // reached. Run it on a background thread so the window stays responsive.
      verbose_puts("Initializing audio engine (powered by miniaudio: https://miniaud.io/)");
      AudioInitAttempt_t aa = {.engine = &sound_context.engine};
      SDL_AtomicSet(&aa.done, 0);
      SDL_Thread *audio_thread = SDL_CreateThread(audio_init_thread_fn, "audio_init", &aa);
      if (!audio_thread)
        audio_init_thread_fn(&aa);
      while (!SDL_AtomicGet(&aa.done)) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
          if (e.type == SDL_QUIT)
            audio_sdl_quit = true;
        }
        SDL_Delay(16);
      }
      if (audio_thread)
        SDL_WaitThread(audio_thread, NULL);
      audio_result = aa.result;
      if (audio_result != MA_SUCCESS) {
        fprintf(
            stderr,
            "Warning: Failed to initialize audio engine (code: %d), continuing without audio.\n",
            audio_result);
        audio_result = audio_init_silent(&sound_context.engine);
      }
    }
    if (audio_result != MA_SUCCESS) {
      dc_log(DC_LOG_ERROR, "Error: Failed to initialize audio engine (code: %d).", audio_result);
      exit(EXIT_FAILURE);
    }
    if (audio_sdl_quit)
      goto cleanup_audio;
    sound_context.volume = player_config->volume * .1f;
    apply_volume(&sound_context);

    // Using {0} or {{0}} for the The ma_sound field initializer doesn't work so
    // using 'ma_tmp' instead
    ma_sound ma_tmp = {0};
    Sound_t sounds[] = {[SND_SERVER_JOIN] = {"server_join.wav", ma_tmp},
                        [SND_MY_TURN] = {"my_turn.wav", ma_tmp},
                        [SND_MY_TURN_LAST_CHANCE] = {"my_turn_last_chance.wav", ma_tmp},
                        [SND_GAME_OVER] = {"game_over.wav", ma_tmp}};

    Sound_t coin_hit_sounds[] = {
        {"coin_hit_001.wav", ma_tmp}, {"coin_hit_002.wav", ma_tmp}, {"coin_hit_003.wav", ma_tmp},
        {"coin_hit_004.wav", ma_tmp}, {"coin_hit_005.wav", ma_tmp}, {"coin_hit_006.wav", ma_tmp},
        {"coin_hit_007.wav", ma_tmp},
    };

    sound_context.coin_array_size = ARRAY_SIZE(coin_hit_sounds);

    sound_context.sounds = sounds;
    sound_context.coin_hit_sounds = coin_hit_sounds;
    for (i = 0; i < SND_NUM_SOUNDS; i++) {
      char *sub = canfigger_path_join("sounds", sounds[i].filename);
      char *snd_path = canfigger_path_join(path->data, sub);
      free(sub);
      if (!snd_path) {
        dc_log(DC_LOG_ERROR, "Failed to build sound path %zd", i);
        goto cleanup_audio;
      }
      bool ok = ma_sound_init_from_file(&sound_context.engine, snd_path, 0, NULL, NULL,
                                        &sounds[i].sound) == MA_SUCCESS;
      free(snd_path);
      if (!ok) {
        dc_log(DC_LOG_ERROR, "Failed to init sound %zd", i);
        goto cleanup_audio;
      }
      n_sounds_init++;
    }

    for (i = 0; i < ARRAY_SIZE(coin_hit_sounds); i++) {
      char *sub = canfigger_path_join("sounds/coin", coin_hit_sounds[i].filename);
      char *snd_path = canfigger_path_join(path->data, sub);
      free(sub);
      if (!snd_path) {
        dc_log(DC_LOG_ERROR, "Failed to build sound path %zd", i);
        goto cleanup_audio;
      }
      bool ok = ma_sound_init_from_file(&sound_context.engine, snd_path, 0, NULL, NULL,
                                        &coin_hit_sounds[i].sound) == MA_SUCCESS;
      free(snd_path);
      if (!ok) {
        dc_log(DC_LOG_ERROR, "Failed to init sound %zd", i);
        goto cleanup_audio;
      }
      n_coin_sounds_init++;
    }

    n_coin_images =
        load_coin_textures(sdl_context->renderer, path->data, coin_textures, MAX_COIN_IMAGES);

    {
      bool running = true;
      bool went_back = false;
      bool connection_lost = false;
      do {
        audio_restart_if_stopped(&sound_context.engine);
        EGameSelResult_t sel =
            handle_game_selection(player_config, &socket_context, &game_settings, &game_state,
                                  &client_state, sdl_context, font, &sound_context, links, path);
        if (sel == GAME_SEL_ERROR)
          connection_lost = true;
        if (sel == GAME_SEL_BACK || sel == GAME_SEL_ERROR || sel == GAME_SEL_QUIT) {
          went_back = true;
          break;
        }

        EGameLogicResult_t result =
            handle_game_logic(player_config, &socket_context, &game_settings, &game_state,
                              sdl_context, font, &sound_context, coin_textures, n_coin_images);
        if (result == GAME_LOGIC_DISCONNECTED)
          went_back = connection_lost = true;
        running = (result == GAME_LOGIC_AT_MENU);
      } while (running);
      went_back_result = went_back;
      if (connection_lost)
        *reason = socket_context.close_reason != CLOSE_REASON_NONE ? socket_context.close_reason
                                                                   : CLOSE_REASON_LOST;
    }
  cleanup_audio:
    for (i = 0; i < n_sounds_init; i++)
      ma_sound_uninit(&sounds[i].sound);
    for (i = 0; i < n_coin_sounds_init; i++)
      ma_sound_uninit(&coin_hit_sounds[i].sound);
    for (i = 0; i < n_coin_images; i++)
      SDL_DestroyTexture(coin_textures[i]);
    {
      /* Off the main thread for two reasons: a sound server that doesn't answer
       * would freeze the window, and on Windows miniaudio calls CoUninitialize()
       * here, which on the main thread would release SDL's use of COM. */
      AudioUninitAttempt_t au = {.engine = &sound_context.engine};
      SDL_AtomicSet(&au.done, 0);
      SDL_Thread *uninit_thread = SDL_CreateThread(audio_uninit_thread_fn, "audio_uninit", &au);
      if (!uninit_thread)
        audio_uninit_thread_fn(&au);
      while (!SDL_AtomicGet(&au.done)) {
        SDL_PumpEvents();
        SDL_Delay(16);
      }
      if (uninit_thread)
        SDL_WaitThread(uninit_thread, NULL);
    }
    socket_cleanup(&socket_context);

    return went_back_result;
  } else {
    /* Headless callers (the test harness) pass a non-NULL out_socket_context to
       take ownership of the still-open socket + its set; hand it over. When no
       caller is taking it (out_socket_context == NULL, e.g. the GUI in main.c),
       free it here so socket_context.set doesn't leak. */
    if (out_socket_context)
      *out_socket_context = socket_context;
    else
      socket_cleanup(&socket_context);
    return false;
  }

join_failed:
  *reason = socket_context.close_reason != CLOSE_REASON_NONE ? socket_context.close_reason
                                                             : CLOSE_REASON_JOIN_FAILED;
  socket_cleanup(&socket_context);
  return true;
}

void do_sdl_cleanup(SdlContext_t *sdl_context) {
  /* Atlas + felt textures are tied to sdl_context->renderer — must be freed
   * before the renderer they were created with. */
  card_text_atlas_destroy();
  felt_destroy();
  logo_destroy();
  SDL_DestroyRenderer(sdl_context->renderer);
  SDL_DestroyWindow(sdl_context->window);
  SDL_Quit();
}

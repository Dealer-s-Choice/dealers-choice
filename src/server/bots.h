/*
 bots.h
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

/* Bots started by the server (#396).
 *
 * Each one is a child process that runs the code in bot.c and joins over TCP
 * like any client. The server gives it a random token, which the bot sends where
 * a player sends a reconnect claim. The token works once. No other bot can join,
 * and a bot is never an admin.
 *
 * A bot process ends by itself when its connection closes, so removing a bot
 * from the table is all it takes to stop it. */

#ifndef __BOTS_H
#define __BOTS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef _WIN32
#include "dc_windows.h"
typedef HANDLE BotPid_t;
#else
#include <sys/types.h>
typedef pid_t BotPid_t;
#endif

#include "types.h"

typedef struct BotProc_t {
  bool active; /* started, and its exit not yet seen */
  bool joined; /* its token has been used */
  BotPid_t pid;
  unsigned char token[RECONNECT_TOKEN_LEN];
  int number;        /* N in its nick, "BotN" */
  uint32_t deadline; /* dc_get_ticks() value by which it has to join */
} BotProc_t;

typedef struct Bots_t {
  char host[TCPME_ADDRSTRLEN];
  uint16_t port;
  int32_t delay_ms; /* see bot_run() */
  int to_start;     /* bots from server.conf or --bots that have yet to be started */
  bool seated[MAX_CLIENTS];
  /* Twice the seats: a bot that was removed may still be exiting when the next
   * one starts. */
  BotProc_t proc[2 * MAX_CLIENTS];
} Bots_t;

/* bind_address is the numeric address that the server listens on, or NULL when it
 * listens on all interfaces. to_start is the number of bots to begin with; after
 * those, only an admin can add one. delay_ms is passed on to bot_run(). */
void bots_init(Bots_t *bots, const char *bind_address, uint16_t port, int to_start,
               int32_t delay_ms);

/* Notice bots that have exited, and start the ones the server begins with. Call
 * it regularly; it never waits. */
void bots_service(ArgsBroadcastGameState_t *args);

/* Start one more bot, if there is a seat for it. */
void bots_add(ArgsBroadcastGameState_t *args);

/* The seat of a bot that can make room for a player, or -1. Prefers one that is
 * not in the current hand. */
int8_t bots_seat_to_give_up(const ArgsBroadcastGameState_t *args);

/* Use up a token. Returns NULL if it does not belong to a bot that was started
 * here and has not joined yet. */
const BotProc_t *bots_take_token(Bots_t *bots, const unsigned char token[RECONNECT_TOKEN_LEN]);

/* True if a bot is about to connect from this address. Such a connection is
 * let through to the token check even if a ban or a limit applies to the
 * address, which players on the server's computer share. */
bool bots_expected_from(const Bots_t *bots, const char *ip);

#ifdef _WIN32
/* Windows has no fork(), so there a bot is a second copy of the server program.
 * If this process is one, run the bot and return true, with its exit code. */
bool bots_run_child(int argc, char *argv[], int *exit_code);
#endif

#endif

/*
 bots.c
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

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <sodium.h>

#include "bot.h"
#include "bots.h"
#include "dc_time.h"
#include "server_internal.h"
#include "util.h"

#define BOT_JOIN_TIMEOUT_MS 15000

#define N_PROCS ((int)ARRAY_SIZE(((Bots_t *)0)->proc))

void bots_init(Bots_t *bots, const char *bind_address, uint16_t port, int to_start,
               int32_t delay_ms) {
  memset(bots, 0, sizeof(*bots));
  if (!bind_address || strcmp(bind_address, "0.0.0.0") == 0)
    bind_address = "127.0.0.1";
  else if (strcmp(bind_address, "::") == 0)
    bind_address = "::1";
  snprintf(bots->host, sizeof(bots->host), "%s", bind_address);
  bots->port = port;
  bots->to_start = to_start;
  bots->delay_ms = delay_ms;
}

static int count_joining(const Bots_t *bots) {
  int n = 0;
  for (int i = 0; i < N_PROCS; i++)
    if (bots->proc[i].active && !bots->proc[i].joined)
      n++;
  return n;
}

#ifdef _WIN32

/* Carries the token, as hex, to the copy of the server that will be the bot. */
#define BOT_TOKEN_ENV "DC_BOT_TOKEN"
/* The log settings, which a forked bot would have inherited. */
#define BOT_VERBOSE_ENV "DC_BOT_VERBOSE" /* "1" for --verbose, "2" for --debug */
#define BOT_LOG_FILE_ENV "DC_BOT_LOG_FILE"
/* Set only if --bot-delay was given. */
#define BOT_DELAY_ENV "DC_BOT_DELAY"

static bool spawn_bot(const ArgsBroadcastGameState_t *args, BotProc_t *proc, const char *nick) {
  const Bots_t *bots = args->bots;
  char program[MAX_PATH];
  if (!get_exe_path(program, sizeof(program))) {
    dc_log(DC_LOG_ERROR, "Cannot start a bot: the path of this program is not known");
    return false;
  }
  char cmdline[MAX_PATH + 128];
  snprintf(cmdline, sizeof(cmdline), "\"%s\" %s %u %s", program, bots->host, (unsigned)bots->port,
           nick);

  char token_hex[2 * RECONNECT_TOKEN_LEN + 1];
  sodium_bin2hex(token_hex, sizeof(token_hex), proc->token, sizeof(proc->token));
  SetEnvironmentVariableA(BOT_TOKEN_ENV, token_hex);
  sodium_memzero(token_hex, sizeof(token_hex));
  SetEnvironmentVariableA(BOT_VERBOSE_ENV, dc_debug ? "2" : verbose ? "1" : NULL);
  SetEnvironmentVariableA(BOT_LOG_FILE_ENV, dc_log_get_file());
  char delay[16];
  snprintf(delay, sizeof(delay), "%d", (int)bots->delay_ms);
  SetEnvironmentVariableA(BOT_DELAY_ENV, bots->delay_ms != BOT_DELAY_NORMAL ? delay : NULL);
  STARTUPINFOA si = {.cb = sizeof(si)};
  PROCESS_INFORMATION pi = {0};
  /* No inherited handles, or the bot would keep other players' sockets open. */
  const bool ok = CreateProcessA(program, cmdline, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
  const DWORD error = GetLastError();
  SetEnvironmentVariableA(BOT_TOKEN_ENV, NULL);
  if (!ok) {
    dc_log(DC_LOG_ERROR, "Cannot start a bot: error %lu", (unsigned long)error);
    return false;
  }
  CloseHandle(pi.hThread);
  proc->pid = pi.hProcess;
  return true;
}

bool bots_run_child(int argc, char *argv[], int *exit_code) {
  const char *token_hex = getenv(BOT_TOKEN_ENV);
  if (!token_hex || argc != 4)
    return false;
  *exit_code = 1;
  const char *verbosity = getenv(BOT_VERBOSE_ENV);
  verbose = verbosity != NULL;
  dc_debug = verbose && strcmp(verbosity, "2") == 0;
  const char *log_file = getenv(BOT_LOG_FILE_ENV);
  if (log_file)
    dc_log_set_file(log_file);
  int32_t delay_ms = BOT_DELAY_NORMAL;
  const char *delay = getenv(BOT_DELAY_ENV);
  if (delay) {
    unsigned long ms;
    parse_unsigned(delay, UINT16_MAX, &ms);
    delay_ms = (int32_t)ms;
  }
  unsigned char token[RECONNECT_TOKEN_LEN];
  size_t token_len = 0;
  unsigned long port;
  parse_unsigned(argv[2], UINT16_MAX, &port);
  if (sodium_init() < 0 || tcpme_init() != 0 ||
      sodium_hex2bin(token, sizeof(token), token_hex, strlen(token_hex), NULL, &token_len, NULL) !=
          0 ||
      token_len != sizeof(token))
    return true;
  *exit_code = bot_run(argv[1], (uint16_t)port, argv[3], token, delay_ms);
  tcpme_quit();
  return true;
}

#else

/* A copy left open in a bot would hold the connection open after the server has
 * closed it. */
static void close_inherited_sockets(const ArgsBroadcastGameState_t *args) {
  for (int i = 0; i < MAX_CLIENTS; i++)
    if (tcpme_socket_valid(args->clients[i]))
      tcpme_close(args->clients[i]);
  for (int i = 0; i < *args->pending_count; i++)
    tcpme_close(args->pending[i].sock);
  for (int i = 0; i < args->closing->count; i++)
    tcpme_close(args->closing->conn[i].sock);
  if (tcpme_socket_valid(args->lan_discovery_sock))
    tcpme_close(args->lan_discovery_sock);
  if (tcpme_socket_valid(args->lan_discovery_sock6))
    tcpme_close(args->lan_discovery_sock6);
  tcpme_close(*args->server_sock);
}

static bool spawn_bot(const ArgsBroadcastGameState_t *args, BotProc_t *proc, const char *nick) {
  fflush(NULL); /* or both processes would write out what is still buffered */
  const pid_t pid = fork();
  if (pid == -1) {
    dc_log(DC_LOG_ERROR, "Cannot start a bot: fork: %s", strerror(errno));
    return false;
  }
  if (pid == 0) {
    close_inherited_sockets(args);
    const int rc =
        bot_run(args->bots->host, args->bots->port, nick, proc->token, args->bots->delay_ms);
    fflush(NULL);
    _exit(rc);
  }
  proc->pid = pid;
  return true;
}

#endif

static unsigned long process_id(const BotProc_t *proc) {
#ifdef _WIN32
  return GetProcessId(proc->pid);
#else
  return (unsigned long)proc->pid;
#endif
}

static bool has_exited(BotProc_t *proc) {
#ifdef _WIN32
  if (WaitForSingleObject(proc->pid, 0) == WAIT_TIMEOUT)
    return false;
  CloseHandle(proc->pid);
  return true;
#else
  return waitpid(proc->pid, NULL, WNOHANG) != 0;
#endif
}

static void kill_bot(const BotProc_t *proc) {
#ifdef _WIN32
  TerminateProcess(proc->pid, 1);
#else
  kill(proc->pid, SIGKILL);
#endif
}

static bool number_in_use(const Bots_t *bots, int number) {
  for (int i = 0; i < N_PROCS; i++)
    if (bots->proc[i].active && bots->proc[i].number == number)
      return true;
  return false;
}

void bots_add(ArgsBroadcastGameState_t *args) {
  Bots_t *bots = args->bots;
  /* A joining bot has no seat yet, so it is not in the count of taken ones. */
  if (count_active_clients(args->slot_taken) + count_joining(bots) >= MAX_CLIENTS)
    return;
  BotProc_t *proc = NULL;
  for (int i = 0; i < N_PROCS && !proc; i++)
    if (!bots->proc[i].active)
      proc = &bots->proc[i];
  if (!proc)
    return;

  int number = 1;
  while (number_in_use(bots, number))
    number++;

  memset(proc, 0, sizeof(*proc));
  proc->number = number;
  proc->deadline = dc_get_ticks() + BOT_JOIN_TIMEOUT_MS;
  randombytes_buf(proc->token, sizeof(proc->token));
  char nick[SIZEOF_NICK];
  snprintf(nick, sizeof(nick), "Bot%d", number);
  if (!spawn_bot(args, proc, nick))
    return;
  proc->active = true;
  dc_log(DC_LOG_INFO, "Started %s (process %lu)", nick, process_id(proc));
}

void bots_service(ArgsBroadcastGameState_t *args) {
  Bots_t *bots = args->bots;
  const uint32_t now = dc_get_ticks();

  for (int i = 0; i < N_PROCS; i++) {
    BotProc_t *proc = &bots->proc[i];
    if (!proc->active)
      continue;
    if (has_exited(proc)) {
      proc->active = false;
      if (!proc->joined)
        dc_log(DC_LOG_ERROR, "Bot%d exited without joining", proc->number);
    } else if (!proc->joined && dc_ticks_reached(now, proc->deadline)) {
      dc_log(DC_LOG_ERROR, "Bot%d did not join in time; stopping it", proc->number);
      kill_bot(proc);
      proc->deadline = now + BOT_JOIN_TIMEOUT_MS;
    }
  }

  /* One after the other, so that they sit in the order of their numbers. */
  if (bots->to_start > 0 && count_joining(bots) == 0) {
    bots->to_start--;
    bots_add(args);
  }
}

int8_t bots_seat_to_give_up(const ArgsBroadcastGameState_t *args) {
  int8_t seat = -1;
  for (int8_t i = 0; i < MAX_CLIENTS; i++) {
    if (!args->bots->seated[i])
      continue;
    if (!args->game_state->player[i].in)
      return i;
    seat = i;
  }
  return seat;
}

const BotProc_t *bots_take_token(Bots_t *bots, const unsigned char token[RECONNECT_TOKEN_LEN]) {
  for (int i = 0; i < N_PROCS; i++) {
    BotProc_t *proc = &bots->proc[i];
    if (proc->active && !proc->joined &&
        sodium_memcmp(proc->token, token, RECONNECT_TOKEN_LEN) == 0) {
      proc->joined = true;
      sodium_memzero(proc->token, sizeof(proc->token));
      return proc;
    }
  }
  return NULL;
}

bool bots_expected_from(const Bots_t *bots, const char *ip) {
  return count_joining(bots) > 0 && strcmp(ip, bots->host) == 0;
}

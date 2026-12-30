/*
 cli.c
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

/* Command-line parsing shared by the GUI and headless-server binaries.
 * SDL-free; part of libdc_core. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bot.h"
#include "cli.h"
#include "config.h"
#include "game.h"
#include "getlongopt.h"
#include "types.h"
#include "util.h"

static void print_version(void) {
  fputs(DEALERSCHOICE_FORMAL_NAME " v" DEALERSCHOICE_VERSION "\n", stdout);
  fputs(DEALERSCHOICE_URL "\n", stdout);
  putchar('\n');
}

/* By number: game_choices[] is in menu order. */
static void list_games(FILE *out) {
  for (int type = 1; type <= UINT8_MAX; type++) {
    const GameChoice_t *choice = find_game_choice_by_type((uint8_t)type);
    if (choice)
      fprintf(out, "%3d  %s\n", type, choice->str);
  }
}

static uint8_t parse_game(const char *arg) {
  unsigned long type;
  parse_unsigned(arg, UINT8_MAX, &type);
  if (find_game_choice_by_type((uint8_t)type))
    return (uint8_t)type;

  fprintf(stderr, "--game-type: there is no game %lu. The games are:\n", type);
  list_games(stderr);
  exit(EXIT_FAILURE);
}

static uint8_t parse_deuces_rule(const char *arg) {
  if (strcmp(arg, "dealer") == 0)
    return DEUCES_DEALER;
  if (strcmp(arg, "off") == 0)
    return DEUCES_OFF;
  if (strcmp(arg, "on") == 0)
    return DEUCES_ON;
  fprintf(stderr, "--deuces-wild must be dealer, off or on, not '%s'\n", arg);
  exit(EXIT_FAILURE);
}

CliArgs_t parse_cli_args(int argc, char *argv[]) {
  enum {
    OPT_SERVER = 1,
    OPT_HOST,
    OPT_PORT,
    OPT_VERSION,
    OPT_VERBOSE,
    OPT_DEBUG,
    OPT_DISABLE_AUDIO,
    OPT_AUTO_CONNECT,
    OPT_CARD_PREVIEW,
    OPT_LOG_FILE,
    OPT_DISABLE_REGISTRY_BROWSER,
    OPT_CLIENT_DISCOVERY_PORT,
  };

  static const glopt_option_t options[] = {{"server", GLOPT_NO_ARG, OPT_SERVER, 0},
                                           {"host", GLOPT_REQUIRED_ARG, OPT_HOST, 0},
                                           {"port", GLOPT_REQUIRED_ARG, OPT_PORT, 0},
                                           {"version", GLOPT_NO_ARG, OPT_VERSION, 0},
                                           {"verbose", GLOPT_NO_ARG, OPT_VERBOSE, 0},
                                           {"debug", GLOPT_NO_ARG, OPT_DEBUG, 0},
                                           {"disable-audio", GLOPT_NO_ARG, OPT_DISABLE_AUDIO, 0},
                                           {"auto-connect", GLOPT_NO_ARG, OPT_AUTO_CONNECT, 0},
                                           {"card-preview", GLOPT_NO_ARG, OPT_CARD_PREVIEW, 0},
                                           {"log-file", GLOPT_REQUIRED_ARG, OPT_LOG_FILE, 0},
                                           {"disable-registry-browser", GLOPT_NO_ARG,
                                            OPT_DISABLE_REGISTRY_BROWSER, 0},
                                           {"discovery-port", GLOPT_REQUIRED_ARG,
                                            OPT_CLIENT_DISCOVERY_PORT, 0},
                                           {NULL, 0, 0, 0}};

  glopt_parser_t parser;
  glopt_init(&parser, options);
  CliArgs_t cli_args = {0};

  /* Deterministic test mode (fixed deck, short timeouts) is enabled via the
   * DC_TEST environment variable, not a user-facing flag. */
  const char *dc_test_env = getenv("DC_TEST");
  dc_test_mode = (dc_test_env && strcmp(dc_test_env, "1") == 0);

  int opt;
  while ((opt = glopt_next(&parser, argc, argv)) != -1) {
    switch (opt) {
    case OPT_SERVER:
      /* The server has moved to its own binary; this is a deprecation stub. */
      fputs("The server now runs as a separate program.\n"
            "Use '" DEALERSCHOICE_NAME "-server' instead (run it with --help for options).\n",
            stderr);
      exit(EXIT_FAILURE);
      break;
    case OPT_HOST:
      cli_args.host = parser.optarg;
      break;
    case OPT_PORT: {
      unsigned long port_val;
      parse_unsigned(parser.optarg, UINT16_MAX, &port_val);
      cli_args.port = (uint16_t)port_val;
      break;
    }
    case OPT_VERSION:
      print_version();
      exit(EXIT_SUCCESS);
      break;
    case OPT_VERBOSE:
      verbose = true;
      break;
    case OPT_DEBUG:
      verbose = true;
      dc_debug = true;
      break;
    case OPT_DISABLE_AUDIO:
      cli_args.disable_audio = true;
      break;
    case OPT_AUTO_CONNECT:
      cli_args.auto_connect = true;
      break;
    case OPT_CARD_PREVIEW:
      cli_args.card_preview = true;
      break;
    case OPT_LOG_FILE:
      dc_log_set_file(parser.optarg);
      break;
    case OPT_DISABLE_REGISTRY_BROWSER:
      cli_args.disable_registry_browser = true;
      break;
    case OPT_CLIENT_DISCOVERY_PORT: {
      unsigned long dp;
      parse_unsigned(parser.optarg, UINT16_MAX, &dp);
      cli_args.discovery_port = (uint16_t)dp;
      break;
    }
    case '?':
    default:
      print_version();
      fputs(
          "Usage: " DEALERSCHOICE_NAME " [options]   (run a server with '" DEALERSCHOICE_NAME
          "-server')\n"
          "  --host [IP]\n"
          "  --port [port]\n"
          "  --disable-audio\n"
          "  --disable-registry-browser Do not query the registry for the internet server list\n"
          "  --discovery-port [port]    LAN discovery UDP port; must match the servers on your "
          "LAN\n"
          "  --auto-connect             Connect immediately using host/port from player.conf\n"
          "  --verbose\n"
          "  --debug                    Verbose plus per-opcode trace (DC_LOG_DEBUG)\n"
          "  --log-file [path]          Write timestamped diagnostics to a file (useful for a GUI "
          "client with no console)\n"
          "  --version\n"
          "\n"
          "Testing options:\n"
          "  --card-preview             Open a window showing sample cards and all card backs;\n"
          "                             x/ESC to exit\n",
          stderr);
      exit(EXIT_FAILURE);
    }
  }
  return cli_args;
}

CliArgs_t parse_server_args(int argc, char *argv[]) {
  enum {
    OPT_LOG_GAME_RESULTS = 1,
    OPT_LOG_HANDS,
    OPT_CONF,
    OPT_BIND,
    OPT_PORT,
    OPT_DISCOVERY_PORT,
    OPT_VERSION,
    OPT_VERBOSE,
    OPT_DEBUG,
    OPT_DISABLE_TIMEOUT,
    OPT_AUTODEAL,
    OPT_BOTS,
    OPT_BOT_DELAY,
    OPT_GAME_TYPE,
    OPT_LIST_GAMES,
    OPT_DEUCES_WILD,
    OPT_DISABLE_PUBLISH,
    OPT_DISABLE_LAN_DISCOVERY,
    OPT_LOG_FILE,
  };

  static const glopt_option_t options[] = {
      {"log-game-results", GLOPT_REQUIRED_ARG, OPT_LOG_GAME_RESULTS, 0},
      {"log-hands", GLOPT_REQUIRED_ARG, OPT_LOG_HANDS, 0},
      {"conf", GLOPT_REQUIRED_ARG, OPT_CONF, 0},
      {"bind-address", GLOPT_REQUIRED_ARG, OPT_BIND, 0},
      {"port", GLOPT_REQUIRED_ARG, OPT_PORT, 0},
      {"discovery-port", GLOPT_REQUIRED_ARG, OPT_DISCOVERY_PORT, 0},
      {"version", GLOPT_NO_ARG, OPT_VERSION, 0},
      {"verbose", GLOPT_NO_ARG, OPT_VERBOSE, 0},
      {"debug", GLOPT_NO_ARG, OPT_DEBUG, 0},
      {"disable-timeout", GLOPT_NO_ARG, OPT_DISABLE_TIMEOUT, 0},
      {"autodeal", GLOPT_NO_ARG, OPT_AUTODEAL, 0},
      {"bots", GLOPT_REQUIRED_ARG, OPT_BOTS, 0},
      {"bot-delay", GLOPT_REQUIRED_ARG, OPT_BOT_DELAY, 0},
      {"game-type", GLOPT_REQUIRED_ARG, OPT_GAME_TYPE, 0},
      {"list-games", GLOPT_NO_ARG, OPT_LIST_GAMES, 0},
      {"deuces-wild", GLOPT_REQUIRED_ARG, OPT_DEUCES_WILD, 0},
      {"disable-publish", GLOPT_NO_ARG, OPT_DISABLE_PUBLISH, 0},
      {"disable-lan-discovery", GLOPT_NO_ARG, OPT_DISABLE_LAN_DISCOVERY, 0},
      {"log-file", GLOPT_REQUIRED_ARG, OPT_LOG_FILE, 0},
      {NULL, 0, 0, 0}};

  glopt_parser_t parser;
  glopt_init(&parser, options);
  CliArgs_t cli_args = {0};
  cli_args.run_server_flag = true;
  cli_args.bot_delay_ms = BOT_DELAY_NORMAL;

  /* Deterministic test mode (fixed deck, short timeouts) is enabled via the
   * DC_TEST environment variable, not a user-facing flag. */
  const char *dc_test_env = getenv("DC_TEST");
  dc_test_mode = (dc_test_env && strcmp(dc_test_env, "1") == 0);

  int opt;
  while ((opt = glopt_next(&parser, argc, argv)) != -1) {
    switch (opt) {
    case OPT_LOG_GAME_RESULTS:
      cli_args.server_log_game_results_file = parser.optarg;
      break;
    case OPT_LOG_HANDS:
      cli_args.server_log_hands_file = parser.optarg;
      break;
    case OPT_CONF:
      cli_args.server_conf = parser.optarg;
      break;
    case OPT_BIND:
      cli_args.bind_address = parser.optarg;
      break;
    case OPT_PORT: {
      unsigned long port_val;
      parse_unsigned(parser.optarg, UINT16_MAX, &port_val);
      cli_args.port = (uint16_t)port_val;
      break;
    }
    case OPT_DISCOVERY_PORT: {
      unsigned long dp;
      parse_unsigned(parser.optarg, UINT16_MAX, &dp);
      cli_args.discovery_port = (uint16_t)dp;
      break;
    }
    case OPT_VERSION:
      print_version();
      exit(EXIT_SUCCESS);
      break;
    case OPT_VERBOSE:
      verbose = true;
      break;
    case OPT_DEBUG:
      verbose = true;
      dc_debug = true;
      break;
    case OPT_DISABLE_TIMEOUT:
      cli_args.disable_timeout = true;
      break;
    case OPT_AUTODEAL:
      cli_args.autodeal = true;
      cli_args.disable_timeout = true;
      break;
    case OPT_BOTS: {
      unsigned long n;
      parse_unsigned(parser.optarg, MAX_CLIENTS, &n);
      cli_args.bots = (uint8_t)n;
      cli_args.bots_given = true;
      break;
    }
    case OPT_BOT_DELAY: {
      unsigned long ms;
      parse_unsigned(parser.optarg, UINT16_MAX, &ms);
      cli_args.bot_delay_ms = (int32_t)ms;
      break;
    }
    case OPT_LIST_GAMES:
      list_games(stdout);
      exit(EXIT_SUCCESS);
      break;
    case OPT_GAME_TYPE:
      cli_args.only_game = parse_game(parser.optarg);
      break;
    case OPT_DEUCES_WILD:
      cli_args.deuces_rule = parse_deuces_rule(parser.optarg);
      break;
    case OPT_DISABLE_PUBLISH:
      cli_args.disable_publish = true;
      break;
    case OPT_DISABLE_LAN_DISCOVERY:
      cli_args.disable_lan_discovery = true;
      break;
    case OPT_LOG_FILE:
      dc_log_set_file(parser.optarg);
      break;
    case '?':
    default:
      print_version();
      fputs("Usage: " DEALERSCHOICE_NAME "-server [options]\n"
            "  --bind-address [IP]        Address to bind to (default: all interfaces)\n"
            "  --port [port]\n"
            "  --discovery-port [port]    LAN discovery UDP port (overrides server.conf)\n"
            "  --disable-lan-discovery    Do not answer LAN discovery probes\n"
            "  --bots [n]                 Start with this many bots at the table\n"
            "  --game-type [n]            Allow only this type of game (see --list-games)\n"
            "  --list-games               List every type of game with its number\n"
            "  --deuces-wild [rule]       dealer: the dealer chooses (default)\n"
            "                             off: never wild\n"
            "                             on: wild in every game that supports it\n"
            "  --conf [path]              Alternate server config file\n"
            "  --log-game-results [path]\n"
            "  --verbose                  More messages, including the reasons for what bots do\n"
            "  --debug                    Verbose plus per-opcode trace (DC_LOG_DEBUG)\n"
            "  --log-file [path]          Write timestamped diagnostics to a file\n"
            "  --version\n"
            "\n"
            "Testing options:\n"
            "  --log-hands [path]\n"
            "  --disable-timeout          Do not disconnect players who exceed the action "
            "timeout\n"
            "  --autodeal                 Auto-deal hands (implies --disable-timeout)\n"
            "  --bot-delay [ms]           How long bots wait before they act or pick a game\n",
            stderr);
      exit(EXIT_FAILURE);
    }
  }

  if (cli_args.only_game != 0 && cli_args.deuces_rule == DEUCES_ON) {
    const GameChoice_t *choice = find_game_choice_by_type(cli_args.only_game);
    if (!choice->deuces_wild_compatible) {
      fprintf(stderr, "--deuces-wild on: %s has no wild cards\n", choice->str);
      exit(EXIT_FAILURE);
    }
  }

  /* --disable-publish forces publishing off. It is kept out of the usage text
   * because publishing now needs an operator to name a registry in
   * server.conf, so a stock build never publishes and the flag has nothing to turn
   * off. It stays implemented for the case where a registry IS configured: the
   * test harnesses and scripts pass it so a test server never announces. A
   * DC_DISABLE_PUBLISH env equivalent used to exist and was removed. */

  /* Tests/CI can suppress LAN discovery via the environment: a test server must
   * not answer discovery probes on the tester's real network. Equivalent to
   * --disable-lan-discovery; the meson test env sets it for every test. */
  if (getenv("DC_DISABLE_LAN_DISCOVERY") != NULL)
    cli_args.disable_lan_discovery = true;

  return cli_args;
}

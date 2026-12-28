/* A comma in a nick or password belongs to the value. canfigger splits a line
 * at the delimiter it is given, so reading these with ',' cut "a,b" to "a" and
 * ",b" to nothing, while bet_amounts in the same server.conf needs the split. */

#include "00_test.h"

static void write_file(const char *path, const char *text) {
  FILE *fp = fopen(path, "w");
  assert(fp);
  fputs(text, fp);
  fclose(fp);
}

static void test_server_password(void) {
  char conf[] = "dc_test_commas_server.conf";
  write_file(conf, "bet_amounts = list, 10, 20\n"
                   "password = ,se, cret\n");

  Path_t path = {0};
  CliArgs_t cli_args = {0};
  cli_args.server_conf = conf;
  ServerConfig_t config = get_server_config(&path, &cli_args);
  remove(conf);

  assert(strcmp(config.password, ",se, cret") == 0);
  assert(config.bet_amount_count == 2);
  assert(config.bet_amounts[0] == 10 && config.bet_amounts[1] == 20);
}

/* Clients refuse a server that offers no bet amounts. */
static void test_empty_bet_amounts(void) {
  char conf[] = "dc_test_empty_bets_server.conf";
  write_file(conf, "bet_amounts = list\n");

  Path_t path = {0};
  CliArgs_t cli_args = {0};
  cli_args.server_conf = conf;
  ServerConfig_t config = get_server_config(&path, &cli_args);
  remove(conf);

  assert(config.bet_amount_count > 0);
}

#ifndef _WIN32
/* POSIX only: on Windows the config dir is the user's real profile. */
static void test_player_config_roundtrip(void) {
  const char *root = getenv("MESON_BUILD_TEST_ROOT");
  char dir[PATH_MAX];
  snprintf(dir, sizeof(dir), "%s/config_commas_home", root ? root : "/tmp");
  assert(setenv("XDG_CONFIG_HOME", dir, 1) == 0);

  PlayerConfig_t config = get_player_config();
  assert(config.loaded);
  snprintf(config.nick, sizeof(config.nick), "Bob, Jr");
  snprintf(config.password, sizeof(config.password), ",secret");
  save_player_config(&config);

  config = get_player_config();
  assert(strcmp(config.nick, "Bob, Jr") == 0);
  assert(strcmp(config.password, ",secret") == 0);
}
#endif

_MAIN_HEAD_

#ifndef _WIN32
unsetenv("DC_PASSWORD"); /* it overrides server.conf */
test_player_config_roundtrip();
#endif
test_server_password();
  test_empty_bet_amounts();

_MAIN_TAIL_

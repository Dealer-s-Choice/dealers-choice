/* A comma in a nick, password or registry belongs to the value. canfigger splits a line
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

static void test_server_registries(void) {
  char conf[] = "dc_test_registries_server.conf";
  write_file(conf, "registry = a.example\n"
                   "registry =\n"
                   "registry = b.example, 22071\n"
                   "lan_discovery_port = 22799\n");

  Path_t path = {0};
  CliArgs_t cli_args = {0};
  cli_args.server_conf = conf;
  ServerConfig_t config = get_server_config(&path, &cli_args);
  assert(config.registry_count == 2);
  assert(strcmp(config.registry_host[0], "a.example") == 0);
  assert(strcmp(config.registry_host[1], "b.example") == 0 && config.registry_port[1] == 22071);
  assert(config.lan_discovery_port == 22799);

  cli_args.discovery_port = 22800;
  assert(get_server_config(&path, &cli_args).lan_discovery_port == 22800);
  remove(conf);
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
static char player_conf[PATH_MAX + 32];

static void test_player_config_roundtrip(void) {
  const char *root = getenv("MESON_BUILD_TEST_ROOT");
  char dir[PATH_MAX];
  snprintf(dir, sizeof(dir), "%s/config_commas_home", root ? root : "/tmp");
  assert(setenv("XDG_CONFIG_HOME", dir, 1) == 0);
  snprintf(player_conf, sizeof(player_conf), "%s/dealers-choice/player.conf", dir);
  remove(player_conf); /* a failed run can leave a broken one */

  PlayerConfig_t config = get_player_config();
  assert(config.loaded);
  snprintf(config.nick, sizeof(config.nick), "Bob, Jr");
  snprintf(config.password, sizeof(config.password), ",secret");
  snprintf(config.registry, sizeof(config.registry), "a.example, 22071");
  config.lan_discovery_port = 22799;
  config.discovery_port_override = 22800;
  save_player_config(&config);

  config = get_player_config();
  assert(strcmp(config.nick, "Bob, Jr") == 0);
  assert(strcmp(config.password, ",secret") == 0);
  assert(strcmp(config.registry, "a.example, 22071") == 0);
  assert(config.lan_discovery_port == 22799); /* the command line's port is not saved */
}

/* Adding missing keys must not glue them onto a last line without a newline. */
static void test_player_config_no_final_newline(void) {
  write_file(player_conf, "nick = Bob\nlan_discovery_port = 22799");

  for (int i = 0; i < 2; i++) { /* the first load adds the keys, the second reads them */
    PlayerConfig_t config = get_player_config();
    assert(strcmp(config.nick, "Bob") == 0);
    assert(config.lan_discovery_port == 22799);
    assert(strcmp(config.hotkey_mute, "m") == 0);
  }
}
#endif

_MAIN_HEAD_

#ifndef _WIN32
unsetenv("DC_PASSWORD"); /* it overrides server.conf */
test_player_config_roundtrip();
test_player_config_no_final_newline();
#endif
test_server_password();
test_server_registries();
  test_empty_bet_amounts();

_MAIN_TAIL_

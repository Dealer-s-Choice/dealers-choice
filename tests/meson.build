no_lto = ['b_lto=false']


# Tests of the headless core. They link only dc_core_dep, so they also build
# with -Dgui=false. DC_TEST_NO_GUI keeps 00_test.h from including the client
# header, which needs SDL.
unit_tests = [
  'serialization',
  'registry',
  'get_next_player',
  'debug_print_cards',
  'no_peek',
  'rate_limit',
  'reconnect_store',
  'config_commas',
  'bot_discards',
]

gui_unit_tests = [
  'layout_cards',
  'ping_probe_cooldown',
  'action_trigger',
]

base_env = {
  'DEALERSCHOICE_DATADIR': meson.project_source_root() / 'data',
  'MESON_BUILD_ROOT': meson.project_build_root(),
  'MESON_BUILD_TEST_ROOT': meson.current_build_dir(),
  # Registry opt-out is CLI-only (--disable-publish, passed by game_logic.py);
  # the old DC_DISABLE_PUBLISH env was removed. LAN discovery still uses an env:
  # a test-launched server must not answer LAN discovery probes on the tester's
  # real network. (test_lan_discovery drives the discovery functions directly,
  # not via a spawned server reading this env, so it is unaffected.)
  'DC_DISABLE_LAN_DISCOVERY': '1',
}

foreach name : unit_tests
  exe = executable(
    'test_' + name,
    [name + '.c', '00_test.c'],
    dependencies: dc_core_dep,
    c_args: ['-DDC_TEST_NO_GUI'],
    override_options: no_lto,
  )
  test('test_' + name, exe, env: environment(base_env))
endforeach

# Standalone (own main, no 00_test.c): LAN discovery round trip. Uses loopback,
# so it is deterministic and does not need a port from base_port.
lan_discovery_exe = executable(
  'test_lan_discovery',
  'lan_discovery_test.c',
  dependencies: dc_core_dep,
  override_options: no_lto,
)
test('test_lan_discovery', lan_discovery_exe, env: environment(base_env))

test(
  'test_exe_path',
  executable(
    'test_exe_path',
    'exe_path.c',
    dependencies: dc_core_dep,
    override_options: no_lto,
  ),
)

# All tests that bind a TCP socket get a unique port derived from base_port so
# they can run in parallel without colliding.  Add new entries to game_logic
# below and they will receive the next port automatically.
base_port = 22778

sodium_compat_exe = executable(
  'test_sodium_compat',
  ['sodium_compat.c', '00_test.c'],
  dependencies: dc_core_dep,
  c_args: [
    '-DDC_TEST_NO_GUI',
    '-DDC_TEST_DEFAULT_PORT=' + base_port.to_string(),
  ],
  override_options: no_lto,
)
sodium_compat_env = environment(base_env)
sodium_compat_env.set('DC_PORT', base_port.to_string())
test('test_sodium_compat', sodium_compat_exe, env: sodium_compat_env)

# The server with two bots and no test client: both must join and be dealt a
# hand. The bots run in the server program itself.
server_bot_env = environment(base_env)
server_bot_env.set('DC_PORT', (base_port + 1).to_string())
test(
  'test_server_bot',
  files('server_bot.py'),
  env: server_bot_env,
  timeout: 180,
  depends: [server_target],
)

# A player who leaves between the dealer's choice of game and the deal.
port = base_port + 2
foreach who : ['dealer', 'other']
  env = environment(base_env)
  env.set('DC_PORT', port.to_string())
  test(
    'test_disconnect_at_deal_' + who,
    files('disconnect_at_deal.py'),
    args: [who],
    env: env,
    timeout: 180,
    depends: [server_target],
  )
  port += 1
endforeach

pokeval_fuzz_exe = executable(
  'test_pokeval_fuzz',
  'pokeval_fuzz.c',
  dependencies: dc_core_dep,
  override_options: no_lto,
)

# Run the fuzzer and cross-check pokeval's verdicts against the
# Python analyzer.  250 hands runs in <1s sanitized locally; budget
# 180s to cover s390x-under-QEMU (OpenSUSE Tumbleweed CI) and the
# OpenBSD VM runner, both of which are ~50x slower than native.
# Override hand count with the DC_FUZZ_N env var, seed with
# DC_FUZZ_SEED.
pokeval_fuzz_check = files('pokeval_fuzz_check.py')
test(
  'test_pokeval_fuzz',
  pokeval_fuzz_check,
  env: environment(
    base_env + {
      'MESON_SOURCE_ROOT': meson.project_source_root(),
    },
  ),
  timeout: 180,
  depends: [pokeval_fuzz_exe],
)

# Fuzz harnesses for the three internet-facing wire parsers (#77): the game
# protocol framing + protobuf (net.c), the registry announce/list parse
# (net/registry.c), and LAN discovery (net/lan_discovery.c). Each feeds a seeded
# PRNG's random + mutated bytes at the parser and asserts no crash / OOB / UB.
# The whole point is to RUN them under the ASan/UBSan build, where any violation
# aborts. Standalone (own main, no 00_test.c). The net/lan harnesses bind
# ephemeral UDP/TCP loopback sockets (port 0), so they need no base_port slot.
#
# Count is deliberately modest by default (override with DC_FUZZ_N / seed with
# DC_FUZZ_SEED) so the suite stays fast under QEMU-emulated and BSD-VM CI, which
# run ~50x slower than native; a deeper offline run is `DC_FUZZ_N=2000000
# meson test ...`.
fuzz_parsers = [
  'net_fuzz',
  'registry_fuzz',
  'lan_fuzz',
]

foreach name : fuzz_parsers
  exe = executable(
    'test_' + name,
    name + '.c',
    dependencies: dc_core_dep,
    override_options: no_lto,
  )
  fuzz_env = base_env
  # net_fuzz drives a real loopback socket, so on slow CI runners (Windows, the
  # QEMU BSD VMs) the full iteration count can blow the test timeout. Cap its
  # wall-clock time instead: fast hosts still finish the whole count well under
  # the cap; slow ones stop early having fuzzed as many frames as fit. The
  # in-memory fuzzers (registry/lan) are fast everywhere and need no cap.
  if name == 'net_fuzz'
    fuzz_env += {'DC_FUZZ_MS': '60000'}
  endif
  test(
    'test_' + name,
    exe,
    env: environment(fuzz_env),
    timeout: 180,
  )
endforeach

add_test_setup(
  'Three_pass',
  env: environment(
    base_env + {
      'DC_NPASSES': '3',
      # Suppress third-party libdbus/systemd lock-order inversions under TSan
      # (no-op for non-TSan binaries). See #282 and tsan_suppressions.txt.
      'TSAN_OPTIONS': 'suppressions=' + meson.current_source_dir() / 'tsan_suppressions.txt',
    },
  ),
)

# Scripted clients playing against a real server. No SDL, so they also run with
# -Dgui=false.
game_logic_script = files('game_logic.py')

game_logic = [
  'fold',
  'check',
  '5_card_showdown',
  '5_card_draw',
  '5_card_triple_draw',
  '5_card_stud',
  'kick_ban',
  'kick_not_admin',
  'disconnects',
  'reclaim_seat',
  'no_peek_opener',
  'betting_round',
  'texas_holdem',
  'raises',
  'bots',
]

foreach name : game_logic
  exe = executable(
    'test_' + name,
    [name + '.c', '00_test.c'],
    dependencies: dc_core_dep,
    c_args: [
      '-DDC_TEST_NO_GUI',
      '-DDC_TEST_DEFAULT_PORT=' + port.to_string(),
    ],
    override_options: no_lto,
  )

  env = environment(base_env)
  env.set('DC_PORT', port.to_string())

  test(
    'test_' + name,
    game_logic_script,
    # Test mode makes every client an admin.
    args: ['test_' + name] + (name == 'kick_not_admin' ? ['normal'] : []),
    env: env,
    timeout: 90,
    depends: [server_target, exe],
  )

  port += 1
endforeach

# Everything below uses SDL or the GUI library.
if not build_gui
  subdir_done()
endif

foreach name : gui_unit_tests
  exe = executable(
    'test_' + name,
    [name + '.c', '00_test.c'],
    dependencies: game_dep,
    override_options: no_lto,
  )
  test('test_' + name, exe, env: environment(base_env))
endforeach

# Manual verification harness (NOT a registered test: runs ~12s by design,
# longer than the ping-probe cooldown). Gated behind -Dtools so default/CI builds
# skip it — the fast, time-injected test_ping_probe_cooldown is the CI guard.
# With -Dtools: `meson compile` then run the binary directly.
if get_option('tools')
  ping_probe_flood_exe = executable(
    'test_ping_probe_flood',
    'ping_probe_flood.c',
    dependencies: game_dep,
    install: false,
    override_options: no_lto,
  )
endif

# The client's own connect loop, against a real server.
client_connect_exe = executable(
  'test_client_connect',
  ['client_connect.c', '00_test.c'],
  dependencies: game_dep,
  c_args: ['-DDC_TEST_DEFAULT_PORT=' + port.to_string()],
  override_options: no_lto,
)
client_connect_env = environment(base_env)
client_connect_env.set('DC_PORT', port.to_string())
test(
  'test_client_connect',
  game_logic_script,
  args: ['test_client_connect'],
  env: client_connect_env,
  timeout: 90,
  depends: [server_target, client_connect_exe],
)

# The client on Wayland. It takes two minutes and is seldom needed, so it is a
# benchmark: a plain `meson test` leaves it out, and `--benchmark` runs it. The
# script exits with 77 (skipped) if weston is not installed.
if host_machine.system() == 'linux'
  benchmark(
    'wayland',
    files('../scripts/wayland-test.sh'),
    args: [meson.project_build_root()],
    env: {
      'OUT_DIR': meson.current_build_dir() / 'wayland-test',
    },
    timeout: 300,
    depends: [exe_target, server_target],
  )
endif

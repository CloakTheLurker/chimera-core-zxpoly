# The machine: the board, its modules, and the CPU wrapper. The vendored Z80 in
# cpu/ is linked in through z80_lib (cpu/meson.build).

zxpoly_core = static_library('zxpoly-core',
  files(
    'cpu.cpp',
    'board.cpp',
    'debug.cpp',
    'device_layer.cpp',
    'sound.cpp',
    'trdos.cpp',
    'video.cpp',
    'zxp.cpp',
    'rom/zxpolytest_rom.cpp',
  ),
  include_directories: include_directories('.'),
  pic: true,
)

zxpoly_core_dep = declare_dependency(
  link_with: zxpoly_core,
  include_directories: include_directories('.'),
)

core_tests = executable('zxpoly-core-tests',
  files('tests/test_board.cpp'),
  link_with: [zxpoly_core, z80_lib],
  include_directories: include_directories('.', '../cpu'),
)

test('core-board', core_tests, timeout: 60)

# The differential run needs javac and the reference sources, so it is a script
# rather than a meson test: tools/run-cpu-differential.sh generates the cases
# and runs this.
cpu_differential = executable('zxpoly-cpu-differential',
  files('tests/test_cpu_differential.cpp'),
  link_with: [zxpoly_core, z80_lib],
  include_directories: include_directories('.', '../cpu'),
)

project('chimera-core-zxpoly', 'c', 'cpp',
  version: '0.0.0',
  meson_version: '>= 0.63',
  default_options: ['buildtype=release', 'cpp_std=c++17', 'c_std=c11', 'warning_level=1'])

# The Z80 and its test suites, vendored from the QuickerSpeccyP fork of
# UnrealSpeccyP. See cpu/README.md.
subdir('cpu')

# The machine: board, modules, video, sound, input, snapshots.
subdir('core')

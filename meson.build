project(
  'tft-linux',
  'cpp',
  version: '1.0.0',
  default_options: [
    'cpp_std=c++20',
    'warning_level=2',
    'optimization=2',
  ],
)

sdl2_dep       = dependency('sdl2')
avcodec_dep    = dependency('libavcodec')
avutil_dep     = dependency('libavutil')
swresample_dep = dependency('libswresample')
swscale_dep    = dependency('libswscale')
cairo_dep      = dependency('cairo')
pangocairo_dep = dependency('pangocairo')
threads_dep    = dependency('threads')

core_sources = files(
  'src/cli.cpp',
  'src/protocol.cpp',
  'src/adb.cpp',
  'src/server.cpp',
  'src/video_decoder.cpp',
  'src/audio_player.cpp',
  'src/profile.cpp',
  'src/gesture_runner.cpp',
  'src/tft_input.cpp',
  'src/hud_overlay.cpp',
  'src/demo_scene.cpp',
  'src/app.cpp',
  'src/setup.cpp',
)

all_deps = [
  sdl2_dep,
  avcodec_dep,
  avutil_dep,
  swresample_dep,
  swscale_dep,
  cairo_dep,
  pangocairo_dep,
  threads_dep,
]

tft_lib = static_library(
  'tft_core',
  core_sources,
  dependencies: all_deps,
  cpp_args: ['-Wpedantic'],
)

tft_exe = executable(
  'tft-linux',
  files('src/main.cpp'),
  link_with: tft_lib,
  dependencies: all_deps,
  cpp_args: ['-Wpedantic'],
  install: true,
)

test_exe = executable(
  'tft-linux-tests',
  files('tests/test_suite.cpp'),
  include_directories: include_directories('src'),
  link_with: tft_lib,
  dependencies: all_deps,
  cpp_args: ['-Wpedantic'],
)

test('unit_and_integration', test_exe)

install_data(
  'profiles/tft-16x9-virtual.json',
  'profiles/tft-20x9-phone.json',
  'profiles/tft-16x10-tablet.json',
  install_dir: get_option('datadir') / 'tft-linux' / 'profiles',
)
install_data(
  'packaging/tft-linux.desktop',
  install_dir: get_option('datadir') / 'applications',
)

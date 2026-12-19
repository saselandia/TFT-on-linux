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
json_dep       = dependency('nlohmann_json')

tesseract_dep  = dependency('tesseract', required: get_option('ocr'))
lept_dep       = dependency('lept', required: get_option('ocr'))
have_ocr       = tesseract_dep.found() and lept_dep.found()
ocr_args       = have_ocr ? ['-DTFT_HAVE_TESSERACT=1'] : []
# Install-time data dir (e.g. /usr/share, or /app/share inside the Flatpak)
datadir_args   = ['-DTFT_DATADIR="' + (get_option('prefix') / get_option('datadir')) + '"']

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
  'src/meta/set_data.cpp',
  'src/meta/comps.cpp',
  'src/meta/comps_update.cpp',
  'src/meta/data_cmd.cpp',
  'src/vision/fuzzy.cpp',
  'src/vision/game_phase.cpp',
  'src/vision/gray_image.cpp',
  'src/vision/ocr.cpp',
  'src/vision/shop_reader.cpp',
  'src/vision/vision_cmd.cpp',
  'src/overlay/meta_overlay.cpp',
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
  json_dep,
]
if have_ocr
  all_deps += [tesseract_dep, lept_dep]
endif

tft_lib = static_library(
  'tft_core',
  core_sources,
  include_directories: include_directories('src'),
  dependencies: all_deps,
  cpp_args: ['-Wpedantic'] + ocr_args + datadir_args,
)

tft_exe = executable(
  'tft-linux',
  files('src/main.cpp'),
  include_directories: include_directories('src'),
  link_with: tft_lib,
  dependencies: all_deps,
  cpp_args: ['-Wpedantic'] + ocr_args + datadir_args,
  install: true,
)

test_exe = executable(
  'tft-linux-tests',
  files('tests/test_suite.cpp'),
  include_directories: include_directories('src'),
  link_with: tft_lib,
  dependencies: all_deps,
  cpp_args: ['-Wpedantic'] + ocr_args + datadir_args,
)

test('unit_and_integration', test_exe)

install_data(
  'profiles/tft-16x9-virtual.json',
  'profiles/tft-20x9-phone.json',
  'profiles/tft-16x10-tablet.json',
  'profiles/tft-mobile-compact.json',
  install_dir: get_option('datadir') / 'tft-linux' / 'profiles',
)
install_subdir(
  'data/comps',
  install_dir: get_option('datadir') / 'tft-linux',
)
install_data(
  'packaging/tft-linux.desktop',
  install_dir: get_option('datadir') / 'applications',
)

summary({'Shop OCR (Tesseract)': have_ocr}, section: 'Overlay')

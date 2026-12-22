project(
  'gnss-viewer',
  ['c', 'cpp'],
  version: '0.1.0',
  default_options: [
    'cpp_std=c++20',
    'warning_level=3',
    'optimization=2',
  ],
)

threads_dep = dependency('threads')
hdf5_dep = dependency('hdf5', language: 'c', method: 'pkg-config', required: false)

core_cpp_args = []
core_deps = [threads_dep]
if hdf5_dep.found()
  core_cpp_args += '-DGNSS_HAS_HDF5'
  core_deps += hdf5_dep
endif

core_sources = files(
  'src/core/file_reader.cpp',
  'src/formats/rinex/obs_metadata.cpp',
  'src/formats/rinex/rinex_header.cpp',
  'src/formats/rinex/rinex_obs.cpp',
  'src/formats/rinex/rinex_nav.cpp',
  'src/formats/ems/ems_index.cpp',
  'src/formats/tabular/tabular_index.cpp',
  'src/formats/hdf5/hdf5_reader.cpp',
  'src/formats/diff/tabular_diff.cpp',
)

core_inc = include_directories('src')

gnss_core_lib = static_library(
  'gnss_core',
  core_sources,
  cpp_args: core_cpp_args,
  include_directories: core_inc,
  dependencies: core_deps,
)

gnss_core_dep = declare_dependency(
  link_with: gnss_core_lib,
  include_directories: core_inc,
  dependencies: core_deps,
)

test_rinex_obs = executable(
  'test_rinex_obs',
  'tests/test_rinex_obs.cpp',
  dependencies: [gnss_core_dep],
)

test_ems = executable(
  'test_ems',
  'tests/test_ems.cpp',
  dependencies: [gnss_core_dep],
)

test_tabular_diff = executable(
  'test_tabular_diff',
  'tests/test_tabular_diff.cpp',
  dependencies: [gnss_core_dep],
)

test_rinex_nav = executable(
  'test_rinex_nav',
  'tests/test_rinex_nav.cpp',
  dependencies: [gnss_core_dep],
)

test('rinex_obs_engine', test_rinex_obs)
test('ems_engine', test_ems)
test('tabular_diff_engine', test_tabular_diff)
test('rinex_nav_engine', test_rinex_nav)

# Optional Linux GNOME UI (GTK4 + Libadwaita)
gtk4_dep = dependency('gtk4', version: '>= 4.6', required: get_option('ui'))
adw_dep = dependency('libadwaita-1', version: '>= 1.1', required: get_option('ui'))

if gtk4_dep.found() and adw_dep.found()
  ui_sources = files(
    'src/ui/main.cpp',
    'src/ui/epoch_model.cpp',
    'src/ui/window.cpp',
  )

  ui_cpp_args = [
    '-DGNSS_ICON_DIR="' + meson.current_source_dir() / 'data/icons' + '"',
  ]

  executable(
    'gnss-viewer',
    ui_sources,
    cpp_args: ui_cpp_args,
    dependencies: [gnss_core_dep, gtk4_dep, adw_dep],
    install: true,
  )

  install_data(
    'data/icons/hicolor/scalable/apps/org.gnss.Viewer.svg',
    install_dir: get_option('datadir') / 'icons/hicolor/scalable/apps',
  )

  install_data(
    'data/org.gnss.Viewer.desktop',
    install_dir: get_option('datadir') / 'applications',
  )
endif

project(
    'cz-levels-pro',
    'c', 'cpp',
    version : '0.1.0',
    meson_version: '>= 0.60.0',
    default_options: [
        'warning_level=2',
        'cpp_std=c++20',
        'buildtype=debugoptimized',
    ]
)

# Installed, or built with it in the Cuarzo tree (subprojects/cz-levels-pro)
cz_core_dep     = dependency('cz-core', fallback : ['cz-core', 'cz_core_dep'])
cz_skia_dep     = dependency('cz-skia', fallback : ['cz-skia', 'cz_skia_dep'], include_type: 'system')
cz_ream_dep     = dependency('cz-ream', fallback : ['cz-ream', 'cz_ream_dep'])
cz_kay_dep      = dependency('cz-kay', fallback : ['cz-kay', 'cz_kay_dep'])
cz_marco_dep    = dependency('cz-marco', fallback : ['cz-marco', 'cz_marco_dep'])
cz_heaven_dep   = dependency('cz-heaven-client', fallback : ['cz-heaven', 'cz_heaven_client_dep'])
pipewire_dep    = dependency('libpipewire-0.3', include_type: 'system')
systemd_dep     = dependency(['libsystemd', 'libelogind', 'basu'])
threads_dep     = dependency('threads')
wayland_dep     = dependency('wayland-client')

# Touchpad pinches (pointer-gestures), which Marco doesn't deliver
wl_protocols_dir = dependency('wayland-protocols').get_variable('pkgdatadir')
wl_scanner = find_program(dependency('wayland-scanner', native : true).get_variable('wayland_scanner'))
gestures_xml = wl_protocols_dir / 'unstable/pointer-gestures/pointer-gestures-unstable-v1.xml'
gestures_h = custom_target('pointer-gestures-h', input : gestures_xml,
    output : 'pointer-gestures-unstable-v1-client-protocol.h', command : [wl_scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
gestures_c = custom_target('pointer-gestures-c', input : gestures_xml,
    output : 'pointer-gestures-unstable-v1-protocol.c', command : [wl_scanner, 'private-code', '@INPUT@', '@OUTPUT@'])

# Exports the main window (xdg-foreign) so the portal's file chooser opens as its child
foreign_xml = wl_protocols_dir / 'unstable/xdg-foreign/xdg-foreign-unstable-v2.xml'
foreign_h = custom_target('xdg-foreign-h', input : foreign_xml,
    output : 'xdg-foreign-unstable-v2-client-protocol.h', command : [wl_scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
foreign_c = custom_target('xdg-foreign-c', input : foreign_xml,
    output : 'xdg-foreign-unstable-v2-protocol.c', command : [wl_scanner, 'private-code', '@INPUT@', '@OUTPUT@'])

inc = include_directories('src')
clap_inc = include_directories('third_party/clap/include', is_system : true) # CLAP's headers (MIT)
audiobox_inc = include_directories('third_party/audiobox/include') # AudioBox's kay-ui CLAP extension (LGPL 2.1, a header)
dl_dep = meson.get_compiler('cpp').find_library('dl', required : false)

# Cursors drawn by the app (the Loop pointer): needs a Marco with MApp::setCursorImage(). The
# Marco built with it in the Cuarzo tree has it (and can't be probed: it isn't built yet)
cpp = meson.get_compiler('cpp')
ui_args = ['-DAPP_VERSION="' + meson.project_version() + '"']

if cz_marco_dep.type_name() == 'internal'
    ui_args += '-DLV_CURSOR_IMAGE'
elif cpp.compiles('''
    #include <CZ/Marco/MApp.h>
    auto probe = &CZ::MApp::setCursorImage;
    int main() { return 0; }''', dependencies : [cz_marco_dep, cz_kay_dep, cz_core_dep, cz_skia_dep, cz_ream_dep], name : 'MApp::setCursorImage()')
    ui_args += '-DLV_CURSOR_IMAGE'
endif

# Everything but the user interface: audio files, the engine and the project model
core_sources = files(
    'src/Core/Json.cpp',
    'src/Audio/AudioFile.cpp',
    'src/Audio/Source.cpp',
    'src/Audio/Flex.cpp',
    'src/Audio/Automation.cpp',
    'src/Audio/Engine.cpp',
    'src/Audio/Instrument.cpp',
    'src/Audio/Synth.cpp',
    'src/Audio/Drums.cpp',
    'src/Audio/Bounce.cpp',
    'src/Audio/MidiFile.cpp',
    'src/Audio/MidiInput.cpp',
    'src/Model/Automation.cpp',
    'src/Model/Project.cpp',
    'src/Model/Regions.cpp',
    'src/Model/Groups.cpp',
    'src/Model/Stacks.cpp',
    'src/Model/Takes.cpp',
    'src/Model/Flex.cpp',
    'src/Model/SmartTempo.cpp',
    'src/Model/Drummer.cpp',
    'src/Model/DrummerTracks.cpp',
    'src/Model/Presets.cpp',
    'src/Model/TimeMap.cpp',
    'src/Model/Global.cpp',
    'src/Model/FlexCache.cpp',
    'src/Model/Settings.cpp',
    'src/Plugins/ClapHost.cpp',
)

core_lib = static_library(
    'levels-core',
    core_sources,
    include_directories : [inc, clap_inc, audiobox_inc],
    dependencies : [cz_core_dep, cz_skia_dep, pipewire_dep, threads_dep, dl_dep])

core_dep = declare_dependency(
    link_with : core_lib,
    include_directories : [inc, clap_inc, audiobox_inc],
    dependencies : [cz_core_dep, cz_skia_dep, pipewire_dep, threads_dep])

executable(
    'cz-levels-pro',
    sources : run_command('find', './src/UI', './src/main.cpp', '-type', 'f', '-name', '*.cpp', check : true).stdout().strip().split('\n') + [gestures_h, gestures_c, foreign_h, foreign_c],
    include_directories : inc,
    cpp_args : ui_args,
    dependencies : [
        core_dep,
        cz_ream_dep,
        cz_kay_dep,
        cz_marco_dep,
        cz_heaven_dep,
        systemd_dep,
        wayland_dep,
    ],
    install : true)

test('core', executable(
    'levels-tests',
    sources : ['tests/core.cpp'],
    dependencies : [core_dep]))

install_data('data/org.cuarzo.LevelsPro.desktop', install_dir : get_option('datadir') / 'applications')
install_data('data/org.cuarzo.LevelsPro.xml', install_dir : get_option('datadir') / 'mime/packages') # The .levels file type
install_data('design/logo/levels-pro.svg', rename : 'org.cuarzo.LevelsPro.svg', install_dir : get_option('datadir') / 'icons/hicolor/scalable/apps') # The app's logo

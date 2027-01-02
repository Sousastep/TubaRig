cmake_minimum_required (VERSION 3.31)

set (tubarig_version "0.1.0")
project (TubaRig VERSION ${tubarig_version} LANGUAGES C CXX)
if (APPLE)
    enable_language (OBJC OBJCXX)
endif()

set (CMAKE_CXX_SCAN_FOR_MODULES OFF)

option (TUBARIG_BUILD_APP "Build the TubaRig GUI app (off in the rtsan preset)" ON)
option (TUBARIG_BUILD_PLAYER "Build the headless player, tubarig-player (Linux with ALSA only)" OFF)
option (TUBARIG_RTSAN "Build engine, CLI and tests with -fsanitize=realtime (needs clang >= 20)" OFF)
option (TUBARIG_ENABLE_LINK "Build Ableton Link support" ON)

# ==== YUP patches: applied idempotently at configure time (PLAN.md §1.1).
# Already applied -> skip; applies cleanly -> apply; otherwise fail loudly.
set (yup_dir "${CMAKE_CURRENT_LIST_DIR}/third_party/yup")
if (NOT EXISTS "${yup_dir}/CMakeLists.txt")
    message (FATAL_ERROR "No YUP at ${yup_dir}. Run: git submodule update --init")
endif()

find_package (Git REQUIRED)
file (GLOB yup_patches "${CMAKE_CURRENT_LIST_DIR}/patches/yup/*.patch")
list (SORT yup_patches)
foreach (patch IN LISTS yup_patches)
    cmake_path (GET patch FILENAME patch_name)
    execute_process (COMMAND "${GIT_EXECUTABLE}" apply --reverse --check "${patch}"
        WORKING_DIRECTORY "${yup_dir}" RESULT_VARIABLE already_applied OUTPUT_QUIET ERROR_QUIET)
    if (already_applied EQUAL 0)
        message (STATUS "YUP patch ${patch_name}: already applied")
        continue()
    endif()
    execute_process (COMMAND "${GIT_EXECUTABLE}" apply --check "${patch}"
        WORKING_DIRECTORY "${yup_dir}" RESULT_VARIABLE can_apply OUTPUT_QUIET ERROR_VARIABLE check_error)
    if (NOT can_apply EQUAL 0)
        message (FATAL_ERROR "YUP patch ${patch_name} neither applies nor is already applied:\n${check_error}")
    endif()
    execute_process (COMMAND "${GIT_EXECUTABLE}" apply "${patch}"
        WORKING_DIRECTORY "${yup_dir}" RESULT_VARIABLE apply_result)
    if (NOT apply_result EQUAL 0)
        message (FATAL_ERROR "YUP patch ${patch_name} failed to apply")
    endif()
    message (STATUS "YUP patch ${patch_name}: applied")
endforeach()

# ==== YUP
set (YUP_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set (YUP_BUILD_PLUGINS OFF CACHE BOOL "" FORCE)
set (YUP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set (YUP_ENABLE_SDL_JOYSTICK ON CACHE BOOL "" FORCE)   # SDL gamepad API (app/io/GamepadInput)
set (YUP_ENABLE_SDL_HIDAPI ON CACHE BOOL "" FORCE)     # HIDAPI drivers (e.g. Xbox Elite Series 2 independent paddles)
if (TUBARIG_BUILD_PLAYER AND NOT TUBARIG_BUILD_APP)
    set (SDL_UNIX_CONSOLE_BUILD ON CACHE BOOL "" FORCE)  # SDL for the gamepad only: no X11 or Wayland
endif()
add_subdirectory ("${yup_dir}" yup)

# ==== GoogleTest
include (FetchContent)
set (gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set (INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_Declare (googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.17.0
    GIT_SHALLOW ON)
FetchContent_MakeAvailable (googletest)

# ==== Ableton Link (PLAN_TEMPO 8f; GPLv2+, like TubaRig). Header-only: fetched with its
# bundled Asio submodule only, never add_subdirectory'd (its top-level CMakeLists sets
# CMAKE_CXX_STANDARD 17 and builds examples); ConfigureAbletonLink() makes Ableton::Link.
if (TUBARIG_ENABLE_LINK)
    FetchContent_Declare (link
        GIT_REPOSITORY https://github.com/Ableton/link.git
        GIT_TAG Link-4.1.1
        GIT_SHALLOW ON
        GIT_SUBMODULES "modules/asio-standalone"
        SOURCE_SUBDIR "no-cmake-build")
    FetchContent_MakeAvailable (link)
    include ("${link_SOURCE_DIR}/cmake_include/ConfigureAbletonLink.cmake")
    ConfigureAbletonLink ("${link_SOURCE_DIR}")
endif()

# ==== Strict warnings on our own files only; YUP and externals are system headers.
if (MSVC)
    set (strict_warnings "/W4;/external:anglebrackets;/external:W0")
else()
    set (strict_warnings "-Wall;-Wextra;-Wpedantic;-Wshadow;-Wconversion;-Wsign-conversion;-Wfloat-conversion;-Wdouble-promotion")
    if (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        list (PREPEND strict_warnings "--system-header-prefix=yup_;--system-header-prefix=SDL3/;--system-header-prefix=xsimd/;--system-header-prefix=gtest/;--system-header-prefix=gmock/;--system-header-prefix=ableton/;--system-header-prefix=asio/")
    endif()
endif()

# ==== Engine: no yup_gui. YUP modules are INTERFACE libraries compiled into each
# consumer, so the engine is a source list added to every target rather than a library.
file (GLOB_RECURSE engine_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/engine/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/engine/*.h")
set (engine_modules
    yup::yup_core
    yup::yup_audio_basics
    yup::yup_audio_formats
    yup::dr_libs
    yup::yup_image_formats  # PNG (with libpng) for the mix analysis pictures
    yup::libpng
    yup::yup_dsp
    yup::yup_data_model)

# The commit a build came from, for takes' take.json (PLAN_CAPTURE §2): read at configure time
execute_process (COMMAND "${GIT_EXECUTABLE}" rev-parse --short HEAD
    WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}" OUTPUT_VARIABLE tubarig_git_hash
    OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if (NOT tubarig_git_hash)
    set (tubarig_git_hash "unknown")
endif()

function (tubarig_add_sources target)
    target_sources (${target} PRIVATE ${engine_sources} ${ARGN})
    target_include_directories (${target} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    set_source_files_properties (${engine_sources} ${ARGN} TARGET_DIRECTORY ${target}
        PROPERTIES COMPILE_OPTIONS "${strict_warnings}")
    set_target_properties (${target} PROPERTIES FOLDER "TubaRig")
    target_compile_definitions (${target} PRIVATE TUBARIG_VERSION="${tubarig_version}" TUBARIG_GIT_HASH="${tubarig_git_hash}")
    # The agent's render pool (PLAN_CAPTURE 12e) runs <build>/Release/tubarig-render (else Debug)
    target_compile_definitions (${target} PRIVATE TUBARIG_BUILD_DIR="${CMAKE_BINARY_DIR}")
    if (APPLE)
        target_link_libraries (${target} PRIVATE "-framework IOKit")  # finding the LED bell's Teensy
    endif()
    if (TUBARIG_ENABLE_LINK)
        target_link_libraries (${target} PRIVATE Ableton::Link)
        target_compile_definitions (${target} PRIVATE TUBARIG_ENABLE_LINK=1)
    else()
        target_compile_definitions (${target} PRIVATE TUBARIG_ENABLE_LINK=0)
    endif()
    if (TUBARIG_RTSAN)
        target_compile_options (${target} PRIVATE -fsanitize=realtime -Wno-function-effects -Wno-perf-constraint-implies-noexcept)
        target_link_options (${target} PRIVATE -fsanitize=realtime)
        target_compile_definitions (${target} PRIVATE TUBARIG_RTSAN=1)
    endif()
endfunction()

# ==== What the app and the headless player share: gamepad, MIDI, OSC, AI control, the session
file (GLOB_RECURSE shared_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/shared/*.cpp" "${CMAKE_CURRENT_LIST_DIR}/shared/*.h")

# ==== Running AU and VST3 plugins (the Plugin block): the app, and tubarig-render on the Mac. Not under
# RTSan: plugins allocate as they please
file (GLOB_RECURSE hosting_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/hosting/*.cpp" "${CMAKE_CURRENT_LIST_DIR}/hosting/*.h")

# ==== Compiling YDSP (the Script block): the app, tubarig-render and the tests, RTSan's too. On the Mac
# only for now: elsewhere a Script block passes its input through
set (script_modules "")
set (script_sources "")
set (script_definitions "")
if (APPLE)
    file (GLOB_RECURSE script_sources CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_LIST_DIR}/scripting/*.cpp" "${CMAKE_CURRENT_LIST_DIR}/scripting/*.h")
    set (script_modules yup::yup_dsp_jit)
    set (script_definitions TUBARIG_RUNS_SCRIPTS=1)
endif()

# ==== App
if (TUBARIG_BUILD_APP)
    yup_standalone_app (
        TARGET_NAME TubaRig
        TARGET_VERSION ${tubarig_version}
        TARGET_IDE_GROUP "TubaRig"
        TARGET_APP_NAMESPACE "quest.sousastep"
        TARGET_ICON "${CMAKE_CURRENT_LIST_DIR}/app/resources/app-icon.png"  # 512 px of art on a 636 px canvas: macOS's margin
        MICROPHONE_USAGE "TubaRig processes your microphone in real time."
        # Ableton Link's local network prompt, added to YUP's plist template
        PLIST_ENTRIES
            NSLocalNetworkUsageDescription "TubaRig uses Ableton Link to share tempo and beat with other music apps on your network."
            NSRemovableVolumesUsageDescription "TubaRig reads and records takes in the folder you choose, which can be on an external drive."
        MODULES
            ${engine_modules}
            yup::yup_events
            yup::yup_audio_devices
            yup::yup_graphics
            yup::yup_gui
            yup::yup_gui_widgets
            yup::yup_gui_theme
            yup::yup_gui_dialogs
            yup::yup_gui_markup     # YUI biome drawings (PLAN_BIOMES §5): the app only, never engine/shared/CLI/tests
            yup::yup_audio_gui
            yup::yup_audio_processors
            yup::yup_audio_plugin_host  # the Plugin block (hosting, app/plugins)
            ${script_modules}
            yup::yup_gui_code       # the Script block's editor
        DEFINITIONS
            ${script_definitions}
            YUP_AUDIO_PLUGIN_HOST_ENABLE_VST3=1
            YUP_AUDIO_PLUGIN_HOST_ENABLE_AU=1)
    file (GLOB_RECURSE app_sources CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_LIST_DIR}/app/*.cpp" "${CMAKE_CURRENT_LIST_DIR}/app/*.h")
    if (APPLE)
        file (GLOB_RECURSE app_objc_sources CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_LIST_DIR}/app/*.mm")
        list (APPEND app_sources ${app_objc_sources})
    endif()
    tubarig_add_sources (TubaRig ${app_sources} ${shared_sources} ${hosting_sources} ${script_sources})
    if (APPLE AND app_objc_sources)
        set_source_files_properties (${app_objc_sources} TARGET_DIRECTORY TubaRig
            PROPERTIES COMPILE_OPTIONS "${strict_warnings};-fobjc-arc")
    endif()
    # Factory presets load from the source tree until packaging (young-tubist release)
    target_compile_definitions (TubaRig PRIVATE TUBARIG_FACTORY_DIR="${CMAKE_CURRENT_LIST_DIR}/presets/factory"
        # The canvas is drawn in JetBrains Mono (box widths assume its 0.6 em advance); YUP now
        # loads the theme's monospace font from the system unless it is embedded
        YUP_EMBED_DEFAULT_THEME_TEXT_MONOSPACE_FONT=1)

    # ==== Biome drawings (PLAN_BIOMES §5, YuiStampCache). The .yui files are embedded into the app
    # (generated into build/TubaRigYui, never the YUP tree) and read only from there, never from
    # the source tree. biome_sheet.yui and
    # biome_sheet_living.yui use every drawing so that verify compiles them.
    set (tubarig_yui_files
        app/ui/yui/drafting.yui
        app/ui/yui/underpass.yui
        app/ui/yui/cut_paper.yui
        app/ui/yui/night_garden.yui
        app/ui/yui/loom.yui
        app/ui/yui/mecha_hud.yui
        app/ui/yui/cyberdeck.yui
        app/ui/yui/callout.yui
        app/ui/yui/black_tide.yui
        app/ui/yui/jellybean.yui
        app/ui/yui/ion_kiln.yui
        app/ui/yui/mossgrove.yui
        app/ui/yui/sporeglow.yui
        app/ui/yui/clearwater.yui
        app/ui/yui/biome_gallery.yui
        app/ui/yui/biome_sheet.yui
        app/ui/yui/biome_sheet_living.yui)
    yup_add_yui_resources (TubaRigYui
        BASE_DIR "${CMAKE_CURRENT_LIST_DIR}/app/ui/yui"
        NAMESPACE tubarig
        FILES ${tubarig_yui_files})
    target_link_libraries (TubaRig PRIVATE TubaRigYui)

    # The same files checked by the host yup_yui_tool, only on demand (just yui-verify): the
    # tool's first build is long, so `just build` doesn't pay for it. Nothing links this copy.
    yup_add_yui_resources (TubaRigYuiCheck
        BASE_DIR "${CMAKE_CURRENT_LIST_DIR}/app/ui/yui"
        NAMESPACE tubarig_check
        VERIFY
        FILES ${tubarig_yui_files})
    set_target_properties (TubaRigYuiCheck PROPERTIES EXCLUDE_FROM_ALL ON)

    # ==== Gamepad artwork: Kenney's Input Prompts 1.5A (CC0; app/resources/gamepad/License.txt), for
    # the app's GamepadView only. The file names are also the names of the generated C++ symbols.
    set (gamepad_art_dir "${CMAKE_CURRENT_LIST_DIR}/app/resources/gamepad")
    set (gamepad_art_names
        xbox_lt xbox_lt_outline xbox_rt xbox_rt_outline
        xbox_lb xbox_lb_outline xbox_rb xbox_rb_outline
        xbox_stick_top_l xbox_stick_top_r
        xbox_dpad_none
        xbox_dpad_up_outline xbox_dpad_right_outline xbox_dpad_down_outline xbox_dpad_left_outline
        xbox_button_color_a xbox_button_color_a_outline xbox_button_color_b xbox_button_color_b_outline
        xbox_button_color_x xbox_button_color_x_outline xbox_button_color_y xbox_button_color_y_outline
        xbox_button_a xbox_button_a_outline xbox_button_b xbox_button_b_outline
        xbox_button_x xbox_button_x_outline xbox_button_y xbox_button_y_outline
        xbox_button_view xbox_button_view_outline xbox_guide xbox_guide_outline
        xbox_button_menu xbox_button_menu_outline xbox_button_share xbox_button_share_outline
        xbox_elite_paddle_top_left xbox_elite_paddle_top_left_outline
        xbox_elite_paddle_bottom_left xbox_elite_paddle_bottom_left_outline
        xbox_elite_paddle_top_right xbox_elite_paddle_top_right_outline
        xbox_elite_paddle_bottom_right xbox_elite_paddle_bottom_right_outline)
    list (TRANSFORM gamepad_art_names PREPEND "${gamepad_art_dir}/" OUTPUT_VARIABLE gamepad_art_files)
    list (TRANSFORM gamepad_art_files APPEND ".png")
    set_property (DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${gamepad_art_files})
    yup_add_embedded_binary_resources (TubaRigGamepadArt
        OUT_DIR TubaRigGamepadArt
        HEADER GamepadArtData.h
        NAMESPACE tubarig::gamepadart
        RESOURCE_NAMES ${gamepad_art_names}
        RESOURCES ${gamepad_art_files})
    target_link_libraries (TubaRig PRIVATE TubaRigGamepadArt)
endif()

# ==== CLI: offline render, used by the swap test
set (render_modules "")
set (render_definitions "")
if (APPLE AND NOT TUBARIG_RTSAN)
    set (render_modules yup::yup_events yup::yup_audio_processors yup::yup_audio_plugin_host)
    set (render_definitions TUBARIG_HOSTS_PLUGINS=1 YUP_AUDIO_PLUGIN_HOST_ENABLE_VST3=1 YUP_AUDIO_PLUGIN_HOST_ENABLE_AU=1)
endif()
yup_standalone_app (
    TARGET_NAME tubarig-render
    TARGET_VERSION ${tubarig_version}
    TARGET_IDE_GROUP "TubaRig"
    TARGET_APP_NAMESPACE "quest.sousastep"
    TARGET_CONSOLE ON
    MODULES
        ${engine_modules}
        ${render_modules}
        ${script_modules}
    DEFINITIONS
        ${render_definitions}
        ${script_definitions})
file (GLOB_RECURSE cli_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/cli/*.cpp" "${CMAKE_CURRENT_LIST_DIR}/cli/*.h")
if (render_modules)
    list (APPEND cli_sources ${hosting_sources})
endif()
tubarig_add_sources (tubarig-render ${cli_sources} ${script_sources})
if (TARGET validator)  # the VST3 SDK's own tool: not needed
    set_target_properties (validator PROPERTIES EXCLUDE_FROM_ALL ON)
endif()

# ==== Headless player (PLAN_PI 13c): a rig on a Raspberry Pi, no screen
if (TUBARIG_BUILD_PLAYER)
    if (NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message (FATAL_ERROR "TUBARIG_BUILD_PLAYER needs Linux (ALSA)")
    endif()
    find_package (ALSA REQUIRED)
    yup_standalone_app (
        TARGET_NAME tubarig-player
        TARGET_VERSION ${tubarig_version}
        TARGET_IDE_GROUP "TubaRig"
        TARGET_APP_NAMESPACE "quest.sousastep"
        MODULES
            ${engine_modules}
            yup::yup_events
            yup::yup_audio_devices)
    file (GLOB_RECURSE player_sources CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_LIST_DIR}/player/*.cpp" "${CMAKE_CURRENT_LIST_DIR}/player/*.h")
    tubarig_add_sources (tubarig-player ${player_sources} ${shared_sources})
    target_link_libraries (tubarig-player PRIVATE ALSA::ALSA)
    target_compile_definitions (tubarig-player PRIVATE TUBARIG_FACTORY_DIR="${CMAKE_CURRENT_LIST_DIR}/presets/factory")
endif()

# ==== AI control bridge (PLAN_AI_CONTROL.md): an MCP stdio server that forwards to the running
# app. Only the protocol files, not the engine: it never touches audio.
yup_standalone_app (
    TARGET_NAME tubarig-mcp
    TARGET_VERSION ${tubarig_version}
    TARGET_IDE_GROUP "TubaRig"
    TARGET_APP_NAMESPACE "quest.sousastep"
    TARGET_CONSOLE ON
    MODULES
        yup::yup_core)
set (mcp_sources
    "${CMAKE_CURRENT_LIST_DIR}/mcp/Main.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/engine/control/ControlProtocol.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/engine/control/ControlSocket.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/engine/control/Mcp.cpp")
target_sources (tubarig-mcp PRIVATE ${mcp_sources})
target_include_directories (tubarig-mcp PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
set_source_files_properties (${mcp_sources} TARGET_DIRECTORY tubarig-mcp PROPERTIES COMPILE_OPTIONS "${strict_warnings}")
set_target_properties (tubarig-mcp PROPERTIES FOLDER "TubaRig")

# ==== Tests
yup_standalone_app (
    TARGET_NAME tubarig-tests
    TARGET_VERSION ${tubarig_version}
    TARGET_IDE_GROUP "TubaRig"
    TARGET_APP_NAMESPACE "quest.sousastep"
    TARGET_CONSOLE ON
    MODULES
        ${engine_modules}
        ${script_modules}
    DEFINITIONS
        ${script_definitions})
file (GLOB_RECURSE test_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/tests/*.cpp" "${CMAKE_CURRENT_LIST_DIR}/tests/*.h")
tubarig_add_sources (tubarig-tests ${test_sources} ${script_sources})
target_link_libraries (tubarig-tests PRIVATE GTest::gtest_main)
# Control.RenderCandidates* run tubarig-render as a child process
add_dependencies (tubarig-tests tubarig-render)
if (render_modules)
    target_compile_definitions (tubarig-tests PRIVATE TUBARIG_RENDER_HOSTS_PLUGINS=1)
endif()
target_compile_definitions (tubarig-tests PRIVATE
    TUBARIG_FIXTURES_DIR="${CMAKE_CURRENT_LIST_DIR}/tests/fixtures"
    TUBARIG_FACTORY_DIR="${CMAKE_CURRENT_LIST_DIR}/presets/factory")

enable_testing()
add_test (NAME tubarig-tests COMMAND tubarig-tests)

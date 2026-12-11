cmake_minimum_required(VERSION 3.24)

project(VTRPON LANGUAGES CXX)
if(WIN32)
  enable_language(C)
  enable_language(RC)
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/release/version.json")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/release/version.json" _vtrpon_version_json)
string(JSON VTRPON_APP_VERSION ERROR_VARIABLE _vtrpon_version_error
  GET "${_vtrpon_version_json}" version)
if(_vtrpon_version_error)
  message(FATAL_ERROR "Invalid release/version.json: ${_vtrpon_version_error}")
endif()
string(JSON VTRPON_RELEASE_READY ERROR_VARIABLE _vtrpon_ready_error
  GET "${_vtrpon_version_json}" releaseReady)
if(_vtrpon_ready_error)
  message(FATAL_ERROR "Invalid release/version.json: ${_vtrpon_ready_error}")
endif()
if(NOT VTRPON_APP_VERSION MATCHES
    "^([0-9]+)\\.([0-9]+)\\.([0-9]+)(-(beta|rc)\\.([1-9][0-9]*))?$")
  message(FATAL_ERROR "Unsupported VTR-PON version: ${VTRPON_APP_VERSION}")
endif()
set(_vtrpon_major "${CMAKE_MATCH_1}")
set(_vtrpon_minor "${CMAKE_MATCH_2}")
set(_vtrpon_patch "${CMAKE_MATCH_3}")
set(_vtrpon_phase "${CMAKE_MATCH_5}")
set(_vtrpon_sequence "${CMAKE_MATCH_6}")
foreach(_vtrpon_part IN ITEMS _vtrpon_major _vtrpon_minor _vtrpon_patch)
  if(${_vtrpon_part} MATCHES "^0[0-9]+$" OR ${_vtrpon_part} GREATER 65535)
    message(FATAL_ERROR "Invalid Windows version component in ${VTRPON_APP_VERSION}")
  endif()
endforeach()
if(_vtrpon_phase)
  set(VTRPON_WINDOWS_FILE_FLAGS VS_FF_PRERELEASE)
  if(_vtrpon_sequence GREATER 999)
    message(FATAL_ERROR "Prerelease sequence must be 1..999")
  endif()
  if(_vtrpon_phase STREQUAL "beta")
    math(EXPR _vtrpon_windows_revision "1000 + ${_vtrpon_sequence}")
  else()
    math(EXPR _vtrpon_windows_revision "2000 + ${_vtrpon_sequence}")
  endif()
else()
  set(VTRPON_WINDOWS_FILE_FLAGS 0x0L)
  set(_vtrpon_windows_revision 3000)
endif()
set(VTRPON_WINDOWS_VERSION
  "${_vtrpon_major}.${_vtrpon_minor}.${_vtrpon_patch}.${_vtrpon_windows_revision}")
string(REPLACE "." "," VTRPON_WINDOWS_VERSION_COMMAS "${VTRPON_WINDOWS_VERSION}")
set(VTRPON_INSTALLER_BASENAME "VidDeck-${VTRPON_APP_VERSION}-windows-x64-setup")
if(DEFINED CACHE{VTRPON_APP_VERSION} AND
    NOT "$CACHE{VTRPON_APP_VERSION}" STREQUAL "${VTRPON_APP_VERSION}")
  message(STATUS "Replacing cached VTRPON_APP_VERSION with release/version.json value")
endif()
set(VTRPON_APP_VERSION "${VTRPON_APP_VERSION}" CACHE INTERNAL
  "VTR-PON version from release/version.json" FORCE)
configure_file(release/version.iss.in
  "${CMAKE_BINARY_DIR}/release/version.iss" @ONLY)
if(WIN32)
  set(VTRPON_WINDOWS_ICON
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/viddeck/windows/VidDeck.ico")
  configure_file(release/version.rc.in
    "${CMAKE_BINARY_DIR}/release/version.rc" @ONLY)
endif()
# VidDeck 1.18: name the helper programs VidDeck in Windows.
function(viddeck_helper_version_resource target description)
  if(WIN32)
    set(VIDDECK_HELPER_DESCRIPTION "${description}")
    set(VIDDECK_HELPER_FILE "${target}")
    configure_file("${CMAKE_SOURCE_DIR}/release/helper-version.rc.in"
      "${CMAKE_BINARY_DIR}/release/${target}-version.rc" @ONLY)
    target_sources(${target} PRIVATE "${CMAKE_BINARY_DIR}/release/${target}-version.rc")
  endif()
endfunction()


option(VTRPON_BUILD_NETWORK_VIDEO_ADDON
  "Build the separately distributable viddeck-network-video-addon" OFF)
set(VTRPON_NETWORK_VIDEO_SDK_DIR "" CACHE PATH
  "Path to the external network video SDK")

if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
  # CMake 4.2 can decode UTF-8 Japanese /showIncludes output as the system
  # code page, leaving Ninja with a corrupt prefix and no header dependencies.
  # Detect it again without transcoding so header layout changes rebuild every
  # translation unit that allocates the changed class.
  set(_showincludes_dir "${CMAKE_BINARY_DIR}/CMakeFiles/VtrPonShowIncludes")
  file(MAKE_DIRECTORY "${_showincludes_dir}")
  file(WRITE "${_showincludes_dir}/foo.h" "\n")
  file(WRITE "${_showincludes_dir}/main.c" "#include \"foo.h\"\nint main(){}\n")
  execute_process(
    COMMAND "${CMAKE_CXX_COMPILER}" /nologo /showIncludes /c main.c
    WORKING_DIRECTORY "${_showincludes_dir}"
    OUTPUT_VARIABLE _showincludes_output
    ERROR_VARIABLE _showincludes_error
    RESULT_VARIABLE _showincludes_result
    ENCODING NONE)
  if(_showincludes_result EQUAL 0 AND
      _showincludes_output MATCHES
        "(^|\n)([^:\n][^:\n]+:[^:\n]*[^: \n][^: \n]:?[ \t]+)([A-Za-z]:\\\\|\\./|\\.\\\\|/)")
    set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_2}")
    set(CMAKE_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_2}")
  else()
    message(FATAL_ERROR
      "Unable to detect the MSVC /showIncludes prefix: ${_showincludes_error}")
  endif()
endif()


set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Network LinguistTools)
qt_standard_project_setup(REQUIRES 6.8)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GSTREAMER REQUIRED IMPORTED_TARGET
  gstreamer-1.0
  gstreamer-base-1.0
  gstreamer-video-1.0
  gstreamer-pbutils-1.0)
pkg_check_modules(GSTREAMER_APP REQUIRED IMPORTED_TARGET
  gstreamer-app-1.0)
pkg_check_modules(GSTREAMER_AUDIO REQUIRED IMPORTED_TARGET
  gstreamer-audio-1.0)

find_path(VTRPON_ZLIB_INCLUDE_DIR zlib.h PATHS ${GSTREAMER_INCLUDE_DIRS} REQUIRED)
find_library(VTRPON_ZLIB_LIBRARY NAMES z zlib PATHS ${GSTREAMER_LIBRARY_DIRS} REQUIRED)
if(WIN32)
  get_filename_component(_vtrpon_zlib_lib_dir "${VTRPON_ZLIB_LIBRARY}" DIRECTORY)
  get_filename_component(_vtrpon_zlib_root "${_vtrpon_zlib_lib_dir}" DIRECTORY)
  find_file(VTRPON_ZLIB_RUNTIME NAMES z-1.dll zlib1.dll
    PATHS "${_vtrpon_zlib_root}/bin" NO_DEFAULT_PATH REQUIRED)
endif()
qt_add_library(vtrpon-addon-package STATIC
  apps/desktop/addon_package.cpp
  apps/desktop/addon_package.h)
target_include_directories(vtrpon-addon-package PUBLIC apps/desktop PRIVATE ${VTRPON_ZLIB_INCLUDE_DIR})
target_link_libraries(vtrpon-addon-package PUBLIC Qt6::Core PRIVATE ${VTRPON_ZLIB_LIBRARY})
if(WIN32)
  target_compile_definitions(vtrpon-addon-package PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(vtrpon-addon-package PRIVATE shell32 advapi32)
endif()
if(MSVC)
  target_compile_options(vtrpon-addon-package PRIVATE /utf-8)
endif()
qt_add_executable(viddeck-addon-manager apps/desktop/addon_manager_main.cpp)
target_link_libraries(viddeck-addon-manager PRIVATE vtrpon-addon-package)
viddeck_helper_version_resource(viddeck-addon-manager "VidDeck Add-on Manager")
if(WIN32)
  add_custom_command(TARGET viddeck-addon-manager POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "${VTRPON_ZLIB_RUNTIME}" "$<TARGET_FILE_DIR:viddeck-addon-manager>")
  install(FILES "${VTRPON_ZLIB_RUNTIME}" DESTINATION . COMPONENT Runtime)
endif()
if(MSVC)
  target_compile_options(viddeck-addon-manager PRIVATE /utf-8)
endif()
install(TARGETS viddeck-addon-manager RUNTIME DESTINATION . COMPONENT Runtime)

qt_add_library(vtrpon-gpu-configuration STATIC
  apps/desktop/gpu_configuration.cpp
  apps/desktop/gpu_configuration.h
  apps/desktop/playout_resources.cpp
  apps/desktop/playout_resources.h)
target_include_directories(vtrpon-gpu-configuration PUBLIC apps/desktop)
target_link_libraries(vtrpon-gpu-configuration PUBLIC Qt6::Core PRIVATE PkgConfig::GSTREAMER)
if(WIN32)
  target_link_libraries(vtrpon-gpu-configuration PRIVATE dxgi winmm)
  target_compile_definitions(vtrpon-gpu-configuration PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
  target_compile_options(vtrpon-gpu-configuration PRIVATE /utf-8)
endif()

if(WIN32)
  pkg_check_modules(GSTREAMER_D3D11 REQUIRED IMPORTED_TARGET
    gstreamer-d3d11-1.0)
endif()

# VidDeck 1.15: Stream Deck over USB HID (protocol, rendering, controller,
# Settings page and the Windows HID backend).
set(VTRPON_STREAMDECK_SOURCES
  apps/desktop/streamdeck_protocol.cpp
  apps/desktop/streamdeck_protocol.h
  apps/desktop/streamdeck_render.cpp
  apps/desktop/streamdeck_render.h
  apps/desktop/streamdeck_device.h
  apps/desktop/streamdeck_settings.h
  apps/desktop/streamdeck_controller.cpp
  apps/desktop/streamdeck_controller.h
  apps/desktop/streamdeck_settings_page.cpp
  apps/desktop/streamdeck_settings_page.h
  apps/desktop/streamdeck_hid_windows.cpp)

qt_add_executable(vtr-pon WIN32
  ${VTRPON_STREAMDECK_SOURCES}
  apps/desktop/about_window.cpp
  apps/desktop/about_window.h
  apps/desktop/controller_window_scaling.cpp
  apps/desktop/controller_window_scaling.h
  apps/desktop/application_log.cpp
  apps/desktop/background_io_queue.h
  apps/desktop/async_device_monitor.h
  apps/desktop/application_log.h
  apps/desktop/log_viewer.cpp
  apps/desktop/controller_operations.h
  apps/desktop/audio_output_settings.cpp
  apps/desktop/audio_output_settings.h
  apps/desktop/audio_output_coordinator.cpp
  apps/desktop/audio_output_coordinator.h
  apps/desktop/program_audio_device_follower.cpp
  apps/desktop/program_audio_device_follower.h
  apps/desktop/edit_pfl_output.cpp
  apps/desktop/edit_pfl_output.h
  apps/desktop/edit_pfl_protocol.h
  apps/desktop/edit_pfl_renderer.h
  apps/desktop/audio_fader_widget.cpp
  apps/desktop/audio_fader_widget.h
  apps/desktop/audio_fader_scale.h
  apps/desktop/addon_management_page.cpp
  apps/desktop/addon_management_page.h
  apps/desktop/audio_level_units.cpp
  apps/desktop/audio_channel_window.cpp
  apps/desktop/keystone.cpp
  apps/desktop/keystone.h
  apps/desktop/multi_output_settings.cpp
  apps/desktop/multi_output_settings.h
  apps/desktop/ndi_outputs.cpp
  apps/desktop/ndi_outputs.h
  apps/desktop/aux_output_deck.cpp
  apps/desktop/aux_output_deck.h
  apps/desktop/multi_row_timeline.h
  apps/desktop/multi_output_window.cpp
  apps/desktop/multi_output_window.h
  apps/desktop/media_library_panel.cpp
  apps/desktop/media_library_panel.h
  apps/desktop/audio_channel_window.h
  apps/desktop/source_timecode.cpp
  apps/desktop/audio_level_units.h
  apps/desktop/audio_meter_widget.cpp
  apps/desktop/audio_meter_widget.h
  apps/desktop/controller_shortcuts.cpp
  apps/desktop/controller_shortcuts.h
  apps/desktop/midi_control_input.cpp
  apps/desktop/midi_control_input.h
  apps/desktop/midi_control_settings.h
  apps/desktop/midi_message_queue.h
  apps/desktop/midi_control_settings_page.cpp
  apps/desktop/midi_control_settings_page.h
  apps/desktop/controller_settings_dialog.cpp
  apps/desktop/controller_settings.h
  apps/desktop/controller_settings_io.cpp
  apps/desktop/controller_settings_io.h
  apps/desktop/controller_settings_dialog.h
  apps/desktop/switcher_check_window.cpp
  apps/desktop/switcher_check_window.h
  apps/desktop/settings_style.cpp
  apps/desktop/settings_style.h
  apps/desktop/dual_deck_player.cpp
  apps/desktop/dual_deck_player.h
  apps/desktop/program_fullscreen_layout.h
  apps/desktop/deck_source_session.cpp
  apps/desktop/deck_source_session.h
  apps/desktop/dsk_playback.cpp
  apps/desktop/dsk_playback.h
  apps/desktop/audio_waveform_widget.cpp
  apps/desktop/audio_waveform_widget.h
  apps/desktop/edit_panel.cpp
  apps/desktop/edit_panel.h
  apps/desktop/edit_player.cpp
  apps/desktop/edit_player.h
  apps/desktop/edit_session_controller.cpp
  apps/desktop/edit_session_controller.h
  apps/desktop/hardware_panel_widget.h
  apps/desktop/image_add_dialog.cpp
  apps/desktop/image_add_dialog.h
  apps/desktop/image_add_registration.cpp
  apps/desktop/image_add_registration.h
  apps/desktop/macro_runner.cpp
  apps/desktop/macro_runner.h
  apps/desktop/macro_editor_window.cpp
  apps/desktop/macro_editor_window.h
  apps/desktop/main.cpp
  apps/desktop/main_controller.cpp
  apps/desktop/power_resume_monitor.cpp
  apps/desktop/power_resume_monitor.h
  apps/desktop/display_recommendation.cpp
  apps/desktop/display_recommendation.h
  apps/desktop/main_controller.h
  apps/desktop/application_shutdown_deadline.cpp
  apps/desktop/application_shutdown_deadline.h
  apps/desktop/media_import_queue.cpp
  apps/desktop/media_import_queue.h
  apps/desktop/media_duration_probe.cpp
  apps/desktop/media_duration_probe.h
  apps/desktop/media_thumbnailer.cpp
  apps/desktop/media_thumbnailer.h
  apps/desktop/network_time_clock.cpp
  apps/desktop/network_time_clock.h
  apps/desktop/system_load_widget.cpp
  apps/desktop/system_load_widget.h
  apps/desktop/playlist_document_io.cpp
  apps/desktop/playlist_document_io.h
  apps/desktop/playlist_item.h
  apps/desktop/playlist_item_display.h
  apps/desktop/playlist_item_playout_state_machine.cpp
  apps/desktop/playlist_item_playout_state_machine.h
  apps/desktop/macro_document.cpp
  apps/desktop/playlist_model.cpp
  apps/desktop/playlist_play_sequence.cpp
  apps/desktop/playlist_media_availability.cpp
  apps/desktop/playlist_model.h
  apps/desktop/playlist_panel.cpp
  apps/desktop/playlist_context_menu.cpp
  apps/desktop/playlist_context_menu.h
  apps/desktop/playlist_input_widgets.cpp
  apps/desktop/playlist_input_widgets.h
  apps/desktop/playlist_item_delegate.cpp
  apps/desktop/playlist_item_delegate.h
  apps/desktop/playlist_item_operations.cpp
  apps/desktop/playlist_item_operations.h
  apps/desktop/playlist_thumbnail_store.cpp
  apps/desktop/playlist_thumbnail_store.h
  apps/desktop/playlist_view_roles.h
  apps/desktop/playlist_panel.h
  apps/desktop/program_audio_controller.cpp
  apps/desktop/program_audio_controller.h
  apps/desktop/program_audio_output.cpp
  apps/desktop/audio_drift_follow.cpp
  apps/desktop/program_audio_output.h
  apps/desktop/audio_loudness.cpp
  apps/desktop/audio_loudness.h
  apps/desktop/audio_delay.cpp
  apps/desktop/audio_effects.cpp
  apps/desktop/audio_effects.h
  apps/desktop/program_audio_bridge.cpp
  apps/desktop/audio_channel_map.cpp
  apps/desktop/audio_routing_settings.cpp
  apps/desktop/program_audio_bridge.h
  apps/desktop/program_audio_meter.cpp
  apps/desktop/program_audio_meter.h
  apps/desktop/program_panel.cpp
  apps/desktop/program_panel.h
  apps/desktop/program_playout_controller.cpp
  apps/desktop/program_playout_controller.h
  apps/desktop/roland_v8hd_midi_switcher.cpp
  apps/desktop/roland_v8hd_midi_switcher.h
  apps/desktop/roland_vr50hd_lan_switcher.cpp
  apps/desktop/roland_vr50hd_lan_switcher.h
  apps/desktop/switcher_control.cpp
  apps/desktop/switcher_control.h
  apps/desktop/sync_coordinator.cpp
  apps/desktop/sync_coordinator.h
  apps/desktop/sync_crypto.cpp
  apps/desktop/sync_crypto.h
  apps/desktop/sync_link.cpp
  apps/desktop/sync_link.h
  apps/desktop/sync_media_transfer.cpp
  apps/desktop/sync_media_transfer.h
  apps/desktop/sync_runtime.cpp
  apps/desktop/sync_runtime.h
  apps/desktop/sync_settings.cpp
  apps/desktop/sync_settings.h
  apps/desktop/sync_settings_page.cpp
  apps/desktop/sync_settings_page.h
  apps/desktop/sync_wire.cpp
  apps/desktop/sync_wire.h
  apps/desktop/roland_switcher_profiles.cpp
  apps/desktop/roland_switcher_profiles.h
  apps/desktop/roland_remote_switcher.cpp
  apps/desktop/roland_remote_switcher.h
  apps/desktop/switcher_check_session.cpp
  apps/desktop/switcher_check_session.h
  apps/desktop/timed_still_playout_clock.cpp
  apps/desktop/timed_still_playout_clock.h
  apps/desktop/range_marker_slider.cpp
  apps/desktop/range_marker_slider.h
  apps/desktop/skins/controller_skin.cpp
  apps/desktop/skins/controller_skin.h
  apps/desktop/language_manager.cpp
  apps/desktop/language_manager.h
  apps/desktop/language_text.cpp apps/desktop/runtime_text.cpp
  apps/desktop/language_text.h
  apps/desktop/user_info.cpp
  apps/desktop/user_info.h
  apps/desktop/view_menu_controller.cpp
  apps/desktop/screen_display_name.cpp
  apps/desktop/gui_stall_watchdog.cpp
  apps/desktop/gui_stall_watchdog.h
  apps/desktop/view_menu_controller.h
  apps/desktop/controller_scaling.cpp
  apps/desktop/controller_scaling.h
  apps/desktop/preview_guides.cpp
  apps/desktop/preview_output.cpp
  apps/desktop/preview_output.h
  apps/desktop/preview_output_settings_page.h
  apps/desktop/preview_output_d3d11.h
  apps/desktop/preview_counter.h
  apps/desktop/preview_guides.h
  apps/desktop/project_store.cpp
  apps/desktop/project_store.h)
# VidDeck: the CMake target keeps its upstream name; only the file is renamed.
set_target_properties(vtr-pon PROPERTIES OUTPUT_NAME viddeck)

set(VTRPON_STYLE_RESOURCES
    apps/desktop/settings.qss
    apps/desktop/skins/viddeck-flat/controller.qss
    apps/desktop/skins/viddeck-flat/check.svg
    apps/desktop/skins/viddeck-flat/chevron_down.svg
    apps/desktop/skins/viddeck-flat/spin_up.svg
    apps/desktop/skins/viddeck-flat/spin_down.svg
    apps/desktop/skins/viddeck-flat/radio_checked.svg)

qt_add_resources(vtr-pon "vtrpon_styles"
  PREFIX "/vtrpon"
  FILES ${VTRPON_STYLE_RESOURCES})

set(VTRPON_APP_ICON_RESOURCES
    assets/icons/viddeck/windows/png/VidDeck_16x16.png
    assets/icons/viddeck/windows/png/VidDeck_32x32.png
    assets/icons/viddeck/windows/png/VidDeck_48x48.png
    assets/icons/viddeck/windows/png/VidDeck_64x64.png
    assets/icons/viddeck/windows/png/VidDeck_128x128.png
    assets/icons/viddeck/windows/png/VidDeck_256x256.png)
qt_add_resources(vtr-pon "vtrpon_app_icon"
  PREFIX "/vtrpon"
  FILES ${VTRPON_APP_ICON_RESOURCES})

if(WIN32)
  target_sources(vtr-pon PRIVATE
    apps/desktop/program_gpu_compositor.cpp
    apps/desktop/preview_output_overlay.cpp
    apps/desktop/output_keystone_d3d11.h
    apps/desktop/program_gpu_compositor.h
    apps/desktop/windows.manifest
    "${CMAKE_BINARY_DIR}/release/version.rc")
endif()

target_link_libraries(vtr-pon PRIVATE
  vtrpon-addon-package
  PkgConfig::GSTREAMER_AUDIO
  Qt6::Network
  Qt6::Widgets
  PkgConfig::GSTREAMER
  PkgConfig::GSTREAMER_APP)

if(WIN32)
  target_link_libraries(vtr-pon PRIVATE
    PkgConfig::GSTREAMER_D3D11
    d3d11
    d3dcompiler
    dwmapi
    pdh
    dxgi)
  target_link_libraries(vtr-pon PRIVATE
    bcrypt
    crypt32
    gdi32
    hid
    ole32
    oleaut32
    setupapi
    user32
    winmm
    dbghelp)
endif()

target_compile_definitions(vtr-pon PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_definitions(vtr-pon PRIVATE VTRPON_APP_VERSION="${VTRPON_APP_VERSION}")

if(WIN32)
  qt_add_executable(viddeck-pfl-output
    apps/desktop/edit_pfl_output_main.cpp
    apps/desktop/edit_pfl_protocol.h
    apps/desktop/edit_pfl_renderer.h)
  target_compile_definitions(viddeck-pfl-output PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(viddeck-pfl-output PRIVATE Qt6::Core ole32 uuid)
  viddeck_helper_version_resource(viddeck-pfl-output "VidDeck EDIT PFL Audio")
  add_dependencies(vtr-pon viddeck-pfl-output)
endif()

add_custom_target(vtrpon-test-pattern-assets
  COMMAND ${CMAKE_COMMAND} -E make_directory
    "$<TARGET_FILE_DIR:vtr-pon>/assets/testpatterns"
  COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/testpatterns/media"
    "$<TARGET_FILE_DIR:vtr-pon>/assets/testpatterns/media"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/testpatterns/catalog.json"
    "$<TARGET_FILE_DIR:vtr-pon>/assets/testpatterns/catalog.json"
  VERBATIM)
add_dependencies(vtr-pon vtrpon-test-pattern-assets)
add_custom_target(vtrpon-license-files
  COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
    "$<TARGET_FILE_DIR:vtr-pon>/LICENSE"
  # VidDeck 1.22.0: Help > User Manual opens <app>/manual/VidDeck-Manual.pdf.
  COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/manual"
    "$<TARGET_FILE_DIR:vtr-pon>/manual"
  VERBATIM)
add_dependencies(vtr-pon vtrpon-license-files)
qt_add_translations(
  TARGETS vtr-pon
  SOURCE_TARGETS vtr-pon
  TS_FILES
    apps/desktop/i18n/vtrpon_en.ts
    apps/desktop/i18n/vtrpon_ja.ts
  RESOURCE_PREFIX "/i18n"
  LRELEASE_OPTIONS -idbased)

include(CTest)
if(BUILD_TESTING)
  # VidDeck redundancy: crypto, wire format, loopback link, failover and
  # media transfer (two coordinators on 127.0.0.1).
  qt_add_executable(sync-test
    tests/sync_test.cpp
    apps/desktop/sync_coordinator.cpp
    apps/desktop/sync_coordinator.h
    apps/desktop/sync_crypto.cpp
    apps/desktop/sync_crypto.h
    apps/desktop/sync_link.cpp
    apps/desktop/sync_link.h
    apps/desktop/sync_media_transfer.cpp
    apps/desktop/sync_media_transfer.h
    apps/desktop/sync_wire.cpp
    apps/desktop/sync_wire.h)
  target_include_directories(sync-test PRIVATE apps/desktop)
  target_link_libraries(sync-test PRIVATE Qt6::Core Qt6::Network)
  if(WIN32)
    target_compile_definitions(sync-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(sync-test PRIVATE bcrypt)
  endif()
  if(MSVC)
    target_compile_options(sync-test PRIVATE /utf-8)
  endif()
  add_test(NAME sync COMMAND sync-test)

  qt_add_executable(addon-package-test tests/addon_package_test.cpp)
  if(WIN32)
    add_dependencies(addon-package-test viddeck-addon-manager)
  endif()
  target_include_directories(addon-package-test PRIVATE ${VTRPON_ZLIB_INCLUDE_DIR})
  target_link_libraries(addon-package-test PRIVATE
    vtrpon-addon-package ${VTRPON_ZLIB_LIBRARY})
  if(MSVC)
    target_compile_options(addon-package-test PRIVATE /utf-8)
  endif()
  add_test(NAME addon-package COMMAND addon-package-test)
endif()

if(WIN32)
  if(BUILD_TESTING)
    qt_add_executable(program-compositor-isolation-test
      tests/program_compositor_isolation_test.cpp
      apps/desktop/program_gpu_compositor.cpp
      apps/desktop/preview_output_overlay.cpp)
    target_include_directories(program-compositor-isolation-test PRIVATE apps/desktop)
    target_compile_definitions(program-compositor-isolation-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    if(MSVC)
      target_compile_options(program-compositor-isolation-test PRIVATE /utf-8)
    endif()
    target_link_libraries(program-compositor-isolation-test PRIVATE
      Qt6::Widgets vtrpon-gpu-configuration
      PkgConfig::GSTREAMER PkgConfig::GSTREAMER_APP PkgConfig::GSTREAMER_D3D11
      d3d11 d3dcompiler dxgi gdi32 user32 pdh psapi)
    add_test(NAME program-compositor-isolation COMMAND program-compositor-isolation-test)
    set_tests_properties(program-compositor-isolation PROPERTIES
      TIMEOUT 90 ENVIRONMENT "QT_QPA_PLATFORM=windows" RUN_SERIAL TRUE)
  endif()
endif()

if(BUILD_TESTING)
  qt_add_executable(gpu-configuration-test tests/gpu_configuration_test.cpp)
  target_link_libraries(gpu-configuration-test PRIVATE vtrpon-gpu-configuration PkgConfig::GSTREAMER)
  add_test(NAME gpu-configuration COMMAND gpu-configuration-test)
  set_tests_properties(gpu-configuration PROPERTIES TIMEOUT 60)
  # Manual tool (no add_test): plays a folder of media like an ON AIR deck.
  qt_add_executable(media-format-matrix tests/media_format_matrix.cpp
    apps/desktop/audio_channel_map.cpp)
  target_include_directories(media-format-matrix PRIVATE apps/desktop)
  target_link_libraries(media-format-matrix PRIVATE vtrpon-gpu-configuration
    PkgConfig::GSTREAMER PkgConfig::GSTREAMER_APP PkgConfig::GSTREAMER_AUDIO)
  if(MSVC)
    target_compile_options(media-format-matrix PRIVATE /utf-8)
  endif()
endif()

if(BUILD_TESTING)
  qt_add_executable(test-pattern-store-test tests/test_pattern_store_test.cpp)
  target_include_directories(test-pattern-store-test PRIVATE apps/desktop)
  target_link_libraries(test-pattern-store-test PRIVATE Qt6::Core)
  add_dependencies(test-pattern-store-test vtrpon-test-pattern-assets)
  add_test(NAME test-pattern-store COMMAND test-pattern-store-test)
  qt_add_executable(program-audio-meter-test
    tests/program_audio_meter_test.cpp
    apps/desktop/program_audio_meter.cpp
    apps/desktop/program_audio_meter.h)
  target_include_directories(program-audio-meter-test PRIVATE apps/desktop)
  target_compile_definitions(program-audio-meter-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(program-audio-meter-test PRIVATE Qt6::Gui PkgConfig::GSTREAMER)
  add_test(NAME program-audio-meter COMMAND program-audio-meter-test)
  set_tests_properties(program-audio-meter PROPERTIES TIMEOUT 30)

  qt_add_executable(program-audio-output-test
    tests/program_audio_output_test.cpp
    apps/desktop/audio_loudness.cpp
    apps/desktop/audio_loudness.h
    apps/desktop/audio_delay.cpp
    apps/desktop/audio_effects.cpp
    apps/desktop/program_audio_bridge.cpp
    apps/desktop/audio_channel_map.cpp
    apps/desktop/audio_routing_settings.cpp
    apps/desktop/program_audio_output.cpp
    apps/desktop/audio_drift_follow.cpp
    apps/desktop/program_audio_output.h
    apps/desktop/program_audio_device_follower.cpp
    apps/desktop/program_audio_device_follower.h)
  target_include_directories(program-audio-output-test PRIVATE apps/desktop)
  target_compile_definitions(program-audio-output-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(program-audio-output-test PRIVATE PkgConfig::GSTREAMER_AUDIO Qt6::Core PkgConfig::GSTREAMER)
  add_test(NAME program-audio-output COMMAND program-audio-output-test)
  set_tests_properties(program-audio-output PROPERTIES TIMEOUT 60)

  qt_add_executable(program-audio-bridge-test
    tests/program_audio_bridge_test.cpp
    apps/desktop/audio_loudness.cpp
    apps/desktop/audio_loudness.h
    apps/desktop/audio_delay.cpp
    apps/desktop/audio_effects.cpp
    apps/desktop/program_audio_bridge.cpp
    apps/desktop/audio_channel_map.cpp
    apps/desktop/audio_routing_settings.cpp
    apps/desktop/program_audio_bridge.h
    apps/desktop/program_audio_output.cpp
    apps/desktop/audio_drift_follow.cpp)
  target_include_directories(program-audio-bridge-test PRIVATE apps/desktop)
  target_compile_definitions(program-audio-bridge-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(program-audio-bridge-test PRIVATE PkgConfig::GSTREAMER_AUDIO Qt6::Core Qt6::Gui PkgConfig::GSTREAMER)
  add_test(NAME program-audio-bridge COMMAND program-audio-bridge-test)
  set_tests_properties(program-audio-bridge PROPERTIES TIMEOUT 90)

  qt_add_executable(audio-drift-follow-test
    tests/audio_drift_follow_test.cpp
    apps/desktop/audio_drift_follow.cpp
    apps/desktop/audio_drift_follow.h)
  target_include_directories(audio-drift-follow-test PRIVATE apps/desktop)
  target_compile_definitions(audio-drift-follow-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(audio-drift-follow-test PRIVATE Qt6::Core
    PkgConfig::GSTREAMER PkgConfig::GSTREAMER_APP PkgConfig::GSTREAMER_AUDIO winmm)
  add_test(NAME audio-drift-follow COMMAND audio-drift-follow-test)
  set_tests_properties(audio-drift-follow PROPERTIES TIMEOUT 120)

  # Manual tool (no add_test): a long idle, then playback, on a real device;
  # every tick timed by WASAPI loopback.
  qt_add_executable(audio-idle-check
    tests/audio_idle_check.cpp
    apps/desktop/audio_drift_follow.cpp
    apps/desktop/audio_drift_follow.h
    apps/desktop/audio_idle_silence.h)
  target_include_directories(audio-idle-check PRIVATE apps/desktop)
  target_compile_definitions(audio-idle-check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(audio-idle-check PRIVATE Qt6::Core
    PkgConfig::GSTREAMER PkgConfig::GSTREAMER_AUDIO ole32)

  # VidDeck 1.39.0: NDI destinations list.
  qt_add_executable(ndi-outputs-test
    tests/ndi_outputs_test.cpp
    apps/desktop/ndi_outputs.cpp apps/desktop/ndi_outputs.h
    apps/desktop/multi_output_settings.cpp apps/desktop/keystone.cpp
    apps/desktop/language_text.cpp apps/desktop/runtime_text.cpp)
  target_include_directories(ndi-outputs-test PRIVATE apps/desktop)
  target_link_libraries(ndi-outputs-test PRIVATE Qt6::Widgets)
  if(MSVC)
    target_compile_options(ndi-outputs-test PRIVATE /utf-8)
  endif()
  add_test(NAME ndi-outputs COMMAND ndi-outputs-test)

  qt_add_executable(controller-settings-storage-test
    tests/controller_settings_storage_test.cpp
    apps/desktop/controller_settings.h)
  target_include_directories(controller-settings-storage-test PRIVATE apps/desktop)
  target_link_libraries(controller-settings-storage-test PRIVATE Qt6::Core)
  add_test(NAME controller-settings-storage COMMAND controller-settings-storage-test)

  qt_add_executable(midi-control-test
    tests/midi_control_test.cpp
    apps/desktop/midi_control_input.cpp
    apps/desktop/midi_control_input.h
    apps/desktop/midi_message_queue.h
    apps/desktop/midi_control_settings_page.cpp
    apps/desktop/midi_control_settings_page.h
    apps/desktop/controller_settings_io.cpp
    apps/desktop/streamdeck_protocol.cpp
    apps/desktop/roland_switcher_profiles.cpp
    apps/desktop/roland_switcher_profiles.h
    apps/desktop/controller_operations.h
    apps/desktop/controller_scaling.cpp
    apps/desktop/language_text.cpp apps/desktop/runtime_text.cpp)
  target_include_directories(midi-control-test PRIVATE apps/desktop)
  target_link_libraries(midi-control-test PRIVATE Qt6::Widgets Qt6::Network)
  if(WIN32)
    target_compile_definitions(midi-control-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(midi-control-test PRIVATE winmm)
  endif()
  if(MSVC)
    target_compile_options(midi-control-test PRIVATE /utf-8)
  endif()
  add_dependencies(midi-control-test release_translations)
  add_test(NAME midi-control COMMAND midi-control-test "${CMAKE_CURRENT_BINARY_DIR}/vtrpon_ja.qm" "${CMAKE_CURRENT_BINARY_DIR}/midi-settings-ja.png")
  set_tests_properties(midi-control PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")

  qt_add_executable(streamdeck-protocol-test
    tests/streamdeck_protocol_test.cpp
    apps/desktop/streamdeck_protocol.cpp
    apps/desktop/streamdeck_protocol.h)
  target_include_directories(streamdeck-protocol-test PRIVATE apps/desktop)
  target_link_libraries(streamdeck-protocol-test PRIVATE Qt6::Core)
  add_test(NAME streamdeck-protocol COMMAND streamdeck-protocol-test)

  if(WIN32)
    qt_add_executable(streamdeck-controller-test
      tests/streamdeck_controller_test.cpp
      ${VTRPON_STREAMDECK_SOURCES}
      apps/desktop/controller_settings_io.cpp
      apps/desktop/roland_switcher_profiles.cpp
      apps/desktop/roland_switcher_profiles.h
      apps/desktop/controller_scaling.cpp
      apps/desktop/settings_style.cpp
      apps/desktop/language_text.cpp apps/desktop/runtime_text.cpp)
    target_include_directories(streamdeck-controller-test PRIVATE apps/desktop)
    target_compile_definitions(streamdeck-controller-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(streamdeck-controller-test PRIVATE Qt6::Widgets Qt6::Network hid setupapi)
    if(MSVC)
      target_compile_options(streamdeck-controller-test PRIVATE /utf-8)
    endif()
    qt_add_resources(streamdeck-controller-test "streamdeck_test_styles"
      PREFIX "/vtrpon"
      FILES ${VTRPON_STYLE_RESOURCES})
    add_test(NAME streamdeck-controller COMMAND streamdeck-controller-test)
    set_tests_properties(streamdeck-controller PROPERTIES TIMEOUT 60
      ENVIRONMENT "QT_QPA_PLATFORM=windows")
  endif()

  qt_add_executable(application-log-test
    tests/application_log_test.cpp
    apps/desktop/controller_operations.h
    apps/desktop/application_log.cpp
    apps/desktop/log_viewer.cpp
    apps/desktop/language_text.cpp apps/desktop/runtime_text.cpp
    apps/desktop/language_manager.cpp)
  target_include_directories(application-log-test PRIVATE apps/desktop)
  target_link_libraries(application-log-test PRIVATE Qt6::Widgets PkgConfig::GSTREAMER)
  if(MSVC)
    target_link_libraries(application-log-test PRIVATE delayimp)
    target_link_options(application-log-test PRIVATE
      /DELAYLOAD:gstreamer-1.0-0.dll
      /DELAYLOAD:glib-2.0-0.dll
      /DELAYLOAD:gobject-2.0-0.dll)
  endif()
  add_test(NAME application-log COMMAND application-log-test)

  find_package(Qt6 6.8 REQUIRED COMPONENTS Test)
  qt_add_executable(numpad-entry-test
    tests/numpad_entry_test.cpp
    apps/desktop/controller_numpad_entry.h
    apps/desktop/controller_operations.h
    apps/desktop/controller_scaling.cpp
    apps/desktop/language_text.cpp apps/desktop/runtime_text.cpp
    apps/desktop/user_info.cpp
    apps/desktop/user_info.h)
  target_include_directories(numpad-entry-test PRIVATE apps/desktop)
  target_link_libraries(numpad-entry-test PRIVATE Qt6::Widgets Qt6::Test)
  add_dependencies(numpad-entry-test release_translations)
  add_test(NAME numpad-entry COMMAND numpad-entry-test "${CMAKE_CURRENT_BINARY_DIR}/vtrpon_ja.qm")

  qt_add_executable(controller-operations-test
    tests/controller_operations_test.cpp
    apps/desktop/controller_operations.h)
  target_include_directories(controller-operations-test PRIVATE apps/desktop)
  target_link_libraries(controller-operations-test PRIVATE Qt6::Core)
  add_test(NAME controller-operations COMMAND controller-operations-test)

  qt_add_executable(macro-runner-test
    tests/macro_runner_test.cpp
    apps/desktop/macro_runner.cpp
    apps/desktop/macro_runner.h
    apps/desktop/macro_document.cpp
    apps/desktop/controller_operations.h
    apps/desktop/playlist_model.cpp
    apps/desktop/playlist_play_sequence.cpp
    apps/desktop/playlist_media_availability.cpp
    apps/desktop/playlist_model.h)
  target_include_directories(macro-runner-test PRIVATE apps/desktop)
  target_link_libraries(macro-runner-test PRIVATE Qt6::Core)
  if(MSVC)
    target_compile_options(macro-runner-test PRIVATE /utf-8)
  endif()
  add_test(NAME macro-runner COMMAND macro-runner-test)

  qt_add_executable(macro-editor-window-test
    tests/macro_editor_window_test.cpp
    apps/desktop/controller_scaling.cpp
    apps/desktop/macro_editor_window.cpp
    apps/desktop/macro_editor_window.h
    apps/desktop/macro_runner.cpp
    apps/desktop/macro_runner.h
    apps/desktop/macro_document.cpp
    apps/desktop/controller_operations.h
    apps/desktop/playlist_model.cpp
    apps/desktop/playlist_play_sequence.cpp
    apps/desktop/playlist_media_availability.cpp
    apps/desktop/playlist_model.h
    apps/desktop/network_time_clock.cpp
    apps/desktop/language_manager.cpp
    apps/desktop/language_text.cpp apps/desktop/runtime_text.cpp)
  target_include_directories(macro-editor-window-test PRIVATE apps/desktop)
  target_link_libraries(macro-editor-window-test PRIVATE Qt6::Widgets Qt6::Network)
  if(MSVC)
    target_compile_options(macro-editor-window-test PRIVATE /utf-8)
  endif()
  add_test(NAME macro-editor-window COMMAND macro-editor-window-test)
  set_tests_properties(macro-editor-window PROPERTIES ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QPA_PLATFORM_PLUGIN_PATH=$<TARGET_FILE_DIR:Qt6::QOffscreenIntegrationPlugin>")
  set_tests_properties(macro-runner macro-editor-window PROPERTIES TIMEOUT 30)

  qt_add_executable(playlist-item-operations-test
    tests/playlist_item_operations_test.cpp
    apps/desktop/controller_operations.h
    apps/desktop/playlist_item_operations.cpp
    apps/desktop/playlist_item_operations.h
    apps/desktop/macro_document.cpp
    apps/desktop/playlist_model.cpp
    apps/desktop/playlist_play_sequence.cpp
    apps/desktop/playlist_media_availability.cpp
    apps/desktop/playlist_model.h)
  target_include_directories(playlist-item-operations-test PRIVATE apps/desktop)
  target_link_libraries(playlist-item-operations-test PRIVATE Qt6::Core)
  add_test(NAME playlist-item-operations COMMAND playlist-item-operations-test)

  if(WIN32)
    qt_add_executable(program-playout-transition-test
      tests/controller_shortcuts_test.cpp
      apps/desktop/controller_shortcuts.cpp
      apps/desktop/controller_shortcuts.h
      apps/desktop/view_menu_controller.cpp
      apps/desktop/screen_display_name.cpp
      apps/desktop/system_load_widget.cpp
      tests/program_playout_transition_test.cpp
      tests/switcher_control_test.cpp
      tests/roland_vr50hd_lan_switcher_test.cpp
      tests/roland_switcher_trial_test.cpp
      apps/desktop/switcher_control.cpp
      apps/desktop/switcher_control.h
      apps/desktop/roland_switcher_profiles.cpp
      apps/desktop/roland_switcher_profiles.h
      apps/desktop/roland_remote_switcher.cpp
      apps/desktop/roland_remote_switcher.h
      apps/desktop/switcher_check_session.cpp
      apps/desktop/switcher_check_session.h
      apps/desktop/roland_v8hd_midi_switcher.cpp
      apps/desktop/roland_v8hd_midi_switcher.h
      apps/desktop/roland_vr50hd_lan_switcher.cpp
      apps/desktop/roland_vr50hd_lan_switcher.h
      apps/desktop/controller_operations.h
      apps/desktop/program_playout_controller.cpp
      apps/desktop/program_audio_controller.cpp
      apps/desktop/program_panel.cpp
      apps/desktop/playlist_panel.cpp
      apps/desktop/playlist_context_menu.cpp
      apps/desktop/playlist_context_menu.h
      apps/desktop/playlist_input_widgets.cpp
      apps/desktop/playlist_input_widgets.h
      apps/desktop/playlist_item_delegate.cpp
      apps/desktop/playlist_item_delegate.h
      apps/desktop/playlist_item_operations.cpp
      apps/desktop/playlist_item_operations.h
      apps/desktop/playlist_thumbnail_store.cpp
      apps/desktop/playlist_thumbnail_store.h
      apps/desktop/playlist_view_roles.h
      apps/desktop/macro_document.cpp
      apps/desktop/playlist_model.cpp
      apps/desktop/playlist_play_sequence.cpp
      apps/desktop/playlist_media_availability.cpp
      apps/desktop/playlist_item_playout_state_machine.cpp
      apps/desktop/timed_still_playout_clock.cpp
      apps/desktop/dual_deck_player.cpp
      apps/desktop/deck_source_session.cpp
      apps/desktop/dsk_playback.cpp
      apps/desktop/program_audio_output.cpp
      apps/desktop/audio_drift_follow.cpp
      apps/desktop/audio_loudness.cpp
      apps/desktop/audio_loudness.h
      apps/desktop/audio_delay.cpp
      apps/desktop/audio_effects.cpp
      apps/desktop/program_audio_bridge.cpp
      apps/desktop/audio_channel_map.cpp
      apps/desktop/audio_routing_settings.cpp
      apps/desktop/program_audio_meter.cpp
      apps/desktop/program_gpu_compositor.cpp
      apps/desktop/preview_output_overlay.cpp
      apps/desktop/audio_output_settings.cpp
      apps/desktop/audio_fader_widget.cpp
      apps/desktop/audio_level_units.cpp
      apps/desktop/source_timecode.cpp
      apps/desktop/audio_level_units.h
      apps/desktop/audio_meter_widget.cpp
      apps/desktop/range_marker_slider.cpp
      apps/desktop/controller_scaling.cpp
      apps/desktop/skins/controller_skin.cpp
      apps/desktop/language_text.cpp apps/desktop/runtime_text.cpp
      apps/desktop/user_info.cpp
      apps/desktop/network_time_clock.cpp
      apps/desktop/media_thumbnailer.cpp
      apps/desktop/media_duration_probe.cpp)
    target_include_directories(program-playout-transition-test PRIVATE apps/desktop)
    qt_add_resources(program-playout-transition-test "timer_test_styles"
      PREFIX "/vtrpon"
      FILES
        apps/desktop/skins/viddeck-flat/controller.qss
        apps/desktop/skins/viddeck-flat/check.svg
        apps/desktop/skins/viddeck-flat/chevron_down.svg)
    target_compile_definitions(program-playout-transition-test PRIVATE
      NOMINMAX WIN32_LEAN_AND_MEAN VTRPON_SWITCHER_SETTINGS_TEST_HOOK)
    target_link_libraries(program-playout-transition-test PRIVATE PkgConfig::GSTREAMER_AUDIO
      Qt6::Widgets Qt6::Network
      PkgConfig::GSTREAMER PkgConfig::GSTREAMER_APP PkgConfig::GSTREAMER_D3D11
      d3d11 d3dcompiler dwmapi dxgi gdi32 ole32 oleaut32 user32 winmm pdh psapi)
    add_test(NAME program-playout-transition COMMAND program-playout-transition-test)
    add_test(NAME switcher-control
      COMMAND program-playout-transition-test --switcher-only)
    set_tests_properties(switcher-control PROPERTIES TIMEOUT 90
      ENVIRONMENT "QT_QPA_PLATFORM=windows")
    set_tests_properties(program-playout-transition PROPERTIES
      # Includes bounded authentication/reconnect failures for the Roland profiles.
      TIMEOUT 240 ENVIRONMENT "QT_QPA_PLATFORM=windows")
    # VidDeck 1.23.1: many clips (same file repeated and different files,
    # several frame rates, 4:3, WebM, audio only) taken ON AIR, played,
    # paused, sought, crossfaded and taken OFF AIR repeatedly, then automatic
    # NEXT; memory, GPU memory, handles and threads must stay bounded.
    set(_stress_media "${CMAKE_CURRENT_SOURCE_DIR}/assets/testpatterns/media")
    add_test(NAME program-playout-stress
      COMMAND program-playout-transition-test --stress 60 24
        "${_stress_media}/AV_Sync_Check_1080p29_97_60s.mp4"
        "${_stress_media}/AV_Sync_Check_1080p23_976_60s.mp4"
        "${_stress_media}/AV_Sync_Check_1080p59_94_60s.mp4"
        "${_stress_media}/AV_Sync_Check_1080p50_60s.mp4"
        "${_stress_media}/Grid_4x3_1440x1080p30_20s.mp4"
        "${_stress_media}/Safety_Area_Pixel_Ruler_1080p30_20s.webm"
        "${_stress_media}/Test_Tone_1kHz_48kHz_24bit_20s.wav"
        "${_stress_media}/Countdown_20_to_0_1080p30_21s.mp4")
    set_tests_properties(program-playout-stress PROPERTIES
      TIMEOUT 400 ENVIRONMENT "QT_QPA_PLATFORM=windows")

    qt_add_executable(deck-source-session-test
      tests/deck_source_session_test.cpp
      apps/desktop/audio_loudness.cpp
      apps/desktop/audio_loudness.h
      apps/desktop/audio_delay.cpp
      apps/desktop/program_audio_bridge.cpp
      apps/desktop/audio_channel_map.cpp
      apps/desktop/audio_routing_settings.cpp
      apps/desktop/deck_source_session.cpp
      apps/desktop/deck_source_session.h
      apps/desktop/program_gpu_compositor.cpp
      apps/desktop/preview_output_overlay.cpp)
    target_include_directories(deck-source-session-test PRIVATE apps/desktop)
    target_compile_definitions(deck-source-session-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(deck-source-session-test PRIVATE
      Qt6::Widgets
      PkgConfig::GSTREAMER
      PkgConfig::GSTREAMER_APP
      PkgConfig::GSTREAMER_D3D11
      d3d11 d3dcompiler dwmapi dxgi gdi32 ole32 oleaut32 user32)
    add_test(NAME deck-source-session COMMAND deck-source-session-test
      "${CMAKE_CURRENT_SOURCE_DIR}/assets/testpatterns/media/Grid_4x3_1440x1080p30_20s.mp4")
    set_tests_properties(deck-source-session PROPERTIES
      TIMEOUT 60
      ENVIRONMENT "QT_QPA_PLATFORM=windows")

    # VidDeck 1.23.2: Program stall rules, the compositor frame slot / release
    # worker lock discipline, and render/frame ages with the presented media
    # position on a real compositor and deck.
    qt_add_executable(program-output-health-test
      tests/program_output_health_test.cpp
      apps/desktop/program_output_health.h
      apps/desktop/program_frame_slot.h
      apps/desktop/audio_loudness.cpp
      apps/desktop/audio_loudness.h
      apps/desktop/audio_delay.cpp
      apps/desktop/program_audio_bridge.cpp
      apps/desktop/audio_channel_map.cpp
      apps/desktop/audio_routing_settings.cpp
      apps/desktop/deck_source_session.cpp
      apps/desktop/deck_source_session.h
      apps/desktop/program_gpu_compositor.cpp
      apps/desktop/preview_output_overlay.cpp)
    target_include_directories(program-output-health-test PRIVATE apps/desktop)
    target_compile_definitions(program-output-health-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(program-output-health-test PRIVATE
      Qt6::Widgets
      PkgConfig::GSTREAMER
      PkgConfig::GSTREAMER_APP
      PkgConfig::GSTREAMER_D3D11
      d3d11 d3dcompiler dwmapi dxgi gdi32 ole32 oleaut32 user32)
    add_test(NAME program-output-health COMMAND program-output-health-test
      "${CMAKE_CURRENT_SOURCE_DIR}/assets/testpatterns/media/Grid_4x3_1440x1080p30_20s.mp4")
    set_tests_properties(program-output-health PROPERTIES
      TIMEOUT 60
      ENVIRONMENT "QT_QPA_PLATFORM=windows")

    qt_add_executable(dual-deck-player-contract-test
      tests/dual_deck_player_contract_test.cpp
      apps/desktop/audio_loudness.cpp
      apps/desktop/audio_loudness.h
      apps/desktop/audio_delay.cpp
      apps/desktop/audio_effects.cpp
      apps/desktop/program_audio_bridge.cpp
      apps/desktop/audio_channel_map.cpp
      apps/desktop/audio_routing_settings.cpp
      apps/desktop/dual_deck_player.cpp
      apps/desktop/deck_source_session.cpp
      apps/desktop/dsk_playback.cpp
      apps/desktop/program_audio_output.cpp
      apps/desktop/audio_drift_follow.cpp
      apps/desktop/program_audio_meter.cpp
      apps/desktop/audio_output_settings.cpp
      apps/desktop/audio_output_settings.h
      apps/desktop/program_gpu_compositor.cpp
      apps/desktop/preview_output_overlay.cpp)
    target_include_directories(dual-deck-player-contract-test PRIVATE apps/desktop)
    target_compile_definitions(dual-deck-player-contract-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(dual-deck-player-contract-test PRIVATE PkgConfig::GSTREAMER_AUDIO
      Qt6::Widgets
      PkgConfig::GSTREAMER
      PkgConfig::GSTREAMER_APP
      PkgConfig::GSTREAMER_D3D11
      d3d11 d3dcompiler dwmapi dxgi gdi32 ole32 oleaut32 user32)
    add_test(NAME dual-deck-player-contract COMMAND dual-deck-player-contract-test)
    set_tests_properties(dual-deck-player-contract PROPERTIES
      TIMEOUT 90
      ENVIRONMENT "QT_QPA_PLATFORM=windows")

    qt_add_executable(aux-playback-test
      tests/aux_playback_test.cpp
      apps/desktop/audio_loudness.cpp
      apps/desktop/audio_loudness.h
      apps/desktop/audio_delay.cpp
      apps/desktop/program_audio_bridge.cpp
      apps/desktop/audio_channel_map.cpp
      apps/desktop/audio_routing_settings.cpp
      apps/desktop/dsk_playback.cpp
      apps/desktop/program_gpu_compositor.cpp
      apps/desktop/preview_output_overlay.cpp)
    target_include_directories(aux-playback-test PRIVATE apps/desktop)
    target_compile_definitions(aux-playback-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(aux-playback-test PRIVATE
      Qt6::Widgets
      PkgConfig::GSTREAMER
      PkgConfig::GSTREAMER_APP
      PkgConfig::GSTREAMER_D3D11
      d3d11 d3dcompiler dwmapi dxgi user32)
    add_test(NAME aux-playback COMMAND aux-playback-test)

    # VidDeck 1.25: OUT 2 / OUT 3 deck pipeline (NDI target, no window).
    qt_add_executable(aux-output-deck-test
      tests/aux_output_deck_test.cpp
      apps/desktop/aux_output_deck.cpp
      apps/desktop/audio_drift_follow.cpp
      apps/desktop/keystone.cpp
      apps/desktop/multi_output_settings.cpp
      apps/desktop/gpu_configuration.cpp
      apps/desktop/audio_channel_map.cpp
      apps/desktop/audio_routing_settings.cpp
      apps/desktop/language_text.cpp
      apps/desktop/runtime_text.cpp
      apps/desktop/gui_stall_watchdog.cpp)
    target_include_directories(aux-output-deck-test PRIVATE apps/desktop)
    target_compile_definitions(aux-output-deck-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(aux-output-deck-test PRIVATE PkgConfig::GSTREAMER_AUDIO
      Qt6::Widgets PkgConfig::GSTREAMER PkgConfig::GSTREAMER_APP dbghelp)
    add_test(NAME aux-output-deck COMMAND aux-output-deck-test)
    set_tests_properties(aux-output-deck PROPERTIES TIMEOUT 90 ENVIRONMENT "QT_QPA_PLATFORM=windows")
    set_tests_properties(aux-playback PROPERTIES
      TIMEOUT 60
      ENVIRONMENT "QT_QPA_PLATFORM=windows")

    qt_add_executable(edit-pfl-audio-test
      tests/edit_pfl_audio_test.cpp
      apps/desktop/audio_loudness.cpp
      apps/desktop/audio_loudness.h
      apps/desktop/audio_delay.cpp
      apps/desktop/audio_effects.cpp
      apps/desktop/edit_player.cpp
      apps/desktop/audio_channel_map.cpp
      apps/desktop/audio_routing_settings.cpp
      apps/desktop/edit_player.h
      apps/desktop/edit_pfl_output.cpp
      apps/desktop/edit_pfl_output.h
      apps/desktop/audio_output_settings.cpp
      apps/desktop/audio_output_settings.h
      apps/desktop/language_text.cpp apps/desktop/runtime_text.cpp)
    target_include_directories(edit-pfl-audio-test PRIVATE apps/desktop)
    target_compile_definitions(edit-pfl-audio-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(edit-pfl-audio-test PRIVATE Qt6::Widgets PkgConfig::GSTREAMER)
    add_dependencies(edit-pfl-audio-test viddeck-pfl-output)
    add_test(NAME edit-pfl-audio COMMAND edit-pfl-audio-test)
    set_tests_properties(edit-pfl-audio PROPERTIES TIMEOUT 30)
  endif()
  qt_add_executable(language-catalog-test
    tests/language_catalog_test.cpp
    apps/desktop/language_text.cpp apps/desktop/runtime_text.cpp
    apps/desktop/language_text.h)

  target_include_directories(language-catalog-test PRIVATE
    apps/desktop)
  target_link_libraries(language-catalog-test PRIVATE
    Qt6::Core)
  add_dependencies(language-catalog-test release_translations)

  add_test(NAME language-catalog
    COMMAND language-catalog-test
      "${CMAKE_CURRENT_BINARY_DIR}/vtrpon_en.qm"
      "${CMAKE_CURRENT_BINARY_DIR}/vtrpon_ja.qm")

  qt_add_executable(playlist-item-playout-state-machine-test
    tests/playlist_item_playout_state_machine_test.cpp
    apps/desktop/playlist_item.h
    apps/desktop/playlist_item_playout_state_machine.cpp
    apps/desktop/playlist_item_playout_state_machine.h
    apps/desktop/macro_document.cpp
    apps/desktop/playlist_model.cpp
    apps/desktop/playlist_play_sequence.cpp
    apps/desktop/playlist_media_availability.cpp
    apps/desktop/playlist_model.h)

  target_include_directories(playlist-item-playout-state-machine-test PRIVATE
    apps/desktop)
  target_link_libraries(playlist-item-playout-state-machine-test PRIVATE
    Qt6::Core)

  add_test(NAME playlist-item-playout-state-machine
    COMMAND playlist-item-playout-state-machine-test)

  qt_add_executable(timed-still-playout-clock-test
    tests/timed_still_playout_clock_test.cpp
    apps/desktop/playlist_item.h
    apps/desktop/playlist_item_playout_state_machine.cpp
    apps/desktop/playlist_item_playout_state_machine.h
    apps/desktop/macro_document.cpp
    apps/desktop/playlist_model.cpp
    apps/desktop/playlist_play_sequence.cpp
    apps/desktop/playlist_media_availability.cpp
    apps/desktop/playlist_model.h
    apps/desktop/timed_still_playout_clock.cpp
    apps/desktop/timed_still_playout_clock.h)

  target_include_directories(timed-still-playout-clock-test PRIVATE
    apps/desktop)
  target_link_libraries(timed-still-playout-clock-test PRIVATE
    Qt6::Core)

  add_test(NAME timed-still-playout-clock
    COMMAND timed-still-playout-clock-test)

  qt_add_executable(network-time-clock-test
    tests/network_time_clock_test.cpp
    apps/desktop/network_time_clock.cpp
    apps/desktop/network_time_clock.h)

  target_include_directories(network-time-clock-test PRIVATE
    apps/desktop)
  target_link_libraries(network-time-clock-test PRIVATE
    Qt6::Core
    Qt6::Network)

  add_test(NAME network-time-clock
    COMMAND network-time-clock-test)

  qt_add_executable(background-io-queue-test
    tests/background_io_queue_test.cpp
    apps/desktop/application_shutdown_deadline.cpp
    apps/desktop/playlist_document_io.cpp
    apps/desktop/macro_document.cpp
    apps/desktop/playlist_model.cpp
    apps/desktop/playlist_play_sequence.cpp
    apps/desktop/playlist_media_availability.cpp)
  target_include_directories(background-io-queue-test PRIVATE apps/desktop)
  target_link_libraries(background-io-queue-test PRIVATE Qt6::Core)
  add_test(NAME background-io-queue COMMAND background-io-queue-test)
  set_tests_properties(background-io-queue PROPERTIES TIMEOUT 10)

  qt_add_executable(device-monitor-worker-test tests/device_monitor_worker_test.cpp)
  target_include_directories(device-monitor-worker-test PRIVATE apps/desktop)
  target_link_libraries(device-monitor-worker-test PRIVATE Qt6::Core PkgConfig::GSTREAMER)
  add_test(NAME device-monitor-worker COMMAND device-monitor-worker-test)
  set_tests_properties(device-monitor-worker PROPERTIES TIMEOUT 10)
  if(MSVC)
    target_compile_options(background-io-queue-test PRIVATE /utf-8)
    target_compile_options(device-monitor-worker-test PRIVATE /utf-8)
  endif()

  qt_add_executable(playlist-document-io-test
    tests/playlist_document_io_test.cpp
    apps/desktop/playlist_document_io.cpp
    apps/desktop/playlist_document_io.h
    apps/desktop/playlist_item.h
    apps/desktop/macro_document.cpp
    apps/desktop/playlist_model.cpp
    apps/desktop/playlist_play_sequence.cpp
    apps/desktop/playlist_media_availability.cpp
    apps/desktop/playlist_model.h)

  target_include_directories(playlist-document-io-test PRIVATE
    apps/desktop)
  target_link_libraries(playlist-document-io-test PRIVATE
    Qt6::Core)

  add_test(NAME playlist-document-io
    COMMAND playlist-document-io-test)

  # VidDeck 1.25: MULTI row timeline and its project keys.
  qt_add_executable(multi-row-timeline-test
    tests/multi_row_timeline_test.cpp
    apps/desktop/multi_row_timeline.h
    apps/desktop/playlist_document_io.cpp
    apps/desktop/macro_document.cpp
    apps/desktop/playlist_model.cpp
    apps/desktop/playlist_play_sequence.cpp
    apps/desktop/playlist_media_availability.cpp)
  target_include_directories(multi-row-timeline-test PRIVATE apps/desktop)
  target_link_libraries(multi-row-timeline-test PRIVATE Qt6::Core)
  add_test(NAME multi-row-timeline COMMAND multi-row-timeline-test)

  qt_add_executable(output-keystone-test
    tests/output_keystone_test.cpp
    apps/desktop/output_keystone_d3d11.h
    apps/desktop/preview_output_d3d11.h
    apps/desktop/preview_output_overlay.cpp
    apps/desktop/keystone.cpp)
  target_include_directories(output-keystone-test PRIVATE apps/desktop)
  target_link_libraries(output-keystone-test PRIVATE Qt6::Core Qt6::Gui d3d11 d3dcompiler)
  add_test(NAME output-keystone COMMAND output-keystone-test)

  qt_add_executable(media-import-queue-test
    tests/media_import_queue_test.cpp
    apps/desktop/media_import_queue.cpp
    apps/desktop/media_import_queue.h
    apps/desktop/media_duration_probe.cpp
    apps/desktop/macro_document.cpp
    apps/desktop/playlist_model.cpp
    apps/desktop/playlist_play_sequence.cpp
    apps/desktop/playlist_media_availability.cpp
    apps/desktop/playlist_model.h
    apps/desktop/playlist_item_playout_state_machine.cpp)
  target_include_directories(media-import-queue-test PRIVATE apps/desktop)
  target_link_libraries(media-import-queue-test PRIVATE Qt6::Core PkgConfig::GSTREAMER)
  add_test(NAME media-import-queue COMMAND media-import-queue-test)

  qt_add_executable(media-thumbnailer-test
    tests/media_thumbnailer_test.cpp
    apps/desktop/media_duration_probe.cpp
    apps/desktop/media_duration_probe.h
    apps/desktop/media_thumbnailer.cpp
    apps/desktop/media_thumbnailer.h
    apps/desktop/playlist_item.h)

  target_include_directories(media-thumbnailer-test PRIVATE
    apps/desktop)
  target_link_libraries(media-thumbnailer-test PRIVATE
    Qt6::Gui
    PkgConfig::GSTREAMER
    PkgConfig::GSTREAMER_APP)

  add_test(NAME media-thumbnailer
    COMMAND media-thumbnailer-test)
  if(WIN32)
    set_tests_properties(media-thumbnailer PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=windows")
  else()
    set_tests_properties(media-thumbnailer PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  endif()

  qt_add_executable(playlist-panel-drag-drop-test
    ${VTRPON_STREAMDECK_SOURCES}
    apps/desktop/sync_crypto.cpp
    apps/desktop/sync_settings.cpp
    apps/desktop/sync_settings_page.cpp
    apps/desktop/sync_settings_page.h
    apps/desktop/sync_wire.cpp
    apps/desktop/controller_window_scaling.cpp
    apps/desktop/controller_window_scaling.h
    apps/desktop/controller_operations.h
    tests/playlist_panel_drag_drop_test.cpp
    apps/desktop/view_menu_controller.cpp
    apps/desktop/screen_display_name.cpp
    apps/desktop/view_menu_controller.h
    apps/desktop/controller_scaling.cpp
    apps/desktop/controller_scaling.h
    apps/desktop/audio_output_settings.cpp
    apps/desktop/audio_output_settings.h
    apps/desktop/midi_control_input.cpp
    apps/desktop/midi_control_input.h
    apps/desktop/midi_control_settings_page.cpp
    apps/desktop/midi_control_settings_page.h
    apps/desktop/audio_level_units.cpp
    apps/desktop/source_timecode.cpp
    apps/desktop/audio_level_units.h
    apps/desktop/controller_settings_dialog.cpp
    apps/desktop/ndi_outputs.cpp
    apps/desktop/ndi_outputs.h
    apps/desktop/addon_management_page.cpp
    apps/desktop/addon_management_page.h
    apps/desktop/controller_settings_io.cpp
    apps/desktop/controller_settings_io.h
    apps/desktop/controller_settings_dialog.h
    apps/desktop/switcher_check_window.cpp
    apps/desktop/switcher_check_window.h
    apps/desktop/settings_style.cpp
    apps/desktop/settings_style.h
    apps/desktop/language_manager.cpp
    apps/desktop/language_manager.h
    apps/desktop/media_thumbnailer.cpp
    apps/desktop/media_thumbnailer.h
    apps/desktop/network_time_clock.cpp
    apps/desktop/network_time_clock.h
    apps/desktop/playlist_item.h
    apps/desktop/macro_document.cpp
    apps/desktop/playlist_model.cpp
    apps/desktop/playlist_play_sequence.cpp
    apps/desktop/playlist_media_availability.cpp
    apps/desktop/playlist_model.h
    apps/desktop/playlist_panel.cpp
    apps/desktop/playlist_context_menu.cpp
    apps/desktop/playlist_context_menu.h
    apps/desktop/playlist_input_widgets.cpp
    apps/desktop/playlist_input_widgets.h
    apps/desktop/playlist_item_delegate.cpp
    apps/desktop/playlist_item_delegate.h
    apps/desktop/playlist_item_operations.cpp
    apps/desktop/playlist_item_operations.h
    apps/desktop/playlist_thumbnail_store.cpp
    apps/desktop/playlist_thumbnail_store.h
    apps/desktop/playlist_view_roles.h
    apps/desktop/playlist_panel.h
    apps/desktop/roland_v8hd_midi_switcher.cpp
    apps/desktop/roland_v8hd_midi_switcher.h
    apps/desktop/roland_vr50hd_lan_switcher.cpp
    apps/desktop/roland_vr50hd_lan_switcher.h
    apps/desktop/switcher_control.cpp
    apps/desktop/switcher_control.h
    apps/desktop/roland_switcher_profiles.cpp
    apps/desktop/roland_switcher_profiles.h
    apps/desktop/roland_remote_switcher.cpp
    apps/desktop/roland_remote_switcher.h
    apps/desktop/switcher_check_session.cpp
    apps/desktop/switcher_check_session.h
    apps/desktop/language_text.cpp apps/desktop/runtime_text.cpp
    apps/desktop/language_text.h
    apps/desktop/skins/controller_skin.cpp
    apps/desktop/skins/controller_skin.h
    apps/desktop/user_info.cpp
    apps/desktop/user_info.h)

  target_include_directories(playlist-panel-drag-drop-test PRIVATE
    apps/desktop)
  target_link_libraries(playlist-panel-drag-drop-test PRIVATE
    vtrpon-addon-package
    Qt6::Network
    Qt6::Widgets
    PkgConfig::GSTREAMER
    PkgConfig::GSTREAMER_APP)
  if(WIN32)
    target_compile_definitions(playlist-panel-drag-drop-test PRIVATE
      NOMINMAX WIN32_LEAN_AND_MEAN VTRPON_SWITCHER_SETTINGS_TEST_HOOK)
    target_link_libraries(playlist-panel-drag-drop-test PRIVATE winmm bcrypt crypt32 hid setupapi)
  endif()
  add_dependencies(playlist-panel-drag-drop-test release_translations)
  qt_add_resources(playlist-panel-drag-drop-test "settings_test_styles"
    PREFIX "/vtrpon"
    FILES ${VTRPON_STYLE_RESOURCES})

  add_test(NAME playlist-panel-drag-drop
    COMMAND playlist-panel-drag-drop-test)
  if(WIN32)
    set_tests_properties(playlist-panel-drag-drop PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=windows")
  else()
    set_tests_properties(playlist-panel-drag-drop PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  endif()

  qt_add_executable(edit-panel-duration-control-test
    apps/desktop/preview_guides.cpp
    apps/desktop/midi_control_input.cpp
    apps/desktop/midi_control_input.h
    apps/desktop/controller_window_scaling.cpp
    apps/desktop/controller_window_scaling.h
    apps/desktop/controller_operations.h
    tests/edit_panel_duration_control_test.cpp
    apps/desktop/audio_fader_widget.cpp
    apps/desktop/audio_fader_widget.h
    apps/desktop/audio_level_units.cpp
    apps/desktop/source_timecode.cpp
    apps/desktop/audio_level_units.h
    apps/desktop/audio_meter_widget.cpp
    apps/desktop/audio_meter_widget.h
    apps/desktop/controller_scaling.cpp
    apps/desktop/controller_scaling.h
    apps/desktop/audio_waveform_widget.cpp
    apps/desktop/audio_waveform_widget.h
    apps/desktop/edit_panel.cpp
    apps/desktop/edit_panel.h
    apps/desktop/language_text.cpp apps/desktop/runtime_text.cpp
    apps/desktop/language_text.h
    apps/desktop/program_panel.cpp
    apps/desktop/program_panel.h
    apps/desktop/range_marker_slider.cpp
    apps/desktop/range_marker_slider.h
    apps/desktop/skins/controller_skin.cpp
    apps/desktop/skins/controller_skin.h
    apps/desktop/user_info.cpp
    apps/desktop/user_info.h)

  target_include_directories(edit-panel-duration-control-test PRIVATE
    apps/desktop)
  target_link_libraries(edit-panel-duration-control-test PRIVATE
    Qt6::Widgets
    PkgConfig::GSTREAMER
    PkgConfig::GSTREAMER_APP)
  if(WIN32)
    target_compile_definitions(edit-panel-duration-control-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(edit-panel-duration-control-test PRIVATE winmm)
  endif()
  add_test(NAME midi-master-control COMMAND edit-panel-duration-control-test --midi-master-only)
  qt_add_executable(project-store-test
    tests/project_store_test.cpp
    apps/desktop/project_store.cpp
    apps/desktop/project_store.h
    apps/desktop/controller_scaling.cpp
    apps/desktop/controller_scaling.h
    apps/desktop/language_text.cpp apps/desktop/runtime_text.cpp
    apps/desktop/language_text.h)
  target_include_directories(project-store-test PRIVATE apps/desktop)
  target_compile_options(project-store-test PRIVATE /utf-8)
  target_link_libraries(project-store-test PRIVATE Qt6::Widgets)
  add_test(NAME project-store COMMAND project-store-test)
  set_tests_properties(project-store PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")

  add_executable(audio-loudness-test
    tests/audio_loudness_test.cpp
    apps/desktop/audio_loudness.cpp
    apps/desktop/audio_loudness.h)
  target_include_directories(audio-loudness-test PRIVATE apps/desktop)
  target_link_libraries(audio-loudness-test PRIVATE PkgConfig::GSTREAMER PkgConfig::GSTREAMER_AUDIO)
  add_test(NAME audio-loudness COMMAND audio-loudness-test)

  qt_add_executable(audio-channel-map-test
    tests/audio_channel_map_test.cpp
    apps/desktop/audio_channel_map.cpp
    apps/desktop/audio_channel_map.h
    apps/desktop/audio_routing_settings.cpp
    apps/desktop/audio_routing_settings.h)
  target_include_directories(audio-channel-map-test PRIVATE apps/desktop)
  target_compile_options(audio-channel-map-test PRIVATE /utf-8)
  target_link_libraries(audio-channel-map-test PRIVATE Qt6::Core PkgConfig::GSTREAMER PkgConfig::GSTREAMER_APP)
  add_test(NAME audio-channel-map COMMAND audio-channel-map-test)

  qt_add_executable(keystone-test
    tests/keystone_test.cpp
    apps/desktop/keystone.cpp
    apps/desktop/keystone.h)
  target_include_directories(keystone-test PRIVATE apps/desktop)
  target_link_libraries(keystone-test PRIVATE Qt6::Core)
  add_test(NAME keystone COMMAND keystone-test)

  qt_add_executable(source-timecode-test
    tests/source_timecode_test.cpp
    apps/desktop/source_timecode.cpp
    apps/desktop/source_timecode.h)
  target_include_directories(source-timecode-test PRIVATE apps/desktop)
  target_compile_options(source-timecode-test PRIVATE /utf-8)
  target_link_libraries(source-timecode-test PRIVATE Qt6::Core PkgConfig::GSTREAMER)
  add_test(NAME source-timecode COMMAND source-timecode-test)

  qt_add_executable(audio-waveform-test
    tests/audio_waveform_test.cpp
    apps/desktop/audio_waveform_widget.cpp
    apps/desktop/audio_waveform_widget.h
    apps/desktop/controller_scaling.cpp
    apps/desktop/controller_scaling.h)
  target_include_directories(audio-waveform-test PRIVATE apps/desktop)
  target_compile_options(audio-waveform-test PRIVATE /utf-8)
  target_link_libraries(audio-waveform-test PRIVATE
    Qt6::Widgets PkgConfig::GSTREAMER PkgConfig::GSTREAMER_APP)
  add_test(NAME audio-waveform COMMAND audio-waveform-test
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/testpatterns/media/Audio_Stereo_Check_1kHz_1080p30_180s.mp4")
  set_tests_properties(audio-waveform PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")

  set_tests_properties(midi-master-control PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
  add_dependencies(edit-panel-duration-control-test release_translations)

  if(CMAKE_CONFIGURATION_TYPES)
    # Widget tests load QM files beside the executable. Multi-config builds
    # generate them in the build root; refresh the active runtime directory
    # every build, including translation-only changes.
    add_custom_target(vtrpon-test-translations
      COMMAND "${CMAKE_COMMAND}" -E make_directory
        "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>"
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${CMAKE_CURRENT_BINARY_DIR}/vtrpon_en.qm"
        "${CMAKE_CURRENT_BINARY_DIR}/vtrpon_ja.qm"
        "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>"
      VERBATIM)
    add_dependencies(vtrpon-test-translations release_translations)
    add_dependencies(playlist-panel-drag-drop-test vtrpon-test-translations)
    add_dependencies(edit-panel-duration-control-test vtrpon-test-translations)
  endif()

  add_test(NAME edit-panel-duration-control
    COMMAND edit-panel-duration-control-test
      "${CMAKE_CURRENT_SOURCE_DIR}/apps/desktop/skins/viddeck-flat/controller.qss")
  if(WIN32)
    set_tests_properties(edit-panel-duration-control PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=windows")
  else()
    set_tests_properties(edit-panel-duration-control PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  endif()

  if(WIN32)
    qt_add_executable(image-add-contract-test
      tests/image_add_contract_test.cpp
      apps/desktop/controller_scaling.cpp
      apps/desktop/controller_scaling.h
      apps/desktop/image_add_dialog.cpp
      apps/desktop/image_add_dialog.h
      apps/desktop/image_add_registration.cpp
      apps/desktop/image_add_registration.h
      apps/desktop/language_text.cpp apps/desktop/runtime_text.cpp
      apps/desktop/language_text.h
      apps/desktop/playlist_item.h)

    target_include_directories(image-add-contract-test PRIVATE
      apps/desktop)
    target_compile_definitions(image-add-contract-test PRIVATE
      NOMINMAX
      WIN32_LEAN_AND_MEAN)
    target_link_libraries(image-add-contract-test PRIVATE
      Qt6::Widgets)

    add_test(NAME image-add-contract
      COMMAND image-add-contract-test)
    set_tests_properties(image-add-contract
      PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=windows")
  endif()
endif()

if(MSVC)
  list(GET GSTREAMER_LIBRARY_DIRS 0 GSTREAMER_LIBRARY_DIR)
  get_filename_component(GSTREAMER_RUNTIME_ROOT "${GSTREAMER_LIBRARY_DIR}" DIRECTORY)

  target_compile_definitions(vtr-pon PRIVATE
    VTRPON_GSTREAMER_BIN_DIR=L\"${GSTREAMER_RUNTIME_ROOT}/bin\")
  target_link_libraries(vtr-pon PRIVATE delayimp)
  target_link_options(vtr-pon PRIVATE
    /DELAYLOAD:gstbase-1.0-0.dll
    /DELAYLOAD:gstvideo-1.0-0.dll
    /DELAYLOAD:gstreamer-1.0-0.dll
    /DELAYLOAD:gobject-2.0-0.dll
    /DELAYLOAD:glib-2.0-0.dll
    /DELAYLOAD:gstapp-1.0-0.dll
    /DELAYLOAD:gstaudio-1.0-0.dll
    /DELAYLOAD:gstd3d11-1.0-0.dll
    /DELAYLOAD:gstpbutils-1.0-0.dll)
  target_compile_options(vtr-pon PRIVATE /utf-8)
  if(BUILD_TESTING)
    set_tests_properties(program-audio-output program-audio-meter program-audio-bridge
      deck-source-session dual-deck-player-contract aux-playback program-playout-transition
      media-thumbnailer media-import-queue playlist-panel-drag-drop
      PROPERTIES
      ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:${GSTREAMER_RUNTIME_ROOT}/bin")
    target_compile_options(language-catalog-test PRIVATE /utf-8)
    target_compile_options(program-playout-transition-test PRIVATE /utf-8)
    target_compile_options(playlist-document-io-test PRIVATE /utf-8)
    target_compile_options(media-thumbnailer-test PRIVATE /utf-8)
    target_compile_options(media-import-queue-test PRIVATE /utf-8)
    target_compile_options(playlist-panel-drag-drop-test PRIVATE /utf-8)
    target_compile_options(edit-panel-duration-control-test PRIVATE /utf-8)
    target_compile_options(image-add-contract-test PRIVATE /utf-8)
  endif()
endif()

if(WIN32)
  add_custom_command(TARGET vtr-pon POST_BUILD
    COMMAND "$<TARGET_FILE:Qt6::windeployqt>"
      --no-translations
      "$<TARGET_FILE:vtr-pon>"
    COMMENT "Deploying Qt runtime dependencies"
    VERBATIM)
  if(BUILD_TESTING)
    add_custom_command(TARGET image-add-contract-test POST_BUILD
      COMMAND "$<TARGET_FILE:Qt6::windeployqt>"
        --no-translations
        "$<TARGET_FILE:image-add-contract-test>"
      COMMENT "Deploying image contract-test Qt runtime dependencies"
      VERBATIM)
  endif()
endif()

# The settings UI and all users of the compositor share the startup GPU policy.
foreach(gpu_consumer IN ITEMS
    vtr-pon program-playout-transition-test deck-source-session-test
    dual-deck-player-contract-test aux-playback-test playlist-panel-drag-drop-test
    program-output-health-test)
  if(TARGET ${gpu_consumer})
    target_link_libraries(${gpu_consumer} PRIVATE vtrpon-gpu-configuration)
  endif()
endforeach()
# Decoding pipelines share the interlaced decoder guard (gpu_configuration).
foreach(decode_consumer IN ITEMS
    edit-pfl-audio-test media-thumbnailer-test)
  if(TARGET ${decode_consumer})
    target_link_libraries(${decode_consumer} PRIVATE vtrpon-gpu-configuration)
  endif()
endforeach()
if(WIN32 AND BUILD_TESTING)
  set_tests_properties(gpu-configuration PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${GSTREAMER_RUNTIME_ROOT}/bin")
endif()

# The host bridge contains no vendor headers or libraries. All media consumers
# use the same bounded publication and receive services.
qt_add_library(vtrpon-network-video STATIC
  apps/desktop/network_video.cpp
  apps/desktop/network_video.h
  apps/desktop/network_video_output.cpp
  apps/desktop/network_video_source.h
  apps/desktop/network_video_addon_api.h)
target_link_libraries(vtrpon-network-video PRIVATE
  Qt6::Core PkgConfig::GSTREAMER PkgConfig::GSTREAMER_APP)
target_compile_definitions(vtrpon-network-video PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
if(WIN32)
  target_link_libraries(vtrpon-network-video PRIVATE d3d11)
endif()
if(MSVC)
  target_compile_options(vtrpon-network-video PRIVATE /utf-8)
endif()
foreach(network_video_consumer IN ITEMS
    vtr-pon program-playout-transition-test deck-source-session-test
    dual-deck-player-contract-test aux-playback-test playlist-panel-drag-drop-test
    program-audio-output-test program-audio-bridge-test program-compositor-isolation-test
    program-output-health-test)
  if(TARGET ${network_video_consumer})
    target_link_libraries(${network_video_consumer} PRIVATE vtrpon-network-video)
  endif()
endforeach()
if(BUILD_TESTING)
  # VidDeck 1.38.1: preview NDI source end to end (skips without the add-on).
  qt_add_executable(network-video-preview-test tests/network_video_preview_test.cpp)
  target_include_directories(network-video-preview-test PRIVATE apps/desktop)
  target_link_libraries(network-video-preview-test PRIVATE
    vtrpon-network-video Qt6::Core PkgConfig::GSTREAMER PkgConfig::GSTREAMER_APP d3d11)
  target_compile_definitions(network-video-preview-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  if(MSVC)
    target_compile_options(network-video-preview-test PRIVATE /utf-8)
  endif()
  add_test(NAME network-video-preview COMMAND network-video-preview-test)
  set_tests_properties(network-video-preview PROPERTIES TIMEOUT 90)
endif()
if(VTRPON_BUILD_NETWORK_VIDEO_ADDON)
  add_subdirectory(addons/network-video)
  if(BUILD_TESTING)
    qt_add_executable(network-video-test
      tests/network_video_test.cpp)
    target_include_directories(network-video-test PRIVATE apps/desktop)
    target_link_libraries(network-video-test PRIVATE
      vtrpon-network-video Qt6::Core Qt6::Gui PkgConfig::GSTREAMER PkgConfig::GSTREAMER_APP d3d11)
    target_compile_definitions(network-video-test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    if(MSVC)
      target_compile_options(network-video-test PRIVATE /utf-8)
    endif()
    add_dependencies(network-video-test viddeck-network-video-addon)
    add_test(NAME network-video COMMAND network-video-test)
    set_tests_properties(network-video PROPERTIES TIMEOUT 90)
    if(TARGET program-compositor-isolation-test)
      add_dependencies(program-compositor-isolation-test viddeck-network-video-addon)
      add_test(NAME network-video-gpu-alpha COMMAND program-compositor-isolation-test --ndi-alpha-only)
      set_tests_properties(network-video-gpu-alpha PROPERTIES
        TIMEOUT 90 ENVIRONMENT "QT_QPA_PLATFORM=windows" RUN_SERIAL TRUE)
    endif()
  endif()
endif()

# Runtime diagnosis never shares the Controller's vendor/runtime sessions.
qt_add_executable(viddeck-addon-runtime-probe apps/desktop/addon_runtime_probe.cpp)
target_link_libraries(viddeck-addon-runtime-probe PRIVATE Qt6::Core)
viddeck_helper_version_resource(viddeck-addon-runtime-probe "VidDeck Add-on Check")
if(MSVC)
  target_compile_options(viddeck-addon-runtime-probe PRIVATE /utf-8)
endif()
add_dependencies(vtr-pon viddeck-addon-runtime-probe)
add_dependencies(vtr-pon viddeck-addon-manager)
if(WIN32)
  add_custom_command(TARGET vtr-pon POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "${VTRPON_ZLIB_RUNTIME}" "$<TARGET_FILE_DIR:vtr-pon>")
endif()
if(TARGET playlist-panel-drag-drop-test)
  add_dependencies(playlist-panel-drag-drop-test viddeck-addon-runtime-probe)
endif()
install(TARGETS viddeck-addon-runtime-probe RUNTIME DESTINATION . COMPONENT Runtime)

# VidDeck: VST plug-in support removed (no VST bridge, editor, add-on or tests).

if(WIN32 AND CMAKE_CONFIGURATION_TYPES)
  # Keep the established development launch path stable with VS/multi-config
  # builds. Only host-owned runtime files are copied; add-ons stay separate.
  add_custom_command(TARGET vtr-pon POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:vtr-pon>" "${CMAKE_BINARY_DIR}/viddeck.exe"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:viddeck-addon-manager>" "${CMAKE_BINARY_DIR}/viddeck-addon-manager.exe"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:viddeck-addon-runtime-probe>" "${CMAKE_BINARY_DIR}/viddeck-addon-runtime-probe.exe"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:viddeck-pfl-output>" "${CMAKE_BINARY_DIR}/viddeck-pfl-output.exe"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "${VTRPON_ZLIB_RUNTIME}" "${CMAKE_BINARY_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
      "$<TARGET_FILE_DIR:vtr-pon>/assets/testpatterns" "${CMAKE_BINARY_DIR}/assets/testpatterns"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
      "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" "${CMAKE_BINARY_DIR}/LICENSE"
    COMMAND "$<TARGET_FILE:Qt6::windeployqt>"
      --no-translations --dir "${CMAKE_BINARY_DIR}" "$<TARGET_FILE:vtr-pon>"
    COMMENT "Updating the fixed development runtime in the build root"
    VERBATIM)
endif()

# Protocol-only tests use the production Roland adapters without media/GPU dependencies.
if(BUILD_TESTING AND WIN32)
  add_subdirectory(tests/roland-protocol)
endif()

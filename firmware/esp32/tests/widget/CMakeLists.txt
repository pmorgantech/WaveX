# Widget tests: the real vendored LVGL, rendered to memory, asserted by pixel.
#
# The parent test suite links `mocks/lvgl.h` - a ~100-line stub with no
# lv_area_t and no draw API, written for file_browser.cpp. Anything that
# actually DRAWS cannot compile against it, which is why UI widgets had no
# coverage and why the stacked L/R waveform change shipped untested.
#
# Here we link the SAME vendored LVGL the firmware ships. Its software renderer
# draws into a plain memory buffer with no display driver, no SDL and no
# hardware, so a widget's real output can be asserted on directly.
# tools/ui_preview has rendered design previews this way since it was written;
# the only thing missing was pointing a test at it. See docs/roadmap.md.

# THE important line. Directory-level include_directories() are INHERITED by
# subdirectories, and the parent puts `mocks/` first specifically to shadow
# lvgl.h. Inheriting that here compiles LVGL against a stub with no
# LV_VERSION_CHECK, which fails in the vendored font tables with an error that
# points nowhere near the cause. Clear the inherited list and state our own.
set_property(DIRECTORY PROPERTY INCLUDE_DIRECTORIES "")

set(LVGL_HOST_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../managed_components/lvgl__lvgl)

file(GLOB widget_tests "${CMAKE_CURRENT_SOURCE_DIR}/*_test.cpp")

if(NOT widget_tests)
    return()
endif()

if(NOT EXISTS ${LVGL_HOST_DIR}/lvgl.h)
    # Managed components are fetched by the ESP-IDF build. Skipping rather than
    # failing keeps `make test` working in a tree that has never built the
    # firmware; the tests are simply absent, which ctest reports honestly.
    message(STATUS "Widget tests skipped: vendored LVGL not present at ${LVGL_HOST_DIR}")
    return()
endif()

# The host LVGL configuration is SHARED with tools/ui_preview rather than
# copied. Two lv_conf.h files would drift, and a test rendering under different
# settings from the preview - or from the device - is worth less than no test.
set(LVGL_HOST_CONF ${CMAKE_CURRENT_SOURCE_DIR}/../../../../tools/ui_preview/lv_conf.h)

if(NOT EXISTS ${LVGL_HOST_CONF})
    message(FATAL_ERROR "Widget tests need ${LVGL_HOST_CONF}; it is the shared host LVGL config")
endif()

file(GLOB_RECURSE LVGL_HOST_SOURCES ${LVGL_HOST_DIR}/src/*.c)
add_library(lvgl_host STATIC ${LVGL_HOST_SOURCES})
# SYSTEM: LVGL's headers are pulled into our C++ sources too, and the parent's
# -Wconversion fires inside lv_draw_buf.h. Third-party warnings we cannot fix
# would drown the ones we can.
target_include_directories(lvgl_host SYSTEM PUBLIC ${LVGL_HOST_DIR})
target_compile_definitions(lvgl_host PUBLIC LV_CONF_PATH="${LVGL_HOST_CONF}")
# Vendored third-party code; its warnings are not ours to fix, and the parent's
# -Wconversion would bury the build in them. -O1 because a debug-speed software
# renderer makes these tests take seconds rather than milliseconds.
target_compile_options(lvgl_host PRIVATE -w -O1)

# The navigation chrome as one unit: navigator, header tab strip, cursor chips
# (with the cursor and current Track they read), softkey bar and the shared styles
# they draw with. Anything that links one of them needs all of them.
set(WAVEX_CHROME_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/ui_navigator.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/ui_header_tabs.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/ui_cursor_chips.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/current_cursor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/current_track.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/ui_softkey_bar.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/styles/ui_styles.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/stubs/chrome_stubs.cpp)

foreach(test_source IN LISTS widget_tests)
    cmake_path(GET test_source STEM test_name)

    add_executable(${test_name}
        ${test_source}
        ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/waveform_view.cpp
    )

    target_include_directories(${test_name} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components
        # waveform_view.cpp takes its font from the type ladder like every
        # other UI source, so the theme header has to be reachable. It
        # contributes macros only - the mono tables it declares are not
        # referenced here, so nothing extra has to be linked.
        ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/styles
        ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../shared
    )

    if(test_name STREQUAL "busy_overlay_test")
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/ui_busy_overlay.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/styles/ui_theme.cpp)
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/stubs
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    if(test_name STREQUAL "encoder_strip_test")
        file(GLOB ENCODER_STRIP_FONTS ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/encoder_strip.cpp
            ${ENCODER_STRIP_FONTS})
        target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    if(test_name STREQUAL "softkey_bar_test")
        file(GLOB SOFTKEY_FONTS ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/ui_softkey_bar.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/styles/ui_styles.cpp
            ${SOFTKEY_FONTS})
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/stubs
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    if(test_name STREQUAL "header_tabs_test" OR test_name STREQUAL "mode_navigation_test")
        file(GLOB HEADER_TABS_FONTS
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        target_sources(${test_name} PRIVATE
            ${WAVEX_CHROME_SOURCES}
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/ui_tab_group.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/ui_tab_host_page.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/multi_touch_input.cpp
            ${HEADER_TABS_FONTS})
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/stubs
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    if(test_name STREQUAL "shift_touch_test")
        file(GLOB SHIFT_TOUCH_FONTS
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        target_sources(${test_name} PRIVATE
            ${WAVEX_CHROME_SOURCES}
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/multi_touch_input.cpp
            ${SHIFT_TOUCH_FONTS})
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/stubs
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    if(test_name STREQUAL "current_cursor_test")
        file(GLOB CURSOR_FONTS ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        target_sources(${test_name} PRIVATE
            ${WAVEX_CHROME_SOURCES}
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/ui_tab_group.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/ui_tab_host_page.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/multi_touch_input.cpp
            ${CURSOR_FONTS})
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/stubs
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    if(test_name STREQUAL "input_dispatcher_test")
        file(GLOB INPUT_FONTS ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        target_sources(${test_name} PRIVATE
            ${WAVEX_CHROME_SOURCES}
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/input_dispatcher.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/transport_control.cpp
            ${INPUT_FONTS})
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/stubs
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    if(test_name STREQUAL "parameter_widgets_test")
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
        file(GLOB PARAMETER_WIDGET_FONTS
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_value_tile.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_dial.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/styles/ui_styles.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/multi_touch_input.cpp
            ${PARAMETER_WIDGET_FONTS})
    endif()

    if(test_name STREQUAL "controls_test" OR test_name STREQUAL "name_sheet_test")
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
        file(GLOB CONTROL_FONTS
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_controls.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_name_sheet.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/styles/ui_styles.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/multi_touch_input.cpp
            ${CONTROL_FONTS})
    endif()

    if(test_name STREQUAL "usb_storage_page_test" OR test_name STREQUAL "scene_page_test" OR test_name STREQUAL "mixer_page_test" OR test_name STREQUAL "project_files_page_test" OR test_name STREQUAL "pattern_files_page_test" OR test_name STREQUAL "pattern_slots_page_test" OR test_name STREQUAL "song_page_test" OR test_name STREQUAL "sample_picker_page_test" OR test_name STREQUAL "bank_grid_page_test" OR test_name STREQUAL "pool_page_test" OR test_name STREQUAL "presets_page_test" OR test_name STREQUAL "preset_edit_page_test" OR test_name STREQUAL "sample_file_page_test" OR test_name STREQUAL "sample_process_page_test" OR test_name STREQUAL "sample_edit_page_test" OR test_name STREQUAL "sample_record_page_test" OR test_name STREQUAL "voice_tags_page_test" OR test_name STREQUAL "sequencer_page_test" OR test_name STREQUAL "play_page_test" OR test_name STREQUAL "playback_picker_page_test" OR test_name STREQUAL "notes_page_test")
        file(GLOB MIXER_FONTS
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        if(test_name STREQUAL "mixer_page_test")
            set(WAVEX_PAGE_SOURCE ui_mixer_page.cpp)
            # cardCreate/cardSetFocus/hintCreate: the shared v2 controls the
            # strip cards and hint line are built from.
            target_sources(${test_name} PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_controls.cpp)
        elseif(test_name STREQUAL "sample_edit_page_test")
            set(WAVEX_PAGE_SOURCE ui_sample_edit_page.cpp)
            target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui)
            # cardCreate/capsLabelCreate/toggleCreate/segmentedCreate/hintCreate:
            # the shared v2 controls the LOOP/CHANNEL/info row and hint line
            # are built from.
            target_sources(${test_name} PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/envelope_cache.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/envelope_fetcher.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/envelope_panel.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_value_tile.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_controls.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/multi_touch_input.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/current_sample.cpp)
        elseif(test_name STREQUAL "sequencer_page_test" OR test_name STREQUAL "play_page_test")
            if(test_name STREQUAL "sequencer_page_test")
                set(WAVEX_PAGE_SOURCE ui_sequencer_page.cpp)
                # hintCreate: the shared v2 hint line the sequencer page's
                # status line is built from.
                target_sources(${test_name} PRIVATE
                    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_controls.cpp)
            else()
                set(WAVEX_PAGE_SOURCE ui_play_page.cpp)
                target_sources(${test_name} PRIVATE
                    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/current_cursor.cpp
                    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/ui_tab_group.cpp
                    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/encoder_strip.cpp)
            endif()
            target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui)
            target_sources(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_value_tile.cpp)
        elseif(test_name STREQUAL "notes_page_test")
            set(WAVEX_PAGE_SOURCE ui_notes_page.cpp)
            target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui)
            target_sources(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_value_tile.cpp)
        elseif(test_name STREQUAL "voice_tags_page_test")
            set(WAVEX_PAGE_SOURCE ui_voice_tags_page.cpp)
            target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui)
            target_sources(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_value_tile.cpp)
        elseif(test_name STREQUAL "sample_record_page_test")
            set(WAVEX_PAGE_SOURCE ui_sample_record_page.cpp)
            target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui)
            target_sources(${test_name} PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_value_tile.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/current_sample.cpp)
        elseif(test_name STREQUAL "sample_process_page_test")
            set(WAVEX_PAGE_SOURCE ui_sample_process_page.cpp)
            target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui)
            target_sources(${test_name} PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_pick_list.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/current_sample.cpp)
        elseif(test_name STREQUAL "playback_picker_page_test")
            set(WAVEX_PAGE_SOURCE ui_playback_picker_page.cpp)
            target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui)
            target_sources(${test_name} PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_pick_list.cpp)
        elseif(test_name STREQUAL "sample_file_page_test")
            set(WAVEX_PAGE_SOURCE ui_sample_file_page.cpp)
            target_sources(${test_name} PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/pages/ui_sample_render_page.cpp)
            target_include_directories(${test_name} PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/stubs
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/frontend_contracts/include)
        elseif(test_name STREQUAL "bank_grid_page_test")
            set(WAVEX_PAGE_SOURCE ui_bank_grid_page.cpp)
        elseif(test_name STREQUAL "pool_page_test")
            set(WAVEX_PAGE_SOURCE ui_pool_page.cpp)
        elseif(test_name STREQUAL "presets_page_test")
            set(WAVEX_PAGE_SOURCE ui_presets_page.cpp)
        elseif(test_name STREQUAL "preset_edit_page_test")
            set(WAVEX_PAGE_SOURCE ui_preset_edit_page.cpp)
            target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui)
            # valueTileCreate and the E1-E4 strip: the tiles and encoder strip the
            # editor's fields are built from.
            target_sources(${test_name} PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_value_tile.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/encoder_strip.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/multi_touch_input.cpp)
        elseif(test_name STREQUAL "sample_picker_page_test")
            set(WAVEX_PAGE_SOURCE ui_sample_manager_page.cpp)
            # ui_sample_edit_page.h (the Edit softkey's destination) includes through here.
            target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui)
            target_sources(${test_name} PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/current_sample.cpp)
        elseif(test_name STREQUAL "usb_storage_page_test")
            set(WAVEX_PAGE_SOURCE ui_usb_storage_page.cpp)
        elseif(test_name STREQUAL "scene_page_test")
            set(WAVEX_PAGE_SOURCE ui_scene_page.cpp)
        elseif(test_name STREQUAL "song_page_test")
            set(WAVEX_PAGE_SOURCE ui_song_page.cpp)
        elseif(test_name STREQUAL "pattern_slots_page_test")
            set(WAVEX_PAGE_SOURCE ui_pattern_slots_page.cpp)
        elseif(test_name STREQUAL "pattern_files_page_test")
            set(WAVEX_PAGE_SOURCE ui_pattern_files_page.cpp)
        else()
            set(WAVEX_PAGE_SOURCE ui_project_files_page.cpp)
        endif()
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/pages/${WAVEX_PAGE_SOURCE}
            ${WAVEX_CHROME_SOURCES}
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/styles/ui_theme.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_name_sheet.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_controls.cpp
            ${MIXER_FONTS})
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/stubs
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    if(test_name STREQUAL "main_menu_page_test")
        file(GLOB MAIN_MENU_FONTS
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        # The real main menu page over mode hosts of stand-in tabs.
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/pages/ui_main_menu_page.cpp
            ${WAVEX_CHROME_SOURCES}
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/ui_tab_group.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/ui_tab_host_page.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/multi_touch_input.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/current_sample.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_controls.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/styles/ui_theme.cpp
            ${MAIN_MENU_FONTS})
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/stubs
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    if(test_name STREQUAL "samples_page_test")
        file(GLOB SAMPLES_PAGE_FONTS
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        # The Samples tab (Memory / Card toggle) over two stand-in views: the real Sample
        # Manager and card browser are stubbed in the test, so only the toggle and the
        # forwarding of the page contract are under test.
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/pages/ui_samples_page.cpp
            ${WAVEX_CHROME_SOURCES}
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/styles/ui_theme.cpp
            ${SAMPLES_PAGE_FONTS})
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/stubs
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/frontend_contracts/include
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    if(test_name STREQUAL "track_page_test")
        file(GLOB TRACK_PAGE_FONTS
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        # cardCreate/cardSetFocus/capsLabelCreate/badgeCreate/stepperCreate/
        # toggleCreate/hintCreate (ui_controls.cpp) and valueTileCreate
        # (ui_value_tile.cpp): the shared v2 controls the 16-card grid and the
        # MIDI/LEVEL/PAN/MUTE detail row are built from. multi_touch_input.cpp
        # provides the host indev the value-tile drag handlers read via
        # lv_indev_active().
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/pages/ui_track_page.cpp
            ${WAVEX_CHROME_SOURCES}
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/styles/ui_theme.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_controls.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_value_tile.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/multi_touch_input.cpp
            ${TRACK_PAGE_FONTS})
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui
            ${CMAKE_CURRENT_SOURCE_DIR}/stubs
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    if(test_name STREQUAL "voice_page_test")
        file(GLOB VOICE_PAGE_FONTS
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        # The Voice editor page and the shared widgets it builds its stages from.
        # The pages it pushes (browser, key map, ...) are stubbed by the test.
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/pages/ui_voice_page.cpp
            ${WAVEX_CHROME_SOURCES}
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/styles/ui_theme.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/ui_tab_group.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/encoder_strip.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_controls.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_dial.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_value_tile.cpp
            ${VOICE_PAGE_FONTS})
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui
            ${CMAKE_CURRENT_SOURCE_DIR}/stubs
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/frontend_contracts/include
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    if(test_name STREQUAL "allocation_page_test")
        file(GLOB ALLOCATION_PAGE_FONTS
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        # cardCreate/cardSetFocus/capsLabelCreate/badgeCreate/segmentedCreate/
        # cycleCreate/hintCreate (ui_controls.cpp): the shared v2 controls the
        # four polyphony cards and the hint line are built from.
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/pages/ui_allocation_page.cpp
            ${WAVEX_CHROME_SOURCES}
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/current_cursor.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/styles/ui_theme.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_controls.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/multi_touch_input.cpp
            ${ALLOCATION_PAGE_FONTS})
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui
            ${CMAKE_CURRENT_SOURCE_DIR}/stubs
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    if(test_name STREQUAL "global_lfo_page_test")
        file(GLOB GLOBAL_LFO_PAGE_FONTS
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        # cardCreate/badgeCreate/segmentedCreate/toggleCreate/hintCreate
        # (ui_controls.cpp) and valueTileCreate (ui_value_tile.cpp): the WAVE/
        # SYNC/RESTART cards, the RATE tile and the hint line are built from.
        # multi_touch_input.cpp provides the host indev the RATE tile's drag
        # handler reads via lv_indev_active().
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/pages/ui_global_lfo_page.cpp
            ${WAVEX_CHROME_SOURCES}
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/styles/ui_theme.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_controls.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_value_tile.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/multi_touch_input.cpp
            ${GLOBAL_LFO_PAGE_FONTS})
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui
            ${CMAKE_CURRENT_SOURCE_DIR}/stubs
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    if(test_name STREQUAL "settings_page_test")
        file(GLOB SETTINGS_PAGE_FONTS
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        # cardCreate/cardSetFocus/capsLabelCreate/toggleCreate/segmentedCreate/
        # stepperCreate/hintCreate (ui_controls.cpp): the two-column row-card
        # grid, its section headers and its hint line are built from these.
        # WAVEX_CHROME_SOURCES (ui_navigator.cpp) for UINavigator::instance()
        # (Back / refreshSoftkeys()), which the base engine's softkeys and
        # Edit/Done toggle call directly.
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/ui_settings_page.cpp
            ${WAVEX_CHROME_SOURCES}
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/ui_status_strip.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/styles/ui_theme.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_controls.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/multi_touch_input.cpp
            ${SETTINGS_PAGE_FONTS})
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui
            ${CMAKE_CURRENT_SOURCE_DIR}/stubs
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    if(test_name STREQUAL "pad_map_page_test")
        file(GLOB PAD_MAP_PAGE_FONTS
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        # cardCreate/capsLabelCreate/stepperCreate/hintCreate (ui_controls.cpp),
        # valueTileCreate (ui_value_tile.cpp) for the Key Map zoneVals row, and
        # nameSheetOpen (ui_name_sheet.cpp) for the shared naming sheet the
        # Rename/Save-copy/New-kit/New-keys flows open. multi_touch_input.cpp
        # provides the host indev the value tiles' drag handlers read via
        # lv_indev_active().
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/pages/ui_pad_map_page.cpp
            ${WAVEX_CHROME_SOURCES}
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/styles/ui_theme.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_controls.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_value_tile.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_name_sheet.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/multi_touch_input.cpp
            ${PAD_MAP_PAGE_FONTS})
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui
            ${CMAKE_CURRENT_SOURCE_DIR}/stubs
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    if(test_name STREQUAL "pad_sound_page_test")
        file(GLOB PAD_SOUND_PAGE_FONTS
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/fonts/wavex_mono_*.c)
        target_sources(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/pages/ui_pad_sound_page.cpp
            ${WAVEX_CHROME_SOURCES}
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/styles/ui_theme.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_controls.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/components/ui_value_tile.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/src/multi_touch_input.cpp
            ${PAD_SOUND_PAGE_FONTS})
        target_include_directories(${test_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui
            ${CMAKE_CURRENT_SOURCE_DIR}/stubs
            ${CMAKE_CURRENT_SOURCE_DIR}/../../components/ui/include)
    endif()

    target_link_libraries(${test_name} PRIVATE
        lvgl_host
        Threads::Threads
        GTest::gtest_main
    )

    set_target_properties(${test_name} PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED YES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    )

    gtest_discover_tests(${test_name})
endforeach()

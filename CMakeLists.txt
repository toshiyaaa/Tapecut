cmake_minimum_required(VERSION 3.21)

project(Tapecut VERSION 1.5.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Svg LinguistTools)
qt_standard_project_setup()

set(TAPECUT_COPYRIGHT "Copyright (C) 2026 TOSHIYA INOUE")
set(TAPECUT_COMPANY "Fukuoka Shimin Hall Service, Inc.")

add_subdirectory(third_party)

configure_file(src/version.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/version.h" @ONLY)

# ---- engine (no widgets)
add_library(tapecut_core STATIC
    src/core/AudioFormat.h
    src/core/AudioFile.cpp src/core/AudioFile.h
    src/core/Resampler.cpp src/core/Resampler.h
    src/core/Source.cpp src/core/Source.h
    src/core/Repair.cpp src/core/Repair.h
    src/core/Blocks.cpp src/core/Blocks.h src/core/Restore.cpp src/core/Restore.h src/core/FineResampler.cpp src/core/FineResampler.h src/core/Timeline.cpp src/core/Timeline.h
    src/core/Splice.cpp src/core/Splice.h
    src/core/TimeShift.cpp src/core/TimeShift.h src/core/Tone.cpp src/core/Tone.h src/core/Follow.cpp src/core/Follow.h src/dsp/Automation.cpp src/dsp/Automation.h
    src/core/Project.cpp src/core/Project.h
    src/core/Exporter.cpp src/core/Exporter.h src/core/Bounce.cpp src/core/Bounce.h
    src/dsp/ChainParams.h src/dsp/MeterScale.h
    src/dsp/Fft.cpp src/dsp/Fft.h src/dsp/Spectrum.cpp src/dsp/Spectrum.h
    src/dsp/Chain.cpp src/dsp/Chain.h
    src/dsp/Analysis.cpp src/dsp/Analysis.h
    src/dsp/Declick.cpp src/dsp/Declick.h
    src/audio/Player.cpp src/audio/Player.h
    src/core/Program.cpp src/core/MasterSound.cpp src/core/MasterSound.h src/core/Program.h
)
target_include_directories(tapecut_core PUBLIC src "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(tapecut_core PUBLIC Qt6::Core Qt6::Gui PRIVATE tc_samplerate tc_lame tc_minimp3 tc_rubberband)
target_link_libraries(tapecut_core PUBLIC ole32 uuid)

set(TAPECUT_WARN)
if(MSVC)
    set(TAPECUT_WARN /W4 /permissive- /utf-8 /wd4127)
endif()
target_compile_options(tapecut_core PRIVATE ${TAPECUT_WARN})
target_compile_definitions(tapecut_core PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)

# ---- self-test of the engine: build-<arch>/tapecut_selftest.exe <work dir>
qt_add_executable(tapecut_selftest tests/selftest.cpp)
target_link_libraries(tapecut_selftest PRIVATE tapecut_core)
target_compile_options(tapecut_selftest PRIVATE ${TAPECUT_WARN})

# ---- the application
configure_file(res/tapecut.rc.in "${CMAKE_CURRENT_BINARY_DIR}/generated/tapecut.rc" @ONLY)
set(TAPECUT_UI
    src/app/Theme.cpp src/app/Theme.h
    src/app/AppSettings.cpp src/app/AppSettings.h
    src/app/Icons.cpp src/app/Icons.h
    src/app/DialogFit.cpp src/app/DialogFit.h
    src/ui/WaveData.cpp src/ui/WaveData.h
    src/ui/WaveformView.cpp src/ui/WaveAutomation.cpp src/ui/AutomationBar.cpp src/ui/AutomationBar.h src/ui/WaveformView.h
    src/ui/Hardware.cpp src/ui/Hardware.h
    src/ui/MeterPanel.cpp src/ui/MeterPanel.h
    src/ui/EffectsPanel.cpp src/ui/EffectsPanel.h
    src/ui/SidePanel.cpp src/ui/SidePanel.h
    src/ui/Dialogs.cpp src/ui/Dialogs.h
    src/ui/RestoreDialog.cpp src/ui/RestoreDialog.h src/ui/TimeShiftDialog.cpp src/ui/TimeShiftDialog.h
    src/ui/UiHelpers.h
    src/ui/ProgressDialog.cpp src/ui/ProgressDialog.h src/ui/Busy.cpp src/ui/Busy.h
    src/ui/BlockPanel.cpp src/ui/BlockPanel.h
    src/ui/Presets.cpp src/ui/Presets.h src/ui/MemoWindow.cpp src/ui/MemoWindow.h src/ui/ToolPalette.cpp src/ui/ToolPalette.h src/ui/Decks.cpp src/ui/Decks.h src/ui/TimeBox.h
    src/ui/MainWindow.cpp src/ui/MainWindowActions.cpp src/ui/MainWindow.h
)
qt_add_executable(Tapecut WIN32 src/main.cpp ${TAPECUT_UI} "${CMAKE_CURRENT_BINARY_DIR}/generated/tapecut.rc")
qt_add_executable(tapecut_uitest tests/uitest.cpp ${TAPECUT_UI})

file(GLOB TAPECUT_HELP CONFIGURE_DEPENDS res/help/en/*.html res/help/ja/*.html)
get_filename_component(QT_TRANSLATIONS "${Qt6_DIR}/../../../translations" ABSOLUTE)
foreach(t Tapecut tapecut_uitest)
    target_link_libraries(${t} PRIVATE tapecut_core Qt6::Widgets Qt6::Svg)
    target_compile_options(${t} PRIVATE ${TAPECUT_WARN})
    target_include_directories(${t} PRIVATE res src)
    qt_add_resources(${t} "${t}_icons" PREFIX "/" BASE res FILES res/app_icon.ico)
    qt_add_resources(${t} "${t}_theme" PREFIX "/theme" BASE src/app/theme FILES
        src/app/theme/tapecut.qss src/app/theme/down-dark.svg src/app/theme/down-light.svg
        src/app/theme/check-dark.svg src/app/theme/check-light.svg)
    qt_add_resources(${t} "${t}_help" PREFIX "/help" BASE res/help FILES ${TAPECUT_HELP})
    qt_add_resources(${t} "${t}_qt_i18n" PREFIX "/i18n" BASE "${QT_TRANSLATIONS}" FILES "${QT_TRANSLATIONS}/qtbase_ja.qm")
endforeach()
# Japanese: `cmake --build build-<arch> --target update_translations` refreshes i18n/tapecut_ja.ts
qt_add_lupdate(TS_FILES i18n/tapecut_ja.ts SOURCE_TARGETS Tapecut tapecut_core OPTIONS -no-obsolete -locations none)
qt_add_lrelease(TS_FILES i18n/tapecut_ja.ts QM_FILES_OUTPUT_VARIABLE TAPECUT_QM)
foreach(t Tapecut tapecut_uitest)
    qt_add_resources(${t} "${t}_i18n" PREFIX "/i18n" BASE "${CMAKE_CURRENT_BINARY_DIR}" FILES ${TAPECUT_QM})
endforeach()

# Makes res/app_icon.ico from res/tapecut.svg (run by hand when the icon changes).
qt_add_executable(tapecut_mkicon tools/mkicon.cpp)
target_link_libraries(tapecut_mkicon PRIVATE Qt6::Gui Qt6::Svg)

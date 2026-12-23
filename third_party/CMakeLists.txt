# Bundled libraries, built static. Their own warnings are silenced.
# Sources and checksums: SOURCES.md

# --- libsamplerate 0.2.2 (BSD-2-Clause)
add_library(tc_samplerate STATIC
    libsamplerate/src/samplerate.c libsamplerate/src/src_linear.c
    libsamplerate/src/src_sinc.c libsamplerate/src/src_zoh.c)
target_include_directories(tc_samplerate PUBLIC libsamplerate/include PRIVATE libsamplerate/msvc)
target_compile_definitions(tc_samplerate PRIVATE HAVE_CONFIG_H _CRT_SECURE_NO_WARNINGS)

# --- LAME 3.100 libmp3lame (LGPL-2.0-or-later), encoder only
set(TC_LAME_SOURCES
    lame/libmp3lame/bitstream.c lame/libmp3lame/encoder.c lame/libmp3lame/fft.c
    lame/libmp3lame/gain_analysis.c lame/libmp3lame/id3tag.c lame/libmp3lame/lame.c
    lame/libmp3lame/mpglib_interface.c lame/libmp3lame/newmdct.c lame/libmp3lame/presets.c
    lame/libmp3lame/psymodel.c lame/libmp3lame/quantize.c lame/libmp3lame/quantize_pvt.c
    lame/libmp3lame/reservoir.c lame/libmp3lame/set_get.c lame/libmp3lame/tables.c
    lame/libmp3lame/takehiro.c lame/libmp3lame/util.c lame/libmp3lame/vbrquantize.c
    lame/libmp3lame/VbrTag.c lame/libmp3lame/version.c)
# SSE helper only on x64 (configMS.h turns it on for _M_X64).
if(CMAKE_C_COMPILER_ARCHITECTURE_ID MATCHES "x64|X86_64|AMD64")
    list(APPEND TC_LAME_SOURCES lame/libmp3lame/vector/xmm_quantize_sub.c)
endif()
add_library(tc_lame STATIC ${TC_LAME_SOURCES})
target_include_directories(tc_lame PUBLIC lame/include
    PRIVATE lame/msvc lame/libmp3lame lame/libmp3lame/vector)
target_compile_definitions(tc_lame PRIVATE HAVE_CONFIG_H _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)

# --- minimp3 (CC0), header only
add_library(tc_minimp3 INTERFACE)
target_include_directories(tc_minimp3 INTERFACE minimp3)

# --- Rubber Band Library 4.0.0 (GPL-2.0-or-later), with its own FFT and resampler
add_library(tc_rubberband STATIC rubberband/single/RubberBandSingle.cpp)
target_include_directories(tc_rubberband PUBLIC rubberband)
target_compile_definitions(tc_rubberband PRIVATE _USE_MATH_DEFINES NOMINMAX)

foreach(t tc_samplerate tc_lame tc_rubberband)
    if(MSVC)
        target_compile_options(${t} PRIVATE /W0 /utf-8)
    else()
        target_compile_options(${t} PRIVATE -w)
    endif()
endforeach()

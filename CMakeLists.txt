cmake_minimum_required(VERSION 3.28)

project(ngba_native_gui LANGUAGES CXX ASM)

include(SymbianApp)

symbian_add_executable(
    ngba_native_gui
    src/app.cc
    src/window_server.cc
    src/rom_loader.cc
    src/arm7tdmi.cc
    src/gba_memory.cc
    src/gba_audio.cc
    src/gba_audio_output.cc
    src/gba_ppu.cc
    src/gba_screen_view.cc
    src/cpu_selftest.cc
)

target_link_libraries(
    ngba_native_gui
    PRIVATE
    Symbian::Stackless
    Symbian::WindowServer
    Symbian::Gdi
    Symbian::BitmapGdi
    Symbian::FontStore
    Symbian::FileServer
    Symbian::AudioStream
)

symbian_enable_native_leaves(
    ngba_native_gui
    SOURCES src/gba_audio_output.cc
)

target_compile_options(
    ngba_native_gui
    PRIVATE
    -O2
    -fno-strict-aliasing
)

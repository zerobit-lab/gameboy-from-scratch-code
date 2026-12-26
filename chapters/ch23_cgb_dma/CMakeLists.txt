cmake_minimum_required(VERSION 3.20)
project(gb_emulator CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)  # clangd 用

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-Wall -Wextra -Wpedantic -Wno-unused-parameter)

# ----------------------------------------------------------------------
# gb_core : エミュレータコア（静的ライブラリ。gb と各ツールがリンクする）
#   章を進めるごとに add_library のソース一覧へ追記していきます。
# ----------------------------------------------------------------------
add_library(gb_core STATIC
    src/cartridge.cpp
    src/mbc.cpp
    src/bus.cpp
    src/cpu.cpp
    src/cpu_table.cpp
    src/timer.cpp
    src/joypad.cpp
    src/ppu.cpp
    src/apu.cpp
    src/system.cpp
)
target_include_directories(gb_core PUBLIC include)

# ----------------------------------------------------------------------
# gb : SDL2 を使う実行ファイル（フロントエンド）
# ----------------------------------------------------------------------
find_package(SDL2 QUIET)
if(NOT SDL2_FOUND)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
    add_library(SDL2::SDL2 ALIAS PkgConfig::SDL2)
endif()

# 一部の SDL2 パッケージ（Homebrew など）は include ディレクトリを
# <prefix>/include/SDL2 だけに設定するため、`#include <SDL2/SDL.h>` が解決
# できない。親ディレクトリも include パスに足して両方の書き方を通す。
set(SDL2_FIXED_INCLUDE_DIRS ${SDL2_INCLUDE_DIRS})
foreach(_dir ${SDL2_INCLUDE_DIRS})
    get_filename_component(_name "${_dir}" NAME)
    if(_name STREQUAL "SDL2")
        get_filename_component(_parent "${_dir}" DIRECTORY)
        list(APPEND SDL2_FIXED_INCLUDE_DIRS "${_parent}")
    endif()
endforeach()
if(SDL2_FIXED_INCLUDE_DIRS)
    list(REMOVE_DUPLICATES SDL2_FIXED_INCLUDE_DIRS)
endif()

add_executable(gb src/main.cpp)
target_include_directories(gb PRIVATE ${SDL2_FIXED_INCLUDE_DIRS})
target_link_libraries(gb PRIVATE gb_core SDL2::SDL2)

# カートリッジヘッダを表示するだけの小さなツール（第 2 章）
add_executable(romdump tools/romdump.cpp)
target_link_libraries(romdump PRIVATE gb_core)

# 外部 ROM 不要の自己診断ツール（第 3 章から章ごとに検証を追記）
add_executable(selftest tools/selftest.cpp)
target_link_libraries(selftest PRIVATE gb_core)

# ロード命令の動きを1命令ずつ表示するトレーサ（第 5 章）
add_executable(ldtrace tools/ldtrace.cpp)
target_link_libraries(ldtrace PRIVATE gb_core)

# ----------------------------------------------------------------------
# テストランナー（Blargg などの ROM を blocking 実行）
# ----------------------------------------------------------------------
add_executable(blargg_runner tests/blargg_runner.cpp)
target_link_libraries(blargg_runner PRIVATE gb_core)

# dmg-acid2 の PPU 描画を公式参照画像と 1 ピクセルずつ比較するランナー
add_executable(acid2_runner tests/acid2_runner.cpp)
target_link_libraries(acid2_runner PRIVATE gb_core)

enable_testing()
# 自己診断（外部 ROM 不要、常に決定的に実行できる）
add_test(NAME selftest COMMAND selftest)
# CPU 命令の正しさ（Blargg cpu_instrs: 11 サブテスト）
add_test(NAME blargg_cpu_instrs
         COMMAND blargg_runner ${CMAKE_SOURCE_DIR}/tests/roms/cpu_instrs.gb)
# 命令の合計サイクル数（Blargg instr_timing）
add_test(NAME blargg_instr_timing
         COMMAND blargg_runner ${CMAKE_SOURCE_DIR}/tests/roms/instr_timing.gb)
# PPU 描画の正確さ（dmg-acid2: 背景/ウィンドウ/スプライト/優先順位）
add_test(NAME dmg_acid2
         COMMAND acid2_runner ${CMAKE_SOURCE_DIR}/tests/roms/dmg-acid2.gb
                              ${CMAKE_SOURCE_DIR}/tests/data/dmg-acid2-ref.bin)

# cgb-acid2 の描画を公式参照画像と 1 ピクセルずつ比較するランナー（第 23 章）
add_executable(cgb_acid2_runner tests/cgb_acid2_runner.cpp)
target_link_libraries(cgb_acid2_runner PRIVATE gb_core)
add_test(NAME cgb_acid2
         COMMAND cgb_acid2_runner ${CMAKE_SOURCE_DIR}/tests/roms/cgb-acid2.gbc
                                  ${CMAKE_SOURCE_DIR}/tests/data/cgb-acid2-ref.bin)

# 章ごとの完成コード

各 `chXX_*/` ディレクトリは、**書籍本文をその章まで忠実に写経した結果**のスナップショットです（CMakeLists.txt も含みます）。それぞれ独立してビルドできます。

```sh
cd chapters/ch12_ppu_background
cmake -S . -B build      # macOS (Homebrew) では -DCMAKE_PREFIX_PATH=/opt/homebrew を追加
cmake --build build
./build/gb path/to/rom.gb
```

| 章 | ディレクトリ | 内容 |
|----|----|----|
| 01 | ch01_setup | SDL2 で 160×144 の黒い窓 |
| 02 | ch02_cartridge_rom | カートリッジヘッダ表示（romdump） |
| 03 | ch03_bus_memory | Bus + WRAM / HRAM（selftest） |
| 04 | ch04_cpu_basics | CPU の骨組み（NOP のみ） |
| 05 | ch05_cpu_load | ロード命令とスタック（ldtrace / romtrace） |
| 06 | ch06_cpu_alu | ALU 命令と分岐 |
| 07 | ch07_cpu_cb_prefix | CB プレフィックス命令 |
| 08 | ch08_cpu_test | + blargg_runner（Blargg cpu_instrs） |
| 09 | ch09_cpu_interrupts | 割り込み・HALT / STOP |
| 10 | ch10_timer_joypad | タイマ・ジョイパッド（instr_timing） |
| 11 | ch11_ppu_basics | PPU の骨組み + SDL ウィンドウ（描画なし、白画面） |
| 12 | ch12_ppu_background | 背景描画 |
| 13 | ch13_ppu_window_sprites | + Window / OBJ（acid2_runner） |
| 14 | ch14_ppu_timing | STAT 割り込み（エッジ駆動） |
| 15 | ch15_mbc | MBC1 / MBC2 / MBC3 / MBC5 + ctest |
| 16 | ch16_apu_pulse | APU 骨組み + 矩形波 + キー入力 |
| 17 | ch17_apu_wave_noise | Wave / Noise / ミキサ |
| 18 | ch18_sdl_frontend | System クラス + フロントエンド統合 |
| 19 | ch19_save_state | セーブステート / バッテリー SRAM |
| 20 | ch20_run_games | DMG の完成形（無料のゲーム Libbet / 144p Test Suite が動く） |
| 21 | ch21_cgb_speed | CGB の検出とダブルスピード |
| 22 | ch22_cgb_palette | カラーパレット・VRAM / WRAM バンク |
| 23 | ch23_cgb_dma | HDMA・CGB の優先度（最終形） |

注意: CPU は第 4〜10 章、画面（PPU）は第 11〜14 章で段階的に組み上がります。第 4〜7 章は未実装の命令に出会うと止まり、
第 11 章の `gb` はまだ白い画面しか出しません。詳細は書籍本文を参照してください。

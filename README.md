# gameboy-from-scratch-code

書籍 **『ゼロからの Game Boy エミュレータ自作入門 — C++ と SDL2 で作る SM83 / PPU / APU（DMG・CGB 対応）』**（Kindle）のサンプルコード集です。

各 `chapters/chXX_*/` は、**書籍本文を第 XX 章まで忠実に写経した結果**の完成形スナップショットです（CMakeLists.txt を含み、それぞれ単独でビルドできます）。写経していて動かなくなったときの照合にも使ってください。

## ビルド方法

必要環境: C++17 コンパイラ / CMake 3.20+ / SDL2

```sh
cd chapters/ch12_ppu_background
cmake -S . -B build      # macOS (Homebrew) では -DCMAKE_PREFIX_PATH=/opt/homebrew を追加
cmake --build build
./build/gb path/to/rom.gb
```

## 章一覧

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

CPU は第 4〜10 章で、画面（PPU）は第 11〜14 章で段階的に組み上がります。第 11 章の `gb` はまだ白い画面しか出しません。詳細は書籍本文を参照してください。

## ROM について

このリポジトリに ROM ファイルは含まれません。動作確認には次を使います（詳細は書籍本文で案内しています）:

- [gb-test-roms](https://github.com/retrio/gb-test-roms) — Blargg 氏の `cpu_instrs.gb` / `instr_timing.gb` など（再配布フリー）
- [dmg-acid2](https://github.com/mattcurrie/dmg-acid2) — PPU 描画のテスト ROM（Releases から入手）
- 市販ゲームは、自分で所持するカートリッジから吸い出したもの

テスト ROM は各章ディレクトリの `tests/roms/` に置きます。

## ライセンス

- 本リポジトリのソースコード: [MIT License](LICENSE)
- `chapters/ch13_*` 以降の `tests/data/dmg-acid2-ref.bin` は、dmg-acid2（Copyright (c) 2020 Matt Currie、MIT License）の参照画像から作ったデータです。ライセンス全文は [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) にあります
- 書籍本文（文章・図版）の著作権は著者に帰属します（本リポジトリには含まれません）

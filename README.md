# gameboy-from-scratch-code

書籍 **『ゼロからの Game Boy エミュレータ自作入門 — C++ と SDL2 で作る SM83 / PPU / APU（DMG・CGB 対応）』**（Kindle）のサンプルコード集です。

各 `chapters/chXX_*/` は、**書籍本文を第 XX 章まで写経した結果**の完成形スナップショットです（CMakeLists.txt を含み、それぞれ単独でビルドできます）。写経していて動かなくなったときの照合にも使ってください。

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
| 01 | ch01_setup | SDL2 で 160×144 の黒いウィンドウ |
| 02 | ch02_cartridge_rom | カートリッジヘッダの表示（romdump） |
| 03 | ch03_bus_memory | バスと WRAM / HRAM（selftest） |
| 04 | ch04_cpu_basics | CPU のレジスタとフェッチ（命令は NOP のみ） |
| 05 | ch05_cpu_load | ロード命令とスタック（ldtrace / romtrace） |
| 06 | ch06_cpu_alu | ALU 命令と分岐 |
| 07 | ch07_cpu_cb_prefix | CB プレフィックス命令 |
| 08 | ch08_cpu_test | Blargg の cpu_instrs の実行（blargg_runner） |
| 09 | ch09_cpu_interrupts | 割り込み・HALT / STOP |
| 10 | ch10_timer_joypad | タイマとジョイパッド |
| 11 | ch11_ppu_basics | PPU のモード遷移と SDL2 のウィンドウ（白い画面） |
| 12 | ch12_ppu_background | 背景タイルの描画 |
| 13 | ch13_ppu_window_sprites | Window と OBJ（acid2_runner） |
| 14 | ch14_ppu_timing | STAT 割り込みと PPU のタイミング |
| 15 | ch15_mbc | MBC1 / MBC2 / MBC3 / MBC5 と ctest |
| 16 | ch16_apu_pulse | APU の矩形波（Ch1 / Ch2）とキー入力 |
| 17 | ch17_apu_wave_noise | Wave / Noise / ミキサ |
| 18 | ch18_sdl_frontend | `System` クラスとフロントエンド統合 |
| 19 | ch19_save_state | バッテリーセーブ（`.sav`） |
| 20 | ch20_run_games | DMG の完成形（コードは第 19 章と同じ） |
| 21 | ch21_cgb_speed | CGB の検出と倍速モード |
| 22 | ch22_cgb_palette | カラーパレットと VRAM / WRAM バンク |
| 23 | ch23_cgb_dma | HDMA と CGB のスプライト優先度（最終形、cgb_acid2_runner） |

`gb` に ROM を渡せるのは第 11 章からです。第 11 章の `gb` はまだ白い画面しか出しません。第 4〜7 章は、未実装の命令に出会うと止まります。詳細は書籍本文を参照してください。

## ROM について

このリポジトリに ROM ファイルは含まれません。動作確認には次を使います（入手先と使い方は書籍本文で案内しています）:

- [gb-test-roms](https://github.com/retrio/gb-test-roms) — Blargg 氏の `cpu_instrs.gb` / `instr_timing.gb`
- [dmg-acid2](https://github.com/mattcurrie/dmg-acid2) — PPU の描画のテスト ROM（第 13 章から）
- [cgb-acid2](https://github.com/mattcurrie/cgb-acid2) — CGB の描画のテスト ROM（第 23 章）
- 無料で公開されているゲーム: [Libbet and the Magic Floor](https://github.com/pinobatch/libbet)、[144p Test Suite](https://github.com/pinobatch/240p-test-mini)、[µCity](https://github.com/AntonioND/ucity)

テスト ROM は各章ディレクトリの `tests/roms/` に、ゲームは `roms/` に置きます。第 15 章からは、テスト ROM を置いて `ctest --test-dir build` を実行すると、まとめて検査できます。

## ライセンス

- 本リポジトリのソースコード: [MIT License](LICENSE)
- `chapters/ch13_*` 以降の `tests/data/dmg-acid2-ref.bin` は、dmg-acid2（Copyright (c) 2020 Matt Currie、MIT License）の参照画像から作ったデータです。`chapters/ch23_*` の `tests/data/cgb-acid2-ref.bin` は、cgb-acid2（Copyright (c) 2020 Matt Currie、MIT License）の参照画像から作ったデータです。ライセンス全文は [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) にあります
- 書籍本文（文章・図版）の著作権は著者に帰属します（本リポジトリには含まれません）

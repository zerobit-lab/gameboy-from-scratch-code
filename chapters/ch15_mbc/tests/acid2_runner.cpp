// tests/acid2_runner.cpp
//
// dmg-acid2 (mattcurrie) を使った PPU 描画の回帰テストランナー。
// いまは System クラスが無いので Bus + Cpu + Ppu を直接組み立てる
// （第 18 章で System ベースの最終版に書き換える）。
// ROM を一定フレーム実行し、最終フレームバッファを「公式参照画像から
// 生成した color_id マップ」と 1 ピクセルずつ比較する。1 ピクセルでも
// 違えば FAIL。背景・ウィンドウ・スプライト・優先順位・各種エッジケース
// をまとめて検証できる、PPU の定番テストである。
//
// 参照データ tests/data/dmg-acid2-ref.bin は、dmg-acid2 リポジトリの公式
// 参照画像 img/reference-dmg.png（160x144, 2bit grayscale）を GB の
// color_id（0=最も明るい … 3=最も暗い、1 byte/pixel）へ変換したもの。
//   color_id = 3 - round(gray / 85)
//
// 終了コード:
//   0 = PASS / 1 = 不一致(FAIL) / それ以外 = ロード or 参照エラー
//
// 使い方:
//   ./acid2_runner path/to/dmg-acid2.gb path/to/dmg-acid2-ref.bin
#include <cstdint>
#include <cstdio>
#include <exception>
#include <fstream>
#include <vector>

#include "gb/bus.hpp"
#include "gb/cartridge.hpp"
#include "gb/cpu.hpp"
#include "gb/joypad.hpp"
#include "gb/ppu.hpp"
#include "gb/timer.hpp"

namespace {
// DMG の 4 階調（ARGB）。src/ppu.cpp の SHADES[] と一致させること。
constexpr uint32_t kShades[4] = {
    0xFFE0F8D0u,  // color_id 0（最も明るい）
    0xFF88C070u,  // color_id 1
    0xFF346856u,  // color_id 2
    0xFF081820u,  // color_id 3（最も暗い）
};

int shade_index(uint32_t argb) {
  for (int i = 0; i < 4; ++i)
    if (argb == kShades[i]) return i;
  return -1;  // DMG パレット外の色（CGB 色など）が来た場合
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s <dmg-acid2.gb> <dmg-acid2-ref.bin>\n",
                 argv[0]);
    return 3;
  }

  constexpr int W = 160, H = 144, N = W * H;

  // 参照（color_id 0..3 が W*H 個並んだ生バイナリ）を読む。
  std::vector<unsigned char> ref(N);
  {
    std::ifstream file(argv[2], std::ios::binary);
    if (!file) {
      std::fprintf(stderr, "reference open failed: %s\n", argv[2]);
      return 3;
    }
    file.read(reinterpret_cast<char*>(ref.data()), N);
    if (file.gcount() != N) {
      std::fprintf(stderr, "reference size mismatch: got %ld, want %d\n",
                   static_cast<long>(file.gcount()), N);
      return 3;
    }
  }

  gb::Cartridge cart;
  try {
    cart = gb::Cartridge::load_from_file(argv[1]);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "load failed: %s\n", e.what());
    return 3;
  }

  gb::Bus bus(cart);
  gb::Cpu cpu(bus);
  gb::Ppu ppu(cpu);
  gb::Timer timer(cpu);
  gb::Joypad joypad(cpu);
  bus.attach(&cpu, &ppu, nullptr, &timer, &joypad);
  cpu.reset();

  // dmg-acid2 は数フレームで描画が終わる。余裕をもって多めに実行する。
  for (int i = 0; i < 200; ++i) {
    while (!ppu.frame_ready()) {
      int cycles = cpu.step();
      ppu.step(cycles);
      timer.step(cycles);
    }
  }

  const uint32_t* fb = ppu.framebuffer();
  int mismatch = 0, bad_color = 0, first_x = -1, first_y = -1;
  for (int i = 0; i < N; ++i) {
    int id = shade_index(fb[i]);
    if (id < 0) {
      ++bad_color;
      continue;
    }
    if (static_cast<unsigned char>(id) != ref[i]) {
      if (mismatch == 0) {
        first_x = i % W;
        first_y = i / W;
      }
      ++mismatch;
    }
  }

  if (bad_color > 0) {
    std::printf("dmg-acid2: FAIL (%d pixels outside the DMG palette)\n",
                bad_color);
    return 1;
  }
  if (mismatch > 0) {
    std::printf("dmg-acid2: FAIL (%d/%d pixels differ; first at x=%d y=%d)\n",
                mismatch, N, first_x, first_y);
    return 1;
  }
  std::printf("dmg-acid2: PASS (%d/%d pixels match reference)\n", N, N);
  return 0;
}

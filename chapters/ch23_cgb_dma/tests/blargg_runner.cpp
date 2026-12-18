// tests/blargg_runner.cpp
//
// Blargg のテスト ROM（cpu_instrs.gb など）をヘッドレスで実行し、
// シリアルポート（0xFF01/0xFF02）に出力される "Passed" / "Failed" を
// 検出して終了するテストランナー。
//
// 第 8 章ではまだ System クラスが無い前提で Bus + Cpu を直接組み立てる
// 擬似コードを示しているが、完成版のアーキテクチャでは gb::System が
// Bus/Cpu/Ppu/Apu/Timer/Joypad を所有して相互配線する。本ランナーは
// その完成版 API（System + run_one_frame）に合わせた実装。
//
// 終了コード:
//   0 = Passed / 1 = Failed / 2 = タイムアウト / それ以外 = ロード失敗
//
// 使い方:
//   ./blargg_runner path/to/cpu_instrs.gb
#include <cstdio>
#include <exception>
#include <string>

#include "gb/cartridge.hpp"
#include "gb/system.hpp"

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s <rom>\n", argv[0]);
    return 3;
  }

  gb::Cartridge cart;
  try {
    cart = gb::Cartridge::load_from_file(argv[1]);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "load failed: %s\n", e.what());
    return 3;
  }

  gb::System sys(std::move(cart));

  std::string serial;
  bool passed = false;
  bool failed = false;
  // Blargg のテスト ROM は画面ではなくシリアルポートへ結果を 1 文字ずつ流す。
  // 実機ならリンクケーブルの先へ出ていく信号を、ここで横取りして溜める。
  sys.bus().set_serial_callback([&](char c) {
    serial.push_back(c);
    if (serial.find("Passed") != std::string::npos) passed = true;
    if (serial.find("Failed") != std::string::npos) failed = true;
  });

  // 約 60 秒分のフレーム（59.7275 Hz × 60 ≒ 3585）を上限に回す。
  // Blargg cpu_instrs は実機で十数秒なので十分な余裕。
  constexpr long long kMaxFrames = 3600;
  for (long long frame = 0; frame < kMaxFrames; ++frame) {
    sys.run_one_frame();
    if (passed) {
      std::printf("%s\n", serial.c_str());
      return 0;
    }
    if (failed) {
      std::printf("%s\n", serial.c_str());
      return 1;
    }
  }

  std::printf("[timeout]\n%s\n", serial.c_str());
  return 2;
}

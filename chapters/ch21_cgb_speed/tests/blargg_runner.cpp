// tests/blargg_runner.cpp
//
// Blargg のテスト ROM（cpu_instrs.gb など）をヘッドレスで実行し、
// シリアルポート（0xFF01/0xFF02）に出力される "Passed" / "Failed" を
// 検出して終了するテストランナー。
//
// 第 8 章では System クラスがまだ無かったので、Bus と Cpu を
// 直接組み立てていた。第 18 章からは gb::System が Bus/Cpu/Ppu/Apu/Timer/Joypad
// を所有して接続するので、このランナーは System を作って run_one_frame を
// 呼ぶだけになる。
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
  // Blargg のテスト ROM は、結果をシリアルポートへも 1 文字ずつ送る。実機なら
  // リンクケーブルの先へ出ていくその文字を、ここで受け取って文字列に溜める。
  sys.bus().set_serial_callback([&](char c) {
    serial.push_back(c);
    if (serial.find("Passed") != std::string::npos) passed = true;
    if (serial.find("Failed") != std::string::npos) failed = true;
  });

  // 約 60 秒分のフレーム（59.7275 Hz × 60 ≒ 3585）を上限に実行する。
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

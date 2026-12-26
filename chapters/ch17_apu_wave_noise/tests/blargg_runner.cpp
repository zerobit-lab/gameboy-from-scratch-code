// tests/blargg_runner.cpp
//
// Blargg のテスト ROM（cpu_instrs.gb など）をヘッドレスで実行し、
// シリアルポート（0xFF01/0xFF02）に出力される "Passed" / "Failed" を
// 検出して終了するテストランナー。
//
// いまは System クラスが無いので Bus + Cpu を直接組み立てる。
// 第 18 章で System ベースの最終版に書き換える。
//
// 終了コード:
//   0 = Passed / 1 = Failed / 2 = タイムアウト / それ以外 = ロード失敗
//
// 使い方:
//   ./blargg_runner path/to/cpu_instrs.gb
#include <cstdio>
#include <exception>
#include <string>

#include "gb/apu.hpp"
#include "gb/bus.hpp"
#include "gb/cartridge.hpp"
#include "gb/cpu.hpp"
#include "gb/joypad.hpp"
#include "gb/ppu.hpp"
#include "gb/timer.hpp"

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

  gb::Bus bus(cart);
  gb::Cpu cpu(bus);
  gb::Ppu ppu(cpu);
  gb::Apu apu;
  gb::Timer timer(cpu);
  gb::Joypad joypad(cpu);
  bus.attach(&cpu, &ppu, &apu, &timer, &joypad);
  cpu.reset();

  std::string serial;
  bool passed = false;
  bool failed = false;
  // Blargg のテスト ROM は、結果をシリアルポートへも 1 文字ずつ送る。実機なら
  // リンクケーブルの先へ出ていくその文字を、ここで受け取って文字列に溜める。
  // だから、画面を描けない段階でもテストの結果が分かる。
  bus.set_serial_callback([&](char c) {
    serial.push_back(c);
    if (serial.find("Passed") != std::string::npos) passed = true;
    if (serial.find("Failed") != std::string::npos) failed = true;
  });

  // 約 60 秒分（4.19MHz × 60 ≒ 2.5 億 T-cycle）を上限に実行する。
  constexpr long long kMaxCycles = 250'000'000LL;
  for (long long total_cycles = 0; total_cycles < kMaxCycles;) {
    int cycles = cpu.step();
    ppu.step(cycles);
    timer.step(cycles);
    total_cycles += cycles;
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

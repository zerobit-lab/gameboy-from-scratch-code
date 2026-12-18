// tools/romtrace.cpp — 実 ROM を先頭から流し、1 命令ごとのレジスタを表示する
// トレーサ（第 5 章）。Bus に Timer/PPU/APU を繋がないまま実 ROM を流すので、
// 使えるのは Bus がそれらへ転送するようになる前の第 9 章まで。第 10 章で削除する。
#include <cstdio>
#include <exception>

#include "gb/bus.hpp"
#include "gb/cartridge.hpp"
#include "gb/cpu.hpp"

int main(int argc, char** argv) {
  if (argc < 2) {
    std::printf("usage: romtrace <rom.gb>\n");
    return 1;
  }
  std::setvbuf(stdout, nullptr, _IOLBF, 0);  // abort に備えて行バッファにする
  gb::Cartridge cart;
  try {
    cart = gb::Cartridge::load_from_file(argv[1]);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "load failed: %s\n", e.what());
    return 1;
  }
  gb::Bus bus(cart);
  gb::Cpu cpu(bus);
  cpu.reset();
  for (int i = 0; i < 32510; ++i) {
    auto s = cpu.save_state();
    std::printf("%2d PC=%04X op=%02X A=%02X F=%02X BC=%02X%02X DE=%02X%02X HL=%02X%02X SP=%04X\n",
                i, s.pc, bus.read8(s.pc), s.a, s.f, s.b, s.c, s.d, s.e, s.h, s.l, s.sp);
    cpu.step();
  }
  return 0;
}

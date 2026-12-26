// tools/ldtrace.cpp — ロード命令の動きを1命令ずつ表示するトレーサ（第 5 章）
// 外部 ROM ファイルは不要（Cartridge::from_bytes で合成 ROM を使う）。
// 合成 ROM の $0100 にロード命令だけを並べ、実行直前のレジスタを毎行出力する。
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "gb/bus.hpp"
#include "gb/cartridge.hpp"
#include "gb/cpu.hpp"

namespace {

// $0100 に置くプログラム。第 5 章までに実装した命令だけで書く。
const uint8_t kProgram[] = {
    0x21, 0x00, 0xC0,  // LD HL, $C000   HL に WRAM の先頭を入れる
    0x3E, 0x42,        // LD A, $42      A に即値
    0x22,              // LD (HL+), A    $C000 に書いてから HL を +1
    0x06, 0x99,        // LD B, $99
    0x70,              // LD (HL), B     $C001 に B を書く
    0x01, 0x34, 0x12,  // LD BC, $1234   16bit 即値は lo, hi の順で並ぶ
    0xC5,              // PUSH BC        SP が 2 減る
    0xD1,              // POP DE         BC の中身がスタック経由で DE へ
    0xFA, 0x00, 0xC0,  // LD A, ($C000)  絶対アドレスから読む
    0xEA, 0x80, 0xFF,  // LD ($FF80), A  絶対アドレス (HRAM) へ書く
};
const int kSteps = 10;  // 上のプログラムの命令数

// 32KiB・ROM ONLY の合成 ROM に kProgram を入れる。
std::vector<uint8_t> make_demo_rom() {
  std::vector<uint8_t> rom(0x8000, 0x00);
  rom[0x0147] = 0x00;  // カートリッジ種別: ROM ONLY
  rom[0x0148] = 0x00;  // ROMサイズ: 32KiB
  rom[0x0149] = 0x00;  // RAMサイズ: 無し
  std::copy(std::begin(kProgram), std::end(kProgram), rom.begin() + 0x0100);
  return rom;
}

}  // namespace

int main() {
  auto cart = gb::Cartridge::from_bytes(make_demo_rom());
  gb::Bus bus(cart);
  gb::Cpu cpu(bus);
  cpu.reset();

  // 各行は「その PC の命令を実行する直前」のレジスタ。
  for (int i = 0; i < kSteps; ++i) {
    auto state = cpu.save_state();
    std::printf("PC=%04X A=%02X BC=%02X%02X DE=%02X%02X HL=%02X%02X SP=%04X\n",
                state.pc, state.a, state.b, state.c, state.d, state.e, state.h,
                state.l, state.sp);
    cpu.step();
  }
  // レジスタだけでなくメモリ側にも結果が残っていることを確認する。
  std::printf("$C000=%02X $C001=%02X $FF80=%02X\n", bus.read8(0xC000),
              bus.read8(0xC001), bus.read8(0xFF80));
  return 0;
}

// tools/selftest.cpp — 章を追うごとに検証を追記していく自己診断ツール
// 外部 ROM ファイルは不要（Cartridge::from_bytes で合成 ROM を使う）。
// 終了コード: 0 = 全 PASS / 1 = いずれか FAIL
#include <cstdint>
#include <cstdio>
#include <vector>

#include "gb/bus.hpp"
#include "gb/cartridge.hpp"
#include "gb/cpu.hpp"

namespace {

int g_total = 0;
int g_fail = 0;

// テストフレームワークは使わず、PASS/FAIL を数えるだけの関数で済ませる。
// 章が進むたびに main へ 1 行ずつ足していける。
void check(bool cond, const char* label) {
  ++g_total;
  if (cond) {
    std::printf("[PASS] %s\n", label);
  } else {
    std::printf("[FAIL] %s\n", label);
    ++g_fail;
  }
}

// 32KiB・全バイト 0x00 (NOP) の合成 ROM。NoMbc・RAM
// 無しの最小ヘッダだけ立てる。
std::vector<uint8_t> make_test_rom() {
  std::vector<uint8_t> rom(0x8000, 0x00);
  rom[0x0147] = 0x00;  // カートリッジ種別: ROM ONLY
  rom[0x0148] = 0x00;  // ROMサイズ: 32KiB
  rom[0x0149] = 0x00;  // RAMサイズ: 無し
  return rom;
}

}  // namespace

int main() {
  auto cart = gb::Cartridge::from_bytes(make_test_rom());
  gb::Bus bus(cart);

  // ---- 第3章: Bus ----
  check(bus.read8(0x0000) == 0x00, "ch3: ROM先頭 (NOP) が読める");
  bus.write8(0xC000, 0x42);
  check(bus.read8(0xC000) == 0x42, "ch3: WRAM に書いた値が読み戻せる");
  check(bus.read8(0xE000) == 0x42, "ch3: Echo RAM が WRAM をミラーする");
  bus.write8(0xFF80, 0xAB);
  check(bus.read8(0xFF80) == 0xAB, "ch3: HRAM に書いた値が読み戻せる");

  // ---- 第4章: Cpu (NOP のみ実装) ----
  gb::Cpu cpu(bus);
  cpu.reset();
  {
    auto state = cpu.save_state();
    check(state.pc == 0x0100, "ch4: reset() 直後の PC が $0100");
    check(state.a == 0x01 && state.f == 0xB0,
          "ch4: reset() 直後の AF が起動直後値");
    check(state.sp == 0xFFFE, "ch4: reset() 直後の SP が $FFFE");
  }
  cpu.step();
  {
    auto state = cpu.save_state();
    check(state.pc == 0x0101,
          "ch4: NOP を1回 step() すると PC が $0101 に進む");
  }

  // ---- 第9章: 割り込み ----
  // WRAM に命令を置き、タイマ割り込みを要求した状態で 3 回 step() する
  auto run3 = [&](uint8_t op1, uint8_t op2) {
    bus.write8(0xC200, op1);
    bus.write8(0xC201, op2);
    bus.write8(0xFFFF, 0x04);  // IE: タイマを許可
    bus.write8(0xFF0F, 0x04);  // IF: タイマを要求
    gb::Cpu::State state{};
    state.pc = 0xC200;
    state.sp = 0xD000;
    cpu.load_state(state);
    for (int i = 0; i < 3; ++i) cpu.step();
    return cpu.save_state();
  };
  {
    auto state = run3(0xFB, 0x04);  // EI; INC B
    check(state.pc == 0x0050 && state.b == 1 && bus.read16(state.sp) == 0xC202,
          "ch9: EI の次の命令を実行してから割り込みに入る");
    state = run3(0xFB, 0xF3);  // EI; DI
    check(state.pc == 0xC203, "ch9: EI の直後に DI があれば割り込みに入らない");
    state = run3(0xFB, 0x76);  // EI; HALT
    check(state.pc == 0x0050 && bus.read16(state.sp) == 0xC201,
          "ch9: EI; HALT で入った割り込みの戻り先は HALT");
  }
  bus.write8(0xFFFF, 0x00);  // 後の章の検査のために元へ戻す
  bus.write8(0xFF0F, 0x00);

  std::printf("\n%s (%d/%d PASS)\n", g_fail == 0 ? "ALL PASS" : "FAILED",
              g_total - g_fail, g_total);
  return g_fail == 0 ? 0 : 1;
}

// tools/selftest.cpp — 章を追うごとに検証を追記していく自己診断ツール
// 外部 ROM ファイルは不要（Cartridge::from_bytes で合成 ROM を使う）。
// 終了コード: 0 = 全 PASS / 1 = いずれか FAIL
#include <cstdint>
#include <cstdio>
#include <vector>

#include "gb/bus.hpp"
#include "gb/cartridge.hpp"
#include "gb/cpu.hpp"
#include "gb/joypad.hpp"
#include "gb/ppu.hpp"
#include "gb/timer.hpp"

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

  // ---- 第10章: Timer / Joypad ----
  gb::Timer timer(cpu);
  gb::Joypad joypad(cpu);
  bus.attach(&cpu, nullptr, nullptr, &timer, &joypad);

  // タイマを最速 (262144 Hz) で動かし、IF のタイマビットが立つまでの時間を測る
  bus.write8(0xFF07, 0x05);  // TAC = enable | 01
  long long elapsed = 0;
  while ((bus.read8(0xFF0F) & 0x04) == 0 && elapsed < 1'000'000) {
    int cycles = cpu.step();
    timer.step(cycles);
    elapsed += cycles;
  }
  check((bus.read8(0xFF0F) & 0x04) != 0,
        "ch10: Timer IRQ がタイムアウト前に立つ");

  // bit3 が 1 のときに DIV へ書き込むと、bit3 が 1→0 に変わって TIMA が 1 進む
  bus.write8(0xFF04, 0);  // カウンタを 0 にそろえる
  bus.write8(0xFF05, 0);  // TIMA = 0
  timer.step(12);         // カウンタ = 12 (bit3 = 1)。立ち下がりはまだ来ない
  bus.write8(0xFF04, 0);  // DIV リセットで bit3 が 1→0
  check(bus.read8(0xFF05) == 1, "ch10: DIV 書込みで選択ビットが 0 になると TIMA が進む");

  // TIMA があふれてから TMA が入るまでの 4 T-cycle は、0 が読める
  bus.write8(0xFF06, 0xAB);  // TMA
  bus.write8(0xFF05, 0xFF);  // TIMA。次に進むときにあふれる
  timer.step(16 + 3);        // 16 T-cycle で bit3 が 0 になり、そこから 3 T-cycle
  bool still_zero = bus.read8(0xFF05) == 0x00;
  timer.step(1);
  check(still_zero && bus.read8(0xFF05) == 0xAB,
        "ch10: TIMA があふれて 4 T-cycle 後に TMA が入る");

  // ジョイパッド: A を押した状態でアクション行を選択して読む
  joypad.set_button(gb::Joypad::A, true);
  bus.write8(0xFF00, 0x10);  // bit5=0 でアクション行を選択
  check((bus.read8(0xFF00) & 0x01) == 0,
        "ch10: A ボタン押下が JOYP に反映される");

  // ---- 第11章: Ppu ----
  gb::Ppu ppu(cpu);
  bus.attach(&cpu, &ppu, nullptr, &timer, &joypad);
  check(bus.read8(0xFF44) == 0, "ch11: 初期状態の LY は 0");
  ppu.step(456);  // 1 スキャンライン分 (80 + 172 + 204 dot)
  check(bus.read8(0xFF44) == 1, "ch11: 456 dot 進めると LY が 1 に進む");
  bus.write8(0xFF44, 0x99);
  check(bus.read8(0xFF44) == 1, "ch11: LY に書いても値は変わらない");
  bus.write8(0xFF40, 0x11);  // LCD OFF
  ppu.step(70223);           // 1 フレーム (154 行 × 456 dot) に 1 dot 足りない
  bool early = ppu.frame_ready();
  ppu.step(1);
  check(!early && ppu.frame_ready(),
        "ch11: LCD が消えていても 70224 dot で 1 フレームが終わる");
  bus.write8(0xFF40, 0x91);  // LCD ON
  ppu.step(80);              // 0 行目の Mode 2 が終わる
  bool drawing = (bus.read8(0xFF41) & 0x03) == 3;
  ppu.step(456 - 80);
  check(drawing && bus.read8(0xFF44) == 1,
        "ch11: LCD を点け直すと 0 行目の先頭から始まる");

  // ---- 第12章: 背景 ----
  // ppu.cpp の SHADES と同じ値 (SHADES は ppu.cpp の外からは見えない)
  constexpr uint32_t kWhite = 0xFFE0F8D0u, kLight = 0xFF88C070u,
                     kDark = 0xFF346856u, kBlack = 0xFF081820u;
  // LY は 1 なので、次の 456 dot で描かれるのは 1 行目。SCX/SCY は 0 なので、
  // マップ左上のタイルの中の行 1 (タイル先頭 + 2 バイト目から) が映る。
  bus.write8(0xFF47, 0xE4);  // BGP: 色番号 0,1,2,3 → 白,薄,濃,黒
  bus.write8(0xFF40, 0x91);  // LCD ON / $8000 方式 / マップ $9800 / BG ON
  bus.write8(0x9800, 0x01);  // マップの左上にタイル 1 を置く
  bus.write8(0x8012, 0x55);  // タイル 1 ($8010) の行 1 の lo = 2 進で 01010101
  bus.write8(0x8013, 0x33);  // タイル 1 ($8010) の行 1 の hi = 2 進で 00110011
  ppu.step(456);
  {
    const uint32_t* row = ppu.framebuffer() + gb::Ppu::W * 1;
    check(row[0] == kWhite && row[1] == kLight && row[2] == kDark &&
              row[3] == kBlack,
          "ch12: lo=$55, hi=$33 の行が色番号 0,1,2,3 の色で描かれる");
  }
  // 次は 2 行目。$8800 方式ではタイル番号 $80 (int8_t で -128) が $8800 を指す
  bus.write8(0xFF40, 0x81);  // LCD ON / $8800 方式 / マップ $9800 / BG ON
  bus.write8(0x9800, 0x80);  // マップの左上にタイル $80 を置く
  bus.write8(0x8804, 0xFF);  // タイル $80 ($8800) の行 2: 全ピクセル色番号 3
  bus.write8(0x8805, 0xFF);
  ppu.step(456);
  check(ppu.framebuffer()[gb::Ppu::W * 2] == kBlack,
        "ch12: $8800 方式でタイル番号 $80 が $8800 のタイルを指す");

  std::printf("\n%s (%d/%d PASS)\n", g_fail == 0 ? "ALL PASS" : "FAILED",
              g_total - g_fail, g_total);
  return g_fail == 0 ? 0 : 1;
}

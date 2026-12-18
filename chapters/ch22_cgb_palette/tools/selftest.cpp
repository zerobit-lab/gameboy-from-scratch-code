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
#include "gb/system.hpp"
#include "gb/timer.hpp"

namespace {

int g_total = 0;
int g_fail = 0;

// テストフレームワークは持ち込まず、PASS/FAIL を数えるだけの関数で済ませる。
// 章が進むたびに main へ 1 行ずつ足していける軽さを優先している。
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
    auto s = cpu.save_state();
    check(s.pc == 0x0100, "ch4: reset() 直後の PC が $0100");
    check(s.a == 0x01 && s.f == 0xB0, "ch4: reset() 直後の AF が起動直後値");
    check(s.sp == 0xFFFE, "ch4: reset() 直後の SP が $FFFE");
  }
  cpu.step();
  {
    auto s = cpu.save_state();
    check(s.pc == 0x0101, "ch4: NOP を1回 step() すると PC が $0101 に進む");
  }

  // ---- 第10章: Timer / Joypad ----
  gb::Timer timer(cpu);
  gb::Joypad joypad(cpu);
  bus.attach(&cpu, nullptr, nullptr, &timer, &joypad);

  // タイマを最速 (262144 Hz) で回し、IF のタイマビットが立つまでの時間を測る
  bus.write8(0xFF07, 0x05);  // TAC = enable | 01
  long long t = 0;
  while ((bus.read8(0xFF0F) & 0x04) == 0 && t < 1'000'000) {
    int c = cpu.step();
    timer.step(c);
    t += c;
  }
  check((bus.read8(0xFF0F) & 0x04) != 0,
        "ch10: Timer IRQ がタイムアウト前に立つ");

  // bit3 が 1 のときに DIV へ書き込むと、bit3 が 1→0 に落ちて TIMA が 1 進む
  bus.write8(0xFF04, 0);  // カウンタを 0 にそろえる
  bus.write8(0xFF05, 0);  // TIMA = 0
  timer.step(12);         // カウンタ = 12 (bit3 = 1)。立下りはまだ来ない
  bus.write8(0xFF04, 0);  // DIV リセットで bit3 が 1→0
  check(bus.read8(0xFF05) == 1, "ch10: DIV 書込みで選択ビットが落ちると TIMA が進む");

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

  // ---- 第13章: Window と OBJ ----
  // LY は 3。Window のマップは $9C00 にして、BG のマップ ($9800) と区別する
  bus.write8(0x9C00, 0x02);  // Window のマップの左上にタイル 2 を置く
  bus.write8(0x8020, 0xFF);  // タイル 2 ($8020) の行 0: 全ピクセル色番号 3
  bus.write8(0x8021, 0xFF);
  bus.write8(0x8022, 0xFF);  // タイル 2 の行 1: 全ピクセル色番号 1
  bus.write8(0x8023, 0x00);
  bus.write8(0x8026, 0x00);  // タイル 2 の行 3: 全ピクセル色番号 2
  bus.write8(0x8027, 0xFF);
  bus.write8(0xFF4A, 0);  // WY = 0
  bus.write8(0xFF4B, 7);  // WX = 7 (画面の左端)
  bus.write8(0xFF40, 0xF1);  // LCD ON / Window マップ $9C00 / Window ON
  ppu.step(456);  // 3 行目を描く
  check(ppu.framebuffer()[gb::Ppu::W * 3] == kBlack,
        "ch13: 初めて Window を描く行には Window の行 0 が映る");
  bus.write8(0xFF40, 0xD1);  // 4 行目は Window OFF
  ppu.step(456);
  bus.write8(0xFF40, 0xF1);  // 5 行目で Window ON に戻す
  ppu.step(456);
  check(ppu.framebuffer()[gb::Ppu::W * 5] == kLight,
        "ch13: Window を消した行では行カウンタが進まず、続きの行 1 が映る");
  // OBJ 0 を 6 行目の左端に置く。タイル 3 の行 0・1 は左端の 1 ピクセルだけ
  // 色番号 0 (透明) で、残りは色番号 1
  bus.write8(0x8030, 0x7F);  // タイル 3 ($8030) の行 0
  bus.write8(0x8031, 0x00);
  bus.write8(0x8032, 0x7F);  // タイル 3 の行 1
  bus.write8(0x8033, 0x00);
  bus.write8(0xFE00, 6 + 16);  // OBJ 0 の Y (画面の 6 行目)
  bus.write8(0xFE01, 0 + 8);  // X (画面の左端)
  bus.write8(0xFE02, 0x03);  // タイル 3
  bus.write8(0xFE03, 0x00);  // 属性: bit7 = 0 / OBP0
  // OBP0: 色番号 0 → 黒、1 → 薄。透明にし忘れると左端に黒が出る
  bus.write8(0xFF48, 0xE7);
  bus.write8(0xFF40, 0xF3);  // さらに OBJ ON
  ppu.step(456);  // 6 行目。Window は行 2 (全ピクセル色番号 0) を描く
  {
    const uint32_t* row = ppu.framebuffer() + gb::Ppu::W * 6;
    check(row[0] == kWhite && row[1] == kLight,
          "ch13: OBJ の色番号 0 は透明で、下の Window が見える");
  }
  bus.write8(0xFE03, 0x80);  // 属性 bit7 = 1: 色番号 1-3 の BG/Window の後ろへ
  ppu.step(456);  // 7 行目。Window は行 3 (全ピクセル色番号 2) を描く
  check(ppu.framebuffer()[gb::Ppu::W * 7 + 1] == kDark,
        "ch13: 属性 bit7 の OBJ は色番号 1-3 の Window の後ろに隠れる");

  // ---- 第14章: STAT 割り込み ----
  // LY は 8。LYC 一致 (bit6) と HBlank (bit3) の 2 つを割り込み源にする
  bus.write8(0xFF45, 9);  // LYC = 9
  bus.write8(0xFF41, 0x48);  // STAT: LYC 一致と HBlank で割り込み
  ppu.step(456);  // 8 行目を進める。LY が 9 になり、LYC と一致する
  bus.write8(0xFF0F, 0x00);  // ここまでの割り込み要求を消す
  ppu.step(456);  // 9 行目: LYC 一致が続いたまま HBlank に入る
  check((bus.read8(0xFF0F) & 0x02) == 0,
        "ch14: STAT 線が High のまま HBlank に入っても割り込みは出ない");
  ppu.step(456);  // 10 行目: LYC とは不一致。HBlank で線が立ち上がる
  check((bus.read8(0xFF0F) & 0x02) != 0,
        "ch14: STAT 線が Low から High に変わると割り込みが出る");

  // ---- 第15章: MBC ----
  // 128KiB (16KiB × 8 バンク) の合成 ROM。各バンクの先頭にバンク番号を書いておく
  {
    std::vector<uint8_t> rom(8 * 0x4000, 0x00);
    for (int b = 0; b < 8; ++b) rom[b * 0x4000] = uint8_t(b);
    rom[0x0148] = 0x02;  // ROM サイズ: 128KiB
    rom[0x0147] = 0x01;  // カートリッジ種別: MBC1
    auto mbc1_cart = gb::Cartridge::from_bytes(rom);
    gb::Bus mbc1_bus(mbc1_cart);
    mbc1_bus.write8(0x2000, 0x02);  // ROM バンク番号 = 2
    check(mbc1_bus.read8(0x4000) == 2,
          "ch15: MBC1 で $2000 に 2 を書くと $4000 にバンク 2 が見える");
    mbc1_bus.write8(0x2000, 0x00);  // ROM バンク番号 = 0
    check(mbc1_bus.read8(0x4000) == 1,
          "ch15: MBC1 でバンク 0 を指定するとバンク 1 に読み替わる");
    rom[0x0147] = 0x19;  // カートリッジ種別: MBC5
    auto mbc5_cart = gb::Cartridge::from_bytes(rom);
    gb::Bus mbc5_bus(mbc5_cart);
    mbc5_bus.write8(0x2000, 0x00);  // ROM バンク番号 = 0
    check(mbc5_bus.read8(0x4000) == 0,
          "ch15: MBC5 ではバンク 0 を指定するとバンク 0 がそのまま見える");
  }

  // ---- 第19章: バッテリーセーブ ----
  // 電池付きの合成 ROM で、SRAM の中身が .sav を通して次の起動に残るかを見る
  {
    auto rom = make_test_rom();
    rom[0x0147] = 0x03;  // カートリッジ種別: MBC1+RAM+BATTERY
    rom[0x0149] = 0x02;  // RAM サイズ: 8KiB
    const char* sav = "selftest_battery.sav";
    {
      gb::System sys1(gb::Cartridge::from_bytes(rom));
      sys1.bus().write8(0x0000, 0x0A);  // RAM を有効にする
      sys1.bus().write8(0xA000, 0x5A);  // SRAM の先頭に書く
      sys1.save_battery(sav);
    }
    gb::System sys2(gb::Cartridge::from_bytes(rom));  // 電源を入れ直す
    sys2.load_battery(sav);
    sys2.bus().write8(0x0000, 0x0A);
    check(sys2.bus().read8(0xA000) == 0x5A,
          "ch19: save_battery で保存した SRAM が load_battery で戻る");
    std::remove(sav);
  }

  // ---- 第21章: CGB の検出とダブルスピード ----
  gb::Cpu cgb_cpu(bus);  // CGB モードの CPU を別に用意する
  cgb_cpu.set_cgb(true);
  cgb_cpu.reset();
  check(cgb_cpu.save_state().a == 0x11,
        "ch21: CGB モードの reset() 直後の A が $11");
  // WRAM に STOP (10 00) を置き、PC をそこへ向けてから実行する
  bus.write8(0xC100, 0x10);
  bus.write8(0xC101, 0x00);
  {
    auto s = cgb_cpu.save_state();
    s.pc = 0xC100;
    cgb_cpu.load_state(s);
  }
  cgb_cpu.write_key1(0x01);  // KEY1 bit0: 次の STOP で速度を切り替える
  cgb_cpu.step();
  check(cgb_cpu.double_speed() && (cgb_cpu.read_key1() & 0x81) == 0x80,
        "ch21: KEY1 bit0 を立てて STOP を実行すると倍速になり、予約は消える");

  // ---- 第22章: カラーパレットと VRAM バンク ----
  gb::Ppu cgb_ppu(cpu);  // CGB モードの PPU を別に用意する
  cgb_ppu.set_cgb(true);
  cgb_ppu.write_reg(0xFF68, 0x80);  // BCPS: 0 番地から、自動加算あり
  cgb_ppu.write_reg(0xFF69, 0x1F);  // パレット 0 の色 0 の下位バイト
  cgb_ppu.write_reg(0xFF69, 0x7C);  // 同じ色の上位バイト
  check(cgb_ppu.read_reg(0xFF68) == 0x82,
        "ch22: BCPS の bit7 を立てると BCPD に書くたびに番地が進む");
  cgb_ppu.write_reg(0xFF68, 0x00);  // 番地を 0 に戻す
  check(cgb_ppu.read_reg(0xFF69) == 0x1F,
        "ch22: BCPD に書いた値が BCPD から読み戻せる");
  cgb_ppu.write_reg(0xFF4F, 1);  // VBK: バンク 1
  cgb_ppu.write_vram(0x8000, 0xAB);
  cgb_ppu.write_reg(0xFF4F, 0);  // VBK: バンク 0
  bool bank0_untouched = cgb_ppu.read_vram(0x8000) == 0x00;
  cgb_ppu.write_reg(0xFF4F, 1);
  check(bank0_untouched && cgb_ppu.read_vram(0x8000) == 0xAB,
        "ch22: VRAM バンク 1 に書いた値はバンク 1 にだけ入る");

  std::printf("\n%s (%d/%d PASS)\n", g_fail == 0 ? "ALL PASS" : "FAILED",
              g_total - g_fail, g_total);
  return g_fail == 0 ? 0 : 1;
}

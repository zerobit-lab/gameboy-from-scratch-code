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
  // OBJ 1 を 4 ピクセル右にずらして重ねる。X が大きいので OBJ 0 より奥になる
  bus.write8(0xFE04, 6 + 16);  // OBJ 1 の Y (OBJ 0 と同じ高さ)
  bus.write8(0xFE05, 4 + 8);  // X (画面の 4 列目)
  bus.write8(0xFE06, 0x03);  // タイル 3
  bus.write8(0xFE07, 0x00);  // 属性: bit7 = 0 / OBP0
  ppu.step(456);  // 7 行目。Window は行 3 (全ピクセル色番号 2) を描く
  {
    const uint32_t* row = ppu.framebuffer() + gb::Ppu::W * 7;
    check(row[1] == kDark,
          "ch13: 属性 bit7 の OBJ は色番号 1-3 の Window の後ろに隠れる");
    check(row[5] == kDark && row[8] == kLight,
          "ch13: 手前の OBJ が後ろに隠れても、奥の OBJ は代わりに見えない");
  }
  // LCD を切って点け直すと、また 0 行目から描き始める
  bus.write8(0xFF40, 0x71);  // LCD OFF
  bus.write8(0xFF40, 0xF1);  // LCD ON / Window ON / OBJ OFF
  ppu.step(456);  // 0 行目
  check(ppu.framebuffer()[0] == kBlack,
        "ch13: LCD を点け直すと Window は行 0 から描き直される");
  bus.write8(0xFF4A, 143);  // Window が始まったあとで WY を下へ動かす
  ppu.step(456);  // 1 行目
  check(ppu.framebuffer()[gb::Ppu::W * 1] == kLight,
        "ch13: 始まった Window は WY を書き換えても続く");
  // もう一度点け直し、今度は Window が始まる前に WY を上へ動かす
  bus.write8(0xFF40, 0x71);  // LCD OFF
  bus.write8(0xFF40, 0xF1);  // LCD ON
  ppu.step(456 * 7);  // 0-6 行目。WY = 143 とはまだ等しくない
  bus.write8(0xFF4A, 3);  // 3 行目はもう過ぎている
  ppu.step(456);  // 7 行目
  check(ppu.framebuffer()[0] == kWhite &&
            ppu.framebuffer()[gb::Ppu::W * 7] == kWhite,
        "ch13: WY の行より前や、過ぎた行に WY を動かしたときは、始まらない");

  // ---- 第14章: STAT 割り込み ----
  // LY は 8。LYC 一致 (bit6) と HBlank (bit3) の 2 つを割り込み源にする
  bus.write8(0xFF45, 9);  // LYC = 9
  bus.write8(0xFF41, 0x48);  // STAT: LYC 一致と HBlank で割り込み
  ppu.step(455);             // 8 行目の HBlank まで進める
  bus.write8(0xFF0F, 0x00);  // その HBlank で出た割り込み要求を消す
  ppu.step(1);               // 9 行目に入り、LYC と一致する
  bool lyc_irq = (bus.read8(0xFF0F) & 0x02) != 0;
  bus.write8(0xFF0F, 0x00);
  ppu.step(456);  // 9 行目: LYC 一致が続いたまま HBlank に入る
  check(lyc_irq && (bus.read8(0xFF0F) & 0x02) == 0,
        "ch14: LYC と一致した行では、行の頭で 1 回だけ割り込みが出る");
  ppu.step(456);  // 10 行目: LYC とは不一致。HBlank で線が立ち上がる
  check((bus.read8(0xFF0F) & 0x02) != 0,
        "ch14: STAT 線が Low から High に変わると割り込みが出る");
  // Mode 2 (bit5) だけを割り込み源にして、LCD を点け直す
  bus.write8(0xFF40, 0x11);  // LCD OFF
  bus.write8(0xFF41, 0x20);  // STAT: Mode 2 で割り込み
  bus.write8(0xFF0F, 0x00);
  bus.write8(0xFF40, 0x91);  // LCD ON
  ppu.step(455);             // 0 行目の終わりの 1 dot 手前まで
  bool line0_irq = (bus.read8(0xFF0F) & 0x02) != 0;
  ppu.step(1);  // 1 行目の Mode 2 に入る
  check(!line0_irq && (bus.read8(0xFF0F) & 0x02) != 0,
        "ch14: LCD を点けた直後の 0 行目では Mode 2 の割り込みが出ない");

  // ---- 第15章: MBC ----
  // 128KiB (16KiB × 8 バンク) の合成 ROM。各バンクの先頭にバンク番号を書いておく
  {
    std::vector<uint8_t> rom(8 * 0x4000, 0x00);
    for (int bank = 0; bank < 8; ++bank) rom[bank * 0x4000] = uint8_t(bank);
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
    const char* sav = "selftest_sram.sav";
    {
      gb::System sys1(gb::Cartridge::from_bytes(rom));
      sys1.bus().write8(0x0000, 0x0A);  // RAM を有効にする
      sys1.bus().write8(0xA000, 0x5A);  // SRAM の先頭に書く
      sys1.save_sram(sav);
    }
    gb::System sys2(gb::Cartridge::from_bytes(rom));  // 電源を入れ直す
    sys2.load_sram(sav);
    sys2.bus().write8(0x0000, 0x0A);
    check(sys2.bus().read8(0xA000) == 0x5A,
          "ch19: save_sram で保存した SRAM が load_sram で戻る");
    std::remove(sav);
  }

  // ---- 第21章: CGB の検出と倍速モード ----
  gb::Cpu cgb_cpu(bus);  // CGB モードの CPU を別に用意する
  cgb_cpu.set_cgb(true);
  cgb_cpu.reset();
  check(cgb_cpu.save_state().a == 0x11,
        "ch21: CGB モードの reset() 直後の A が $11");
  // WRAM に STOP (10 00) を置き、PC をそこへ向けてから実行する
  bus.write8(0xC100, 0x10);
  bus.write8(0xC101, 0x00);
  {
    auto state = cgb_cpu.save_state();
    state.pc = 0xC100;
    cgb_cpu.load_state(state);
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

  // ---- 第23章: VRAM への DMA ----
  // 転送先を VRAM の最後の 16 バイト ($9FF0) にして、32 バイト転送する
  {
    auto rom = make_test_rom();
    rom[0x0143] = 0x80;  // CGB 対応
    gb::System sys(gb::Cartridge::from_bytes(rom));
    auto& cgb_bus = sys.bus();
    for (int i = 0; i < 48; ++i)
      cgb_bus.write8(uint16_t(0xC000 + i), uint8_t(i + 1));
    cgb_bus.write8(0xFF4F, 1);  // VBK: バンク 1
    cgb_bus.write8(0xFF51, 0xC0);  // 転送元 $C000
    cgb_bus.write8(0xFF52, 0x00);
    cgb_bus.write8(0xFF53, 0x1F);  // 転送先 $9FF0
    cgb_bus.write8(0xFF54, 0xF0);
    cgb_bus.write8(0xFF55, 0x01);  // (1 + 1) × 16 バイト
    check(cgb_bus.read8(0x9FF0) == 1 && cgb_bus.read8(0x9FFF) == 16 &&
              cgb_bus.read8(0xFF55) == 0xFF,
          "ch23: General DMA が転送元の内容を VRAM に写す");
    check(cgb_bus.read8(0x8000) == 17 && cgb_bus.read8(0xFE00) == 0x00,
          "ch23: $9FFF の次は $8000 に戻り、VRAM の外へは書かない");

    // HBlank DMA で $C000 から $9000 へ 48 バイト。1 回写したところで止める
    cgb_bus.write8(0xFF51, 0xC0);  // 転送元 $C000
    cgb_bus.write8(0xFF52, 0x00);
    cgb_bus.write8(0xFF53, 0x10);  // 転送先 $9000
    cgb_bus.write8(0xFF54, 0x00);
    cgb_bus.write8(0xFF55, 0x82);  // HBlank DMA、(2 + 1) × 16 バイト
    cgb_bus.hdma_hblank();
    check(cgb_bus.read8(0x900F) == 16 && cgb_bus.read8(0x9010) == 0 &&
              cgb_bus.read8(0xFF55) == 0x01,
          "ch23: HBlank DMA は 1 回の HBlank で 16 バイトだけ写す");
    cgb_bus.write8(0xFF55, 0x00);  // 中断する
    cgb_bus.hdma_hblank();
    check(cgb_bus.read8(0x9010) == 0 && cgb_bus.read8(0xFF55) == 0x81,
          "ch23: 中断した HBlank DMA は進まず、$FF55 に残りの数が残る");
    cgb_bus.write8(0xFF55, 0x81);  // 残りの 32 バイトを予約し直す
    sys.run_one_frame();
    check(cgb_bus.read8(0x902F) == 48 && cgb_bus.read8(0xFF55) == 0xFF,
          "ch23: 1 フレーム進めると残りが写り、$FF55 が $FF になる");
  }

  std::printf("\n%s (%d/%d PASS)\n", g_fail == 0 ? "ALL PASS" : "FAILED",
              g_total - g_fail, g_total);
  return g_fail == 0 ? 0 : 1;
}

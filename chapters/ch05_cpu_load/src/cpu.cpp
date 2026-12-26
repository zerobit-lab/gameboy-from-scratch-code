#include "gb/cpu.hpp"

#include "gb/bus.hpp"

namespace gb {

// 本書はブート ROM を実行しないので、代わりに「ブート ROM が終わった直後の
// レジスタ」を直接置く。ゲームはこの値を前提に書かれていて、A に残る値
// (DMG なら 0x01、CGB なら 0x11) で本体を見分ける ROM もある。
void Cpu::reset() {
  a_ = 0x01;
  flags_ = 0xB0;  // DMG ブート ROM 終了直後の値 (Pan Docs)
  b_ = 0x00;
  c_ = 0x13;
  d_ = 0x00;
  e_ = 0xD8;
  h_ = 0x01;
  l_ = 0x4D;
  sp_ = 0xFFFE;
  pc_ = 0x0100;  // エントリポイントは $0100
  ime_ = false;
  halted_ = false;
  ime_pending_ = false;
  halt_bug_ = false;
}

// CPU がオペコードやオペランドを 1 バイト読むときに必ず使う関数。普通は読んだら
// PC を 1 進めるが、halt バグのときだけ 1 回進めない (第 9 章)。
uint8_t Cpu::fetch8() {
  uint8_t value = bus_.read8(pc_);
  if (halt_bug_) {
    halt_bug_ = false;
  }  // halt バグ: PC を進めない
  else {
    ++pc_;
  }
  return value;
}
uint16_t Cpu::fetch16() {
  uint16_t lo = fetch8();  // リトルエンディアン: 下位が先
  uint16_t hi = fetch8();
  return uint16_t(hi << 8 | lo);
}

// スタックは $FFFE から下へ伸びる。push は先に SP を 2 減らしてから 16bit を
// 書き、pop はその逆順。バイトの並べ方は write16/read16 側で処理する。
void Cpu::push16(uint16_t value) {
  sp_ -= 2;  // スタックは下位アドレスへ伸びる
  bus_.write16(sp_, value);
}
uint16_t Cpu::pop16() {
  uint16_t value = bus_.read16(sp_);
  sp_ += 2;
  return value;
}

// opcode の sss / ddd (3bit) から実レジスタへの対応表。6 番だけが
// レジスタではなく「HL の指すメモリ」で、その処理もこの 2 関数に入れたので、
// cpu_table.cpp の LD r,r' と ALU r が範囲 if だけで書ける。
constexpr int REG_B = 0, REG_C = 1, REG_D = 2, REG_E = 3;
constexpr int REG_H = 4, REG_L = 5, REG_MEM_HL = 6, REG_A = 7;

uint8_t Cpu::read_r8(int reg) {
  switch (reg & 7) {
    case REG_B:
      return b_;
    case REG_C:
      return c_;
    case REG_D:
      return d_;
    case REG_E:
      return e_;
    case REG_H:
      return h_;
    case REG_L:
      return l_;
    case REG_MEM_HL:
      return bus_.read8(hl());  // 6 番は (HL): メモリ間接
    case REG_A:
      return a_;
  }
  return 0;
}
void Cpu::write_r8(int reg, uint8_t value) {
  switch (reg & 7) {
    case REG_B:
      b_ = value;
      break;
    case REG_C:
      c_ = value;
      break;
    case REG_D:
      d_ = value;
      break;
    case REG_E:
      e_ = value;
      break;
    case REG_H:
      h_ = value;
      break;
    case REG_L:
      l_ = value;
      break;
    case REG_MEM_HL:
      bus_.write8(hl(), value);
      break;  // 6 番は (HL): メモリ間接
    case REG_A:
      a_ = value;
      break;
  }
}

// CPU の状態はレジスタと 4 つの内部フラグだけなので、値を並べただけの構造体で
// 出し入れできる。selftest が値を調べたり、好きな番地から実行を始めたりするのに
// 使う。
Cpu::State Cpu::save_state() const {
  return {a_, flags_, b_,  c_,   d_,      e_,           h_,
          l_, sp_,    pc_, ime_, halted_, ime_pending_, halt_bug_};
}
void Cpu::load_state(const State& state) {
  a_ = state.a;
  flags_ = state.f;
  b_ = state.b;
  c_ = state.c;
  d_ = state.d;
  e_ = state.e;
  h_ = state.h;
  l_ = state.l;
  sp_ = state.sp;
  pc_ = state.pc;
  ime_ = state.ime;
  halted_ = state.halted;
  ime_pending_ = state.ime_pending;
  halt_bug_ = state.halt_bug;
}

int Cpu::service_interrupt() {
  // 割り込みは第 9 章で実装する。それまでは「何も起きない」。
  return 0;
}

// 1 命令ぶん進めて、消費した T-cycle を返す。上位のメインループはこの
// 戻り値のぶんだけ PPU・APU・タイマを進めるので、この関数がエミュレータ全体の
// 時間の基準になる。順番にも意味があり、割り込みを受け付けるのは命令と命令の
// 間だけ。
int Cpu::step() {
  int cycles = service_interrupt();
  if (cycles) return cycles;

  if (halted_) return 4;  // HALT 中は時間だけ進める

  bool after_ei = ime_pending_;  // 直前の命令が EI だったか
  uint8_t op = fetch8();
  cycles = execute(op);
  // EI は次の 1 命令が終わってから効く。その命令が DI なら予約は消えている
  if (after_ei && ime_pending_) {
    ime_pending_ = false;
    ime_ = true;
  }
  return cycles;
}

}  // namespace gb

#include "gb/cpu.hpp"

#include "gb/bus.hpp"

namespace gb {

// 本書はブート ROM を実行しないので、代わりに「ブート ROM が終わった直後の
// レジスタ」を直接置く。ゲームはこの値を前提に書かれていて、A に残る値
// (DMG なら 0x01、CGB なら 0x11) で本体を見分ける ROM もある。
void Cpu::reset() {
  a_ = 0x01;
  f_ = 0xB0;  // DMG ブート ROM 終了直後の値 (Pan Docs)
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

// CPU がオペコードやオペランドを 1 バイト読む唯一の入口。読んだら PC を
// 1 進める——のが普通だが、halt バグのときだけ 1 回進めない (第 9 章)。
uint8_t Cpu::fetch8() {
  uint8_t v = bus_.read8(pc_);
  if (halt_bug_) {
    halt_bug_ = false;
  }  // halt バグ: PC を進めない
  else {
    ++pc_;
  }
  return v;
}
uint16_t Cpu::fetch16() {
  uint16_t lo = fetch8();  // リトルエンディアン: 下位が先
  uint16_t hi = fetch8();
  return uint16_t(hi << 8 | lo);
}

// スタックは $FFFE から下へ伸びる。push は先に SP を 2 減らしてから 16bit を
// 書き、pop はその逆順。バイトの並べ方は write16/read16 側で処理する。
void Cpu::push16(uint16_t v) {
  sp_ -= 2;  // スタックは下位アドレスへ伸びる
  bus_.write16(sp_, v);
}
uint16_t Cpu::pop16() {
  uint16_t v = bus_.read16(sp_);
  sp_ += 2;
  return v;
}

// 条件番号 0-3 は opcode の bit4-3 そのもの。JR/JP/CALL/RET の条件付き版が
// この 1 本を共有するので、条件分岐の実装は各命令では 1 行で済む。
bool Cpu::cc(int idx) const {
  switch (idx & 3) {
    case 0:
      return !flag(FZ);  // NZ
    case 1:
      return flag(FZ);  // Z
    case 2:
      return !flag(FC);  // NC
    case 3:
      return flag(FC);  // C
  }
  return false;
}

// opcode の sss / ddd (3bit) から実レジスタへの対応表。6 番だけがレジスタで
// はなく「HL の指すメモリ」で、その面倒をこの 2 関数に閉じ込めたおかげで、
// cpu_table.cpp の LD r,r' と ALU r が範囲 if だけで書ける。
uint8_t Cpu::read_r8(int i) {
  switch (i & 7) {
    case 0:
      return b_;
    case 1:
      return c_;
    case 2:
      return d_;
    case 3:
      return e_;
    case 4:
      return h_;
    case 5:
      return l_;
    case 6:
      return bus_.read8(hl());  // 6 番は (HL): メモリ間接
    case 7:
      return a_;
  }
  return 0;
}
void Cpu::write_r8(int i, uint8_t v) {
  switch (i & 7) {
    case 0:
      b_ = v;
      break;
    case 1:
      c_ = v;
      break;
    case 2:
      d_ = v;
      break;
    case 3:
      e_ = v;
      break;
    case 4:
      h_ = v;
      break;
    case 5:
      l_ = v;
      break;
    case 6:
      bus_.write8(hl(), v);
      break;  // 6 番は (HL): メモリ間接
    case 7:
      a_ = v;
      break;
  }
}

// セーブステート用。CPU の状態はレジスタと 4 つの内部フラグだけなので、素朴な
// 構造体へ丸ごと出し入れできる。第 19 章で System がこれをファイルへ書き出す。
Cpu::State Cpu::save_state() const {
  return {a_, f_,  b_,  c_,   d_,      e_,           h_,
          l_, sp_, pc_, ime_, halted_, ime_pending_, halt_bug_};
}
void Cpu::load_state(const State& s) {
  a_ = s.a;
  f_ = s.f;
  b_ = s.b;
  c_ = s.c;
  d_ = s.d;
  e_ = s.e;
  h_ = s.h;
  l_ = s.l;
  sp_ = s.sp;
  pc_ = s.pc;
  ime_ = s.ime;
  halted_ = s.halted;
  ime_pending_ = s.ime_pending;
  halt_bug_ = s.halt_bug;
}

int Cpu::service_interrupt() {
  // 割り込みは第 9 章で実装する。それまでは「何も起きない」。
  return 0;
}

// 1 命令ぶん進めて、消費した T-cycle を返す。上位のメインループはこの戻り値の
// ぶんだけ PPU・APU・タイマを進めるので、この関数がエミュレータ全体の時間の
// 基準になる。順番にも意味があり、割り込みの受付は命令の切れ目 = ここだけ。
int Cpu::step() {
  if (ime_pending_) {
    ime_pending_ = false;
    ime_ = true;
  }  // EI は 1 命令遅れて効く

  int t = service_interrupt();
  if (t) return t;

  if (halted_) return 4;  // HALT 中は時間だけ進める

  uint8_t op = fetch8();
  return execute(op);
}

}  // namespace gb

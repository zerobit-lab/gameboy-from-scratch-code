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
  // CGB モードではブート ROM が A=0x11 を残す。ゲームはこれを見て CGB
  // を検出する。
  if (cgb_) a_ = 0x11;
}

// 各チップ (PPU・タイマ・シリアル・ジョイパッド) が割り込みを要求するときに呼ぶ
// 関数。割り込み処理へ実際にジャンプするかどうかを決めるのは
// service_interrupt()。
void Cpu::request_interrupt(int bit) {
  uint8_t requested = bus_.read8(0xFF0F);
  bus_.write8(0xFF0F, uint8_t(requested | (1 << bit)));  // IF のビットを立てる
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

// 条件番号 0-3 は opcode の bit4-3 そのもの。JR/JP/CALL/RET の条件付き版が
// この 1 つを共有するので、条件分岐の実装は各命令では 1 行で済む。
constexpr int COND_NZ = 0, COND_Z = 1, COND_NC = 2, COND_C = 3;

bool Cpu::cc(int cond) const {
  switch (cond & 3) {
    case COND_NZ:
      return !flag(FZ);
    case COND_Z:
      return flag(FZ);
    case COND_NC:
      return !flag(FC);
    case COND_C:
      return flag(FC);
  }
  return false;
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

// 8bit ALU (算術論理演算装置)。片方の入力は常に A で、結果も A へ戻る。
// H (ハーフキャリー) は「下位 4bit で桁上り / 借りが出たか」。carry は、
// ADC/SBC のとき、しかも C が立っているときだけ 1 になる。
void Cpu::alu_add(uint8_t value, bool with_carry) {
  int carry = (with_carry && flag(FC)) ? 1 : 0;
  int result = a_ + value + carry;
  bool h =
      ((a_ & 0xF) + (value & 0xF) + carry) > 0xF;  // H: 下位 4bit の桁上がり
  bool c = result > 0xFF;
  a_ = uint8_t(result);
  set_flags(a_ == 0, false, h, c);
}
void Cpu::alu_sub(uint8_t value, bool with_carry, bool only_compare) {
  int carry = (with_carry && flag(FC)) ? 1 : 0;
  int result = int(a_) - int(value) - carry;
  bool h =
      (int(a_ & 0xF) - int(value & 0xF) - carry) < 0;  // H: 下位 4bit の借り
  bool c = result < 0;
  uint8_t result8 = uint8_t(result & 0xFF);
  set_flags(result8 == 0, true, h, c);
  if (!only_compare) a_ = result8;  // CP は結果を捨てる SUB
}
void Cpu::alu_and(uint8_t value) {
  a_ &= value;
  set_flags(a_ == 0, false, true, false);
}  // AND だけ H=1 (SM83 の仕様)
void Cpu::alu_xor(uint8_t value) {
  a_ ^= value;
  set_flags(a_ == 0, false, false, false);
}
void Cpu::alu_or(uint8_t value) {
  a_ |= value;
  set_flags(a_ == 0, false, false, false);
}

// ここから先は「どのフラグを変えないか」が重要。INC/DEC は C を、ADD HL は Z を
// 保存する。4 つ一括の set_flags ではなく set_flag を並べているのはそのためで、
// opcode 表の脚注で一番見落としやすい情報でもある。
uint8_t Cpu::inc8(uint8_t value) {
  uint8_t result = value + 1;
  set_flag(FZ, result == 0);
  set_flag(FN, false);
  set_flag(FH, (value & 0xF) + 1 > 0xF);  // C フラグは変えない (INC の仕様)
  return result;
}
uint8_t Cpu::dec8(uint8_t value) {
  uint8_t result = value - 1;
  set_flag(FZ, result == 0);
  set_flag(FN, true);
  set_flag(FH, (value & 0xF) == 0);  // 下位 4bit が 0 なら借りが発生
  return result;
}
void Cpu::add_hl(uint16_t value) {
  uint16_t cur = hl();  // ADD HL,rr: Z フラグは変えない
  int result = cur + value;
  bool h = ((cur & 0xFFF) + (value & 0xFFF)) > 0xFFF;
  bool c = result > 0xFFFF;
  set_hl(uint16_t(result));
  set_flag(FN, false);
  set_flag(FH, h);
  set_flag(FC, c);
}
void Cpu::add_sp_r8() {
  int8_t offset = int8_t(fetch8());
  uint16_t sp = sp_;
  int result = sp + offset;
  bool h = ((sp & 0xF) + (uint8_t(offset) & 0xF)) >
           0xF;  // H/C は下位バイトの符号なし加算で判定 (SM83 の仕様)
  bool c = ((sp & 0xFF) + (uint8_t(offset) & 0xFF)) > 0xFF;
  sp_ = uint16_t(result);
  set_flags(false, false, h, c);
}

// CB 系の回転・シフト。違いは「はみ出したビットをどこへ入れ、空いた側に何を
// 入れるか」だけ。
// A 専用版 (RLCA など) と違い、こちらは結果が 0 なら Z を立てる。
uint8_t Cpu::cb_rlc(uint8_t value) {
  uint8_t result = uint8_t((value << 1) | (value >> 7));
  set_flags(result == 0, false, false, (value & 0x80) != 0);
  return result;
}
uint8_t Cpu::cb_rrc(uint8_t value) {
  uint8_t result = uint8_t((value >> 1) | (value << 7));
  set_flags(result == 0, false, false, (value & 0x01) != 0);
  return result;
}
uint8_t Cpu::cb_rl(uint8_t value) {
  uint8_t carry = flag(FC) ? 1 : 0;
  uint8_t result = uint8_t((value << 1) | carry);
  set_flags(result == 0, false, false, (value & 0x80) != 0);
  return result;
}
uint8_t Cpu::cb_rr(uint8_t value) {
  uint8_t carry = flag(FC) ? 0x80 : 0;
  uint8_t result = uint8_t((value >> 1) | carry);
  set_flags(result == 0, false, false, (value & 0x01) != 0);
  return result;
}
uint8_t Cpu::cb_sla(uint8_t value) {
  uint8_t result = uint8_t(value << 1);
  set_flags(result == 0, false, false, (value & 0x80) != 0);
  return result;
}
uint8_t Cpu::cb_sra(uint8_t value) {
  uint8_t result =
      uint8_t((value >> 1) | (value & 0x80));  // 算術右シフト: bit7 を保つ
  set_flags(result == 0, false, false, (value & 0x01) != 0);
  return result;
}
uint8_t Cpu::cb_swap(uint8_t value) {
  uint8_t result =
      uint8_t((value << 4) | (value >> 4));  // 上位/下位ニブルを交換
  set_flags(result == 0, false, false, false);
  return result;
}
uint8_t Cpu::cb_srl(uint8_t value) {
  uint8_t result = value >> 1;
  set_flags(result == 0, false, false, (value & 0x01) != 0);
  return result;
}
void Cpu::cb_bit(int bit, uint8_t value) {
  set_flag(FZ, (value & (1 << bit)) == 0);  // BIT: 対象 bit が 0 なら Z=1
  set_flag(FN, false);
  set_flag(FH, true);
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

// 割り込みディスパッチ。IME (全体の許可)・IE ($FFFF の個別の許可)・IF ($FF0F の
// 要求中) の 3 つがそろったときだけ発生する。優先度は bit0 の VBlank が
// 最高なので、i の小さい順に調べれば優先度の順になる。
int Cpu::service_interrupt() {
  uint8_t enabled = bus_.read8(0xFFFF);
  uint8_t requested = bus_.read8(0xFF0F);
  uint8_t pending = enabled & requested & 0x1F;  // 許可と要求の両方があるもの
  if (!pending) return 0;
  halted_ = false;  // IME=0 でも HALT だけは解除される
  if (!ime_) return 0;  // IME=0 なら HALT を解除するだけでジャンプしない
  for (int i = 0; i < 5; ++i) {
    uint8_t mask = uint8_t(1 << i);
    if (pending & mask) {
      ime_ = false;  // 多重割り込みを防ぐ
      bus_.write8(0xFF0F, uint8_t(requested & ~mask));
      push16(pc_);  // 戻り番地を積む。復帰は RETI (0xD9)
      pc_ = uint16_t(0x40 + i * 8);  // ベクタ $40/$48/$50/$58/$60
      return 20;  // 割り込み受付は 20 T-cycle
    }
  }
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

#pragma once
#include <cstdint>

namespace gb {

class Bus;

// SM83 CPU コア。8bit レジスタ A/F/B/C/D/E/H/L と 16bit の SP/PC を持ち、
// メモリアクセスはすべて Bus 経由で行う (そのため Bus& を保持する)。命令の
// 実装だけは数が多いので、execute()/execute_cb() は cpu_table.cpp に分けた。
class Cpu {
 public:
  explicit Cpu(Bus& bus) : bus_(bus) {}
  void reset();
  int step();  // 1 命令実行し、消費した T-cycle を返す

  void request_interrupt(int bit);

  // CGB モード設定（System から）
  void set_cgb(bool cgb) { cgb_ = cgb; }

  // ----- CGB の倍速モード -----
  // KEY1 ($FF4D) の bit0 に 1 を書いてから STOP を実行すると CPU が 2 倍速に
  // なる。切替が起きるのは STOP のときだけなので、ここでは予約を受け取る。
  bool double_speed() const { return double_speed_; }
  uint8_t read_key1() const {
    return uint8_t(0x7E | (double_speed_ ? 0x80 : 0) | (key1_armed_ ? 0x01 : 0));
  }
  void write_key1(uint8_t value) { key1_armed_ = (value & 0x01) != 0; }

  // CPU の状態の出し入れ。CPU の状態はこの構造体がすべてで、ここに無いものは
  // 復元しなくてよい。selftest とトレーサが使う。
  struct State {
    uint8_t a, f, b, c, d, e, h, l;
    uint16_t sp, pc;
    bool ime, halted, ime_pending, halt_bug;
  };
  State save_state() const;
  void load_state(const State& state);

 private:
  Bus& bus_;

  // レジスタ実体。SM83 は 8bit レジスタを 2 個ずつ組にして 16bit としても使う
  // ので、実体は 8bit で持ち、bc()/de()/hl()/af() で組にして読み書きする。
  uint8_t a_ = 0, flags_ = 0, b_ = 0, c_ = 0, d_ = 0, e_ = 0, h_ = 0, l_ = 0;
  uint16_t sp_ = 0, pc_ = 0;
  bool ime_ = false, halted_ = false;
  // EI は 1 命令遅れて効き、HALT には実機バグがある。その 2 つを再現するため
  // の予約フラグで、第 4 章の時点ではまだ立つことがない (第 9 章で使う)。
  bool ime_pending_ = false;
  bool halt_bug_ = false;

  // CGB モードか (System が set_cgb で設定する)
  bool cgb_ = false;
  // CGB の倍速モード
  bool double_speed_ = false;  // 現在倍速か (KEY1 bit7)
  bool key1_armed_ = false;  // 次の STOP で切替る (KEY1 bit0)

  // F レジスタのビット位置。Z=結果が 0、N=直前が減算 (DAA が見る)、
  // H=下位 4bit からの繰り上がり、C=8bit からの繰り上がり。F の下位 4bit は
  // 物理的に存在せず、常に 0 として読める。
  enum FlagBit : uint8_t { FZ = 0x80, FN = 0x40, FH = 0x20, FC = 0x10 };
  bool flag(uint8_t flag_bit) const { return (flags_ & flag_bit) != 0; }
  void set_flag(uint8_t flag_bit, bool on) {
    flags_ = uint8_t(on ? (flags_ | flag_bit) : (flags_ & ~flag_bit));
  }
  void set_flags(bool z, bool n, bool h, bool c) {
    flags_ = uint8_t((z ? FZ : 0) | (n ? FN : 0) | (h ? FH : 0) | (c ? FC : 0));
  }

  // レジスタペアは名前の先の文字が上位バイト (BC なら B が上位)。メモリ上の
  // 並びがリトルエンディアンなのとは逆向きなので、混同しやすい。
  uint16_t bc() const { return uint16_t(b_) << 8 | c_; }
  uint16_t de() const { return uint16_t(d_) << 8 | e_; }
  uint16_t hl() const { return uint16_t(h_) << 8 | l_; }
  uint16_t af() const { return uint16_t(a_) << 8 | flags_; }
  void set_bc(uint16_t value) {
    b_ = uint8_t(value >> 8);
    c_ = uint8_t(value);
  }
  void set_de(uint16_t value) {
    d_ = uint8_t(value >> 8);
    e_ = uint8_t(value);
  }
  void set_hl(uint16_t value) {
    h_ = uint8_t(value >> 8);
    l_ = uint8_t(value);
  }
  void set_af(uint16_t value) {
    a_ = uint8_t(value >> 8);
    flags_ = uint8_t(value) & 0xF0;  // POP AF で何が来ても下位 4bit は 0 にする
  }

  uint8_t fetch8();  // PC の指すバイトを読んで PC を 1 進める
  uint16_t fetch16();  // 2 バイト読む (下位が先)
  int execute(uint8_t op);
  int execute_cb();
  int service_interrupt();

  // opcode の 3bit (0=B 1=C 2=D 3=E 4=H 5=L 6=(HL) 7=A) が指すレジスタを
  // 読み書きする。6 番だけはレジスタではなく HL の指すメモリになる。
  uint8_t read_r8(int reg);
  void write_r8(int reg, uint8_t value);

  void push16(uint16_t value);
  uint16_t pop16();
  bool cc(int cond) const;

  // 8bit ALU。ADD と ADC、SUB と SBC は with_carry で 1 つにまとめ、CP は
  // 「結果を捨てる SUB」なので only_compare でまとめてある。
  void alu_add(uint8_t value, bool with_carry);
  void alu_sub(uint8_t value, bool with_carry, bool only_compare);
  void alu_and(uint8_t value);
  void alu_xor(uint8_t value);
  void alu_or(uint8_t value);
  void alu_cp(uint8_t value) { alu_sub(value, false, true); }

  // フラグの扱いが例外的な 4 つ。INC/DEC は C を、ADD HL は Z を変えない。
  uint8_t inc8(uint8_t value);
  uint8_t dec8(uint8_t value);
  void add_hl(uint16_t value);
  void add_sp_r8();

  // CB プレフィックス側のビット操作。A 専用の RLCA などと違い、結果が 0 なら
  // Z を立てるのが共通の決まり。
  uint8_t cb_rlc(uint8_t value);
  uint8_t cb_rrc(uint8_t value);
  uint8_t cb_rl(uint8_t value);
  uint8_t cb_rr(uint8_t value);
  uint8_t cb_sla(uint8_t value);
  uint8_t cb_sra(uint8_t value);
  uint8_t cb_swap(uint8_t value);
  uint8_t cb_srl(uint8_t value);
  void cb_bit(int bit, uint8_t value);
};

}  // namespace gb

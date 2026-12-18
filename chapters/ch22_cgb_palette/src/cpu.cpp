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
  // CGB モードではブート ROM が A=0x11 を残す。ゲームはこれを見て CGB
  // を検出する。
  if (cgb_) a_ = 0x11;
}

// 各チップ (PPU・タイマ・シリアル・ジョイパッド) が「割り込んでほしい」と
// 申告するための入口。実際に飛ぶかどうかを決めるのは service_interrupt()。
void Cpu::request_interrupt(int bit) {
  uint8_t f = bus_.read8(0xFF0F);
  bus_.write8(0xFF0F, uint8_t(f | (1 << bit)));  // IF の該当ビットを立てるだけ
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

// 8bit ALU (算術論理演算装置)。片方の入力は常に A で、結果も A へ戻る。
// H (ハーフキャリー) は「下位 4bit で桁上り / 借りが出たか」で、
// 一見謎の判定式は 6.1 の図をそのまま式にしたもの。cy はキャリー入力で、
// ADC/SBC のとき、しかも C が立っているときだけ 1 になる。
void Cpu::alu_add(uint8_t v, bool with_carry) {
  int cy = (with_carry && flag(FC)) ? 1 : 0;
  int r = a_ + v + cy;
  bool h =
      ((a_ & 0xF) + (v & 0xF) + cy) > 0xF;  // H: 下位 4bit からの繰り上がり
  bool c = r > 0xFF;
  a_ = uint8_t(r);
  set_flags(a_ == 0, false, h, c);
}
void Cpu::alu_sub(uint8_t v, bool with_carry, bool only_compare) {
  int cy = (with_carry && flag(FC)) ? 1 : 0;
  int r = int(a_) - int(v) - cy;
  bool h = (int(a_ & 0xF) - int(v & 0xF) - cy) < 0;  // H: 下位 4bit の借り
  bool c = r < 0;
  uint8_t res = uint8_t(r & 0xFF);
  set_flags(res == 0, true, h, c);
  if (!only_compare) a_ = res;  // CP は結果を捨てる SUB
}
void Cpu::alu_and(uint8_t v) {
  a_ &= v;
  set_flags(a_ == 0, false, true, false);
}  // AND だけ H=1 (SM83 の仕様)
void Cpu::alu_xor(uint8_t v) {
  a_ ^= v;
  set_flags(a_ == 0, false, false, false);
}
void Cpu::alu_or(uint8_t v) {
  a_ |= v;
  set_flags(a_ == 0, false, false, false);
}

// ここから先は「どのフラグを変えないか」が肝。INC/DEC は C を、ADD HL は Z を
// 保存する。4 つ一括の set_flags ではなく set_flag を並べているのはそのためで、
// opcode 表の脚注で一番見落としやすい情報でもある。
uint8_t Cpu::inc8(uint8_t v) {
  uint8_t r = v + 1;
  set_flag(FZ, r == 0);
  set_flag(FN, false);
  set_flag(FH, (v & 0xF) + 1 > 0xF);  // C フラグは変えない (INC の仕様)
  return r;
}
uint8_t Cpu::dec8(uint8_t v) {
  uint8_t r = v - 1;
  set_flag(FZ, r == 0);
  set_flag(FN, true);
  set_flag(FH, (v & 0xF) == 0);  // 下位 4bit が 0 なら借りが発生
  return r;
}
void Cpu::add_hl(uint16_t v) {
  uint16_t cur = hl();  // ADD HL,rr: Z フラグは変えない
  int r = cur + v;
  bool h = ((cur & 0xFFF) + (v & 0xFFF)) > 0xFFF;
  bool c = r > 0xFFFF;
  set_hl(uint16_t(r));
  set_flag(FN, false);
  set_flag(FH, h);
  set_flag(FC, c);
}
void Cpu::add_sp_r8() {
  int8_t off = int8_t(fetch8());
  uint16_t sp = sp_;
  int r = sp + off;
  bool h = ((sp & 0xF) + (uint8_t(off) & 0xF)) >
           0xF;  // H/C は下位バイトの符号なし加算で判定 (SM83 の癖)
  bool c = ((sp & 0xFF) + (uint8_t(off) & 0xFF)) > 0xFF;
  sp_ = uint16_t(r);
  set_flags(false, false, h, c);
}

// CB 系の回転・シフト。違いは「はみ出したビットがどこへ行き、空いた側に何が
// 入るか」だけで、7.1 の図がそのまま 1 つずつの関数に対応する。A 専用版
// (RLCA など) と違い、こちらは結果が 0 なら Z を立てる。
uint8_t Cpu::cb_rlc(uint8_t v) {
  uint8_t r = uint8_t((v << 1) | (v >> 7));
  set_flags(r == 0, false, false, (v & 0x80) != 0);
  return r;
}
uint8_t Cpu::cb_rrc(uint8_t v) {
  uint8_t r = uint8_t((v >> 1) | (v << 7));
  set_flags(r == 0, false, false, (v & 0x01) != 0);
  return r;
}
uint8_t Cpu::cb_rl(uint8_t v) {
  uint8_t cy = flag(FC) ? 1 : 0;
  uint8_t r = uint8_t((v << 1) | cy);
  set_flags(r == 0, false, false, (v & 0x80) != 0);
  return r;
}
uint8_t Cpu::cb_rr(uint8_t v) {
  uint8_t cy = flag(FC) ? 0x80 : 0;
  uint8_t r = uint8_t((v >> 1) | cy);
  set_flags(r == 0, false, false, (v & 0x01) != 0);
  return r;
}
uint8_t Cpu::cb_sla(uint8_t v) {
  uint8_t r = uint8_t(v << 1);
  set_flags(r == 0, false, false, (v & 0x80) != 0);
  return r;
}
uint8_t Cpu::cb_sra(uint8_t v) {
  uint8_t r = uint8_t((v >> 1) | (v & 0x80));  // 算術右シフト: bit7 を保つ
  set_flags(r == 0, false, false, (v & 0x01) != 0);
  return r;
}
uint8_t Cpu::cb_swap(uint8_t v) {
  uint8_t r = uint8_t((v << 4) | (v >> 4));  // 上位/下位ニブルを交換
  set_flags(r == 0, false, false, false);
  return r;
}
uint8_t Cpu::cb_srl(uint8_t v) {
  uint8_t r = v >> 1;
  set_flags(r == 0, false, false, (v & 0x01) != 0);
  return r;
}
void Cpu::cb_bit(int b, uint8_t v) {
  set_flag(FZ, (v & (1 << b)) == 0);  // BIT: 対象 bit が 0 なら Z=1
  set_flag(FN, false);
  set_flag(FH, true);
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

// 割り込みディスパッチ。IME (全体スイッチ)・IE ($FFFF の個別許可)・
// IF ($FF0F の要求中) の 3 つが噛み合ったときだけ発生する。優先度は bit0 の
// VBlank が最高なので、i の小さい順に調べる形がそのまま優先度表になる。
int Cpu::service_interrupt() {
  uint8_t ie = bus_.read8(0xFFFF);
  uint8_t fl = bus_.read8(0xFF0F);
  uint8_t pending = ie & fl & 0x1F;  // 許可 (IE) かつ要求 (IF) のあるもの
  if (!pending) return 0;
  halted_ = false;  // IME=0 でも HALT だけは解除される
  if (!ime_) return 0;  // IME=0 なら起きるだけでジャンプしない
  for (int i = 0; i < 5; ++i) {
    uint8_t m = uint8_t(1 << i);
    if (pending & m) {
      ime_ = false;  // 多重割り込みを防ぐ
      bus_.write8(0xFF0F, uint8_t(fl & ~m));
      push16(pc_);  // 戻り番地を積む。復帰は RETI (0xD9)
      pc_ = uint16_t(0x40 + i * 8);  // ベクタ $40/$48/$50/$58/$60
      return 20;  // 割り込み受付は 20 T-cycle
    }
  }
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

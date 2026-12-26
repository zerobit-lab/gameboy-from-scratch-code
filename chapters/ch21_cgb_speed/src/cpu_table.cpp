// SM83 命令デコーダ — execute() と execute_cb()
//
// 256 個の opcode を 1 つずつ書き並べるのではなく、規則的なところは
// 「ビットを分解して 1 つにまとめる」、不規則なところだけ switch に並べる。
// このファイルは最終的にこう分かれる:
//
//   範囲                 | 中身               | 書き方
//   ---------------------+--------------------+----------------------
//   0x40-0x7F            | LD r, r' (64 命令) | ビット分解して 1 つに
//   0x80-0xBF            | ALU r (64 命令)    | ビット分解して 1 つに
//   0xCB xx              | CB 拡張 (256 命令) | execute_cb() へ
//   0x00-0x3F, 0xC0-0xFF | 残りの不規則な命令 | 個別の switch
//
// ビットの区切り方と番号の意味は、それぞれのブロックの表を参照。
//
// 戻り値は消費した T-cycle 数。ほとんどは「1 バイト読むごとに +4」
// 「メモリを 1 回読み書きするごとに +4」で説明がつく。各命令のコメントに
// 書いた「4+4」のような内訳はこの足し算のこと。

#include "gb/bus.hpp"
#include "gb/cpu.hpp"

namespace gb {

namespace {

// 16bit レジスタペア (BC, DE, HL, SP)
// この 0-3 は opcode の bit5-4 そのもの。LD rp,nn が 0x01/0x11/0x21/0x31、
// INC rp が 0x03/0x13/0x23/0x33 と 0x10 刻みで並ぶのは、上位ニブル (上位
// 4bit のこと) の bit1-0 がそのままこの番号になっているから。
constexpr int RP_BC = 0, RP_DE = 1, RP_HL = 2, RP_SP = 3;
constexpr int RP_AF = 3;  // PUSH と POP だけは、3 番が SP ではなく AF

}  // namespace

int Cpu::execute(uint8_t op) {
  // 「番号 → レジスタペア」の表を 2 種類用意する。番号の付け方は同じでも
  // 3 番だけが違い、rp では SP を、rp2 では AF を指す。rp2 を使うのは PUSH と
  // POP だけ。
  auto set_rp = [&](int pair, uint16_t value) {
    switch (pair & 3) {
      case RP_BC:
        set_bc(value);
        break;
      case RP_DE:
        set_de(value);
        break;
      case RP_HL:
        set_hl(value);
        break;
      case RP_SP:
        sp_ = value;
        break;
    }
  };
  // PUSH/POP 用のレジスタペア（3 番が SP でなく AF になる点に注意）。
  // スタックに SP 自身を積んでも意味が無い一方、フラグごと退避したい場面は
  // 多い。だから PUSH/POP のときだけ 3 番が AF に差し替わる。
  auto get_rp2 = [&](int pair) -> uint16_t {
    switch (pair & 3) {
      case RP_BC:
        return bc();
      case RP_DE:
        return de();
      case RP_HL:
        return hl();
      case RP_AF:
        return af();
    }
    return 0;
  };
  auto set_rp2 = [&](int pair, uint16_t value) {
    switch (pair & 3) {
      case RP_BC:
        set_bc(value);
        break;
      case RP_DE:
        set_de(value);
        break;
      case RP_HL:
        set_hl(value);
        break;
      case RP_AF:
        set_af(value);
        break;
    }
  };

  // -------- 0xCB プレフィックス --------
  // 8bit の opcode は 256 個しか無い。足りないぶんは、0xCB の次の 1 バイトを
  // 別の表の opcode として読むことで増やす。これがプレフィックス方式で、
  // ビット操作系の 256 命令はすべて execute_cb() 側にまとめてある。
  if (op == 0xCB) return execute_cb();

  // -------- 0x40-0x7F : LD r, r' (0x76 = HALT) --------
  // op を 2・3・3 ビットに区切って読む:
  //
  //   bit 7-6 | bit 5-3 | bit 2-0 | 意味
  //   --------+---------+---------+---------------------------
  //     01    |   ddd   |   sss   | ddd = 転送先, sss = 転送元
  //
  //   値      | 0 | 1 | 2 | 3 | 4 | 5 | 6    | 7
  //   --------+---+---+---+---+---+---+------+--
  //   ddd/sss | B | C | D | E | H | L | (HL) | A
  //
  // 6 番の (HL) は read_r8/write_r8 がメモリアクセスとして処理するので、
  // 64 命令ぶんの表がこの数行で書ける。ただし例外が 1 つある。
  // 01 110 110 = 0x76 は LD (HL),(HL) という意味を成さない組み合わせで、
  // SM83 はここを HALT に割り当てている。
  if (op >= 0x40 && op < 0x80) {
    if (op == 0x76) {
      // HALT : 割り込みが来るまで CPU を止める。ただし IME=0 のまま
      // 「要求だけ立っている」状態で HALT すると、実機は HALT に入らず次の
      // opcode を 2 回フェッチする (HALT バグ)。halt_bug_ を立てておくと、
      // fetch8() が 1 回だけ PC を進めないことで再現される。
      uint8_t pending = bus_.read8(0xFFFF) & bus_.read8(0xFF0F) & 0x1F;
      if (ime_ || !pending)
        halted_ = true;
      else if (ime_pending_)
        --pc_;  // EI の直後。割り込みから戻ったら HALT をもう一度実行する
      else
        halt_bug_ = true;
      return 4;
    }
    int dst = (op >> 3) & 7;  // ddd : 転送先
    int src = op & 7;  // sss : 転送元
    write_r8(dst, read_r8(src));
    // レジスタ同士なら 4。片方が (HL) ならメモリアクセスが 1 回増えて 8。
    return (dst == 6 || src == 6) ? 8 : 4;
  }

  // -------- 0x80-0xBF : ALU r --------
  // LD r,r' と全く同じ形で、ddd だった位置が「演算の種類」に変わっただけ:
  //
  //   bit 7-6 | bit 5-3 | bit 2-0 | 意味
  //   --------+---------+---------+-----------------------------
  //     10    |   ooo   |   sss   | ooo = 演算の種類, sss = 相手
  //
  //   値  | 0   | 1   | 2   | 3   | 4   | 5   | 6    | 7
  //   ----+-----+-----+-----+-----+-----+-----+------+---
  //   ooo | ADD | ADC | SUB | SBC | AND | XOR | OR   | CP
  //   sss | B   | C   | D   | E   | H   | L   | (HL) | A
  //
  // 相手の取り出しは LD と共通の read_r8 で済むので、ここも 64 命令が
  // 20 行に収まる。
  if (op >= 0x80 && op < 0xC0) {
    int alu = (op >> 3) & 7;  // ooo : 演算の種類
    int src = op & 7;  // sss : 相手のレジスタ
    uint8_t value = read_r8(src);
    // 演算の種類 (ooo) の番号に付けた名前
    constexpr int ALU_ADD = 0, ALU_ADC = 1, ALU_SUB = 2, ALU_SBC = 3;
    constexpr int ALU_AND = 4, ALU_XOR = 5, ALU_OR = 6, ALU_CP = 7;
    switch (alu) {
      case ALU_ADD:
        alu_add(value, false);
        break;
      case ALU_ADC:
        alu_add(value, true);
        break;
      case ALU_SUB:
        alu_sub(value, false, false);
        break;
      case ALU_SBC:
        alu_sub(value, true, false);
        break;
      case ALU_AND:
        alu_and(value);
        break;
      case ALU_XOR:
        alu_xor(value);
        break;
      case ALU_OR:
        alu_or(value);
        break;
      case ALU_CP:
        alu_cp(value);
        break;
    }
    return src == 6 ? 8 : 4;  // (HL) 相手なら読み出しのぶん +4
  }

  // -------- 個別 --------
  // 残るは 0x00-0x3F と 0xC0-0xFF。ここも完全にバラバラではなく、0x00-0x3F は
  // 「下位ニブルで命令の種類、上位ニブルでレジスタペア」の表になっている:
  //   x1=LD rp,nn  x2=LD (rp),A  x3=INC rp  x9=ADD HL,rp  xA=LD A,(rp)
  //   xB=DEC rp  x4/xC=INC r  x5/xD=DEC r  x6/xE=LD r,n
  // この表の順に書いていくと、次に来る opcode を予想できる。
  switch (op) {
    case 0x00:
      return 4;  // NOP : 何もしないが 4 T-cycle は消費する
    case 0x10: {  // STOP
      // DMG では「キー入力まで停止」だが実質使われない命令だった。
      // CGB: KEY1 で切替を予約してあれば、STOP で速度を切替える。
      if (cgb_ && key1_armed_) {
        double_speed_ = !double_speed_;
        key1_armed_ = false;
      }
      fetch8();  // STOP n の n を消費
      return 4;
    }

    // LD rp, nn
    // 12 = opcode 4 + 即値 2 バイト 8。即値はリトルエンディアン (下位バイトが
    // 先) で置かれていて、fetch16() がその順で 16bit に組み立てる。
    case 0x01:  // LD BC, nn
      set_rp(RP_BC, fetch16());
      return 12;
    case 0x11:  // LD DE, nn
      set_rp(RP_DE, fetch16());
      return 12;
    case 0x21:  // LD HL, nn
      set_rp(RP_HL, fetch16());
      return 12;
    case 0x31:  // LD SP, nn
      set_rp(RP_SP, fetch16());
      return 12;

    // LD (BC)/(DE)/(HL+)/(HL-), A
    // A をメモリへ書く。8 = opcode 4 + 書き込み 4。HL+ / HL- は「書いたあとに
    // HL を自動で 1 増やす / 1 減らす」もので、転送ループによく使う。
    // ROM から VRAM へ 1 バイトずつ転送するコードは、書き込みと HL 更新をこの
    // 1 命令で済ませる。
    case 0x02:  // LD (BC), A
      bus_.write8(bc(), a_);
      return 8;
    case 0x12:  // LD (DE), A
      bus_.write8(de(), a_);
      return 8;
    case 0x22: {  // LD (HL+), A : 書き込み後に HL をインクリメント
      uint16_t addr = hl();
      bus_.write8(addr, a_);
      set_hl(addr + 1);
      return 8;
    }
    case 0x32: {  // LD (HL-), A : 書き込み後に HL をデクリメント
      uint16_t addr = hl();
      bus_.write8(addr, a_);
      set_hl(addr - 1);
      return 8;
    }

    // LD A, (BC)/(DE)/(HL+)/(HL-)
    // 上の逆向き。HL+ / HL- の自動更新も同じで、こちらはテーブルや文字列を
    // 先頭から順に読むときによく使う。
    case 0x0A:  // LD A, (BC)
      a_ = bus_.read8(bc());
      return 8;
    case 0x1A:  // LD A, (DE)
      a_ = bus_.read8(de());
      return 8;
    case 0x2A: {  // LD A, (HL+) : 読み込み後に HL をインクリメント
      uint16_t addr = hl();
      a_ = bus_.read8(addr);
      set_hl(addr + 1);
      return 8;
    }
    case 0x3A: {  // LD A, (HL-) : 読み込み後に HL をデクリメント
      uint16_t addr = hl();
      a_ = bus_.read8(addr);
      set_hl(addr - 1);
      return 8;
    }

    // LD (nn), SP
    // SP をメモリへ直接書ける唯一の命令。20 = opcode 4 + nn 8 + 16bit 書き 8。
    case 0x08: {  // LD (nn), SP
      uint16_t addr = fetch16();
      bus_.write16(addr, sp_);
      return 20;
    }

    // INC rp / DEC rp
    // 16bit の増減はフラグを一切変えない。8bit の INC r/DEC r が Z/N/H を
    // 変えるのと対照的で、16bit 側はアドレス計算用の回路で処理され、フラグを
    // 出力する ALU を使わないため。だから「DEC BC して Z を見てループを
    // 抜ける」とは書けず、実 ROM は代わりに B と C を OR して判定する。
    case 0x03:  // INC BC
      set_rp(RP_BC, uint16_t(bc() + 1));
      return 8;
    case 0x13:  // INC DE
      set_rp(RP_DE, uint16_t(de() + 1));
      return 8;
    case 0x23:  // INC HL
      set_rp(RP_HL, uint16_t(hl() + 1));
      return 8;
    case 0x33:  // INC SP
      ++sp_;
      return 8;
    case 0x0B:  // DEC BC
      set_rp(RP_BC, uint16_t(bc() - 1));
      return 8;
    case 0x1B:  // DEC DE
      set_rp(RP_DE, uint16_t(de() - 1));
      return 8;
    case 0x2B:  // DEC HL
      set_rp(RP_HL, uint16_t(hl() - 1));
      return 8;
    case 0x3B:  // DEC SP
      --sp_;
      return 8;

    // ADD HL, rp
    // 16bit 加算。こちらは Z だけが変化しない (add_hl は N/H/C しか変えない)。
    // H は bit11 からの繰り上がり、つまり「下位 12bit があふれたか」で決まる。
    case 0x09:  // ADD HL, BC
      add_hl(bc());
      return 8;
    case 0x19:  // ADD HL, DE
      add_hl(de());
      return 8;
    case 0x29:  // ADD HL, HL
      add_hl(hl());
      return 8;
    case 0x39:  // ADD HL, SP
      add_hl(sp_);
      return 8;

    // INC r / DEC r (r=(HL) は 12 cycle)
    // 8bit 版は Z/N/H が変わる。ただし C は変えない (inc8/dec8 が
    // set_flags ではなく set_flag を 3 回呼ぶ理由)。(HL) 版だけは読んで
    // 書き戻すので 12 = opcode 4 + 読み 4 + 書き 4。
    case 0x04:  // INC B
      b_ = inc8(b_);
      return 4;
    case 0x14:  // INC D
      d_ = inc8(d_);
      return 4;
    case 0x24:  // INC H
      h_ = inc8(h_);
      return 4;
    case 0x34: {  // INC (HL)
      uint8_t value = bus_.read8(hl());
      bus_.write8(hl(), inc8(value));
      return 12;
    }
    case 0x0C:  // INC C
      c_ = inc8(c_);
      return 4;
    case 0x1C:  // INC E
      e_ = inc8(e_);
      return 4;
    case 0x2C:  // INC L
      l_ = inc8(l_);
      return 4;
    case 0x3C:  // INC A
      a_ = inc8(a_);
      return 4;
    case 0x05:  // DEC B
      b_ = dec8(b_);
      return 4;
    case 0x15:  // DEC D
      d_ = dec8(d_);
      return 4;
    case 0x25:  // DEC H
      h_ = dec8(h_);
      return 4;
    case 0x35: {  // DEC (HL)
      uint8_t value = bus_.read8(hl());
      bus_.write8(hl(), dec8(value));
      return 12;
    }
    case 0x0D:  // DEC C
      c_ = dec8(c_);
      return 4;
    case 0x1D:  // DEC E
      e_ = dec8(e_);
      return 4;
    case 0x2D:  // DEC L
      l_ = dec8(l_);
      return 4;
    case 0x3D:  // DEC A
      a_ = dec8(a_);
      return 4;

    // 回転 A (RLCA / RRCA / RLA / RRA)
    // 0x07/0x0F は、はみ出したビットが C と反対側の端の両方へ入る回転。
    // 0x17/0x1F は C を経由する 9bit の回転で、多倍長のシフトに使う。
    // 4 つとも Z を常に 0 にするのが、CB 版 (結果が 0 なら Z=1) との違い。
    case 0x07: {  // RLCA
      bool c = a_ & 0x80;
      a_ = uint8_t((a_ << 1) | (c ? 1 : 0));
      set_flags(false, false, false, c);
      return 4;
    }
    case 0x0F: {  // RRCA
      bool c = a_ & 0x01;
      a_ = uint8_t((a_ >> 1) | (c ? 0x80 : 0));
      set_flags(false, false, false, c);
      return 4;
    }
    case 0x17: {  // RLA
      bool old_carry = flag(FC);
      bool c = a_ & 0x80;
      a_ = uint8_t((a_ << 1) | (old_carry ? 1 : 0));
      set_flags(false, false, false, c);
      return 4;
    }
    case 0x1F: {  // RRA
      bool old_carry = flag(FC);
      bool c = a_ & 0x01;
      a_ = uint8_t((a_ >> 1) | (old_carry ? 0x80 : 0));
      set_flags(false, false, false, c);
      return 4;
    }

    // LD r, n
    // 8 = opcode 4 + 即値 4。(HL) 版の 0x36 は書き込みが増えて 12。
    case 0x06:  // LD B, n
      b_ = fetch8();
      return 8;
    case 0x16:  // LD D, n
      d_ = fetch8();
      return 8;
    case 0x26:  // LD H, n
      h_ = fetch8();
      return 8;
    case 0x36: {  // LD (HL), n
      uint8_t value = fetch8();
      bus_.write8(hl(), value);
      return 12;
    }
    case 0x0E:  // LD C, n
      c_ = fetch8();
      return 8;
    case 0x1E:  // LD E, n
      e_ = fetch8();
      return 8;
    case 0x2E:  // LD L, n
      l_ = fetch8();
      return 8;
    case 0x3E:  // LD A, n
      a_ = fetch8();
      return 8;

    // DAA / CPL / SCF / CCF
    // DAA は加減算の結果を BCD へ補正する命令 (考え方は第 6 章の本文)。
    // N=0 (加算後) は値とフラグの両方を見て +0x60 / +0x06、N=1 (減算後) は H と
    // C だけを見て -0x60 / -0x06。減算側で値まで見ると、二重に補正して間違った
    // 値になる。
    case 0x27: {  // DAA
      int result = a_;
      if (!flag(FN)) {
        if (flag(FC) || result > 0x99) {
          result += 0x60;
          set_flag(FC, true);
        }
        if (flag(FH) || (result & 0x0F) > 0x09) result += 0x06;
      } else {
        if (flag(FC)) result -= 0x60;
        if (flag(FH)) result -= 0x06;
      }
      a_ = uint8_t(result);
      set_flag(FZ, a_ == 0);
      set_flag(FH, false);
      return 4;
    }
    case 0x2F:  // CPL : A のビット反転。N と H を必ず立てる
      a_ = uint8_t(~a_);
      set_flag(FN, true);
      set_flag(FH, true);
      return 4;
    case 0x37:  // SCF : C を立てる
      set_flag(FN, false);
      set_flag(FH, false);
      set_flag(FC, true);
      return 4;
    case 0x3F:  // CCF : C を反転
      set_flag(FN, false);
      set_flag(FH, false);
      set_flag(FC, !flag(FC));
      return 4;

    // JR
    // 相対ジャンプ。オペランドは符号付き 1 バイト (-128〜+127) で、
    // 基準は「オペランドを読み終えた後の PC」。3 バイトの JP より
    // 1 バイト短いので、近くの番地へ戻るループはこちらで書かれる。
    // 0x20/0x28/0x30/0x38 は条件付きで、条件番号は bit4-3 から取る
    // (0=NZ 1=Z 2=NC 3=C)。分岐しなければ PC を書き換える処理が要らないぶん
    // 短く、成立 12 / 不成立 8。
    case 0x18: {  // JR e
      int8_t offset = int8_t(fetch8());
      pc_ = uint16_t(pc_ + offset);
      return 12;
    }
    case 0x20:  // JR NZ, e
    case 0x28:  // JR Z, e
    case 0x30:  // JR NC, e
    case 0x38: {  // JR C, e
      int cond = (op >> 3) & 3;
      int8_t offset = int8_t(fetch8());
      if (cc(cond)) {
        pc_ = uint16_t(pc_ + offset);
        return 12;
      }
      return 8;
    }

    // ALU n
    // 0x80-0xBF と同じ 8 演算の即値版。0xC6 から 8 刻みで ADD/ADC/SUB/SBC/
    // AND/XOR/OR/CP と並ぶ。8 = opcode 4 + 即値 4。
    case 0xC6:  // ADD n
      alu_add(fetch8(), false);
      return 8;
    case 0xCE:  // ADC n
      alu_add(fetch8(), true);
      return 8;
    case 0xD6:  // SUB n
      alu_sub(fetch8(), false, false);
      return 8;
    case 0xDE:  // SBC n
      alu_sub(fetch8(), true, false);
      return 8;
    case 0xE6:  // AND n
      alu_and(fetch8());
      return 8;
    case 0xEE:  // XOR n
      alu_xor(fetch8());
      return 8;
    case 0xF6:  // OR n
      alu_or(fetch8());
      return 8;
    case 0xFE:  // CP n
      alu_cp(fetch8());
      return 8;

    // PUSH / POP
    // スタックは下位アドレスへ伸びる。PUSH は SP を 2 減らしてから 16bit を
    // 書き、POP はその逆。PUSH が 16 で POP が 12 なのは、PUSH 側に SP を
    // 減らす内部処理のぶん 4 が余分に要るから。
    // POP AF (0xF1) だけは注意で、F の下位 4bit は物理的に存在しないため
    // 捨てられる (set_af が 0xF0 でマスクしている)。
    case 0xC1:  // POP BC
      set_rp2(RP_BC, pop16());
      return 12;
    case 0xD1:  // POP DE
      set_rp2(RP_DE, pop16());
      return 12;
    case 0xE1:  // POP HL
      set_rp2(RP_HL, pop16());
      return 12;
    case 0xF1:  // POP AF
      set_rp2(RP_AF, pop16());
      return 12;
    case 0xC5:  // PUSH BC
      push16(get_rp2(RP_BC));
      return 16;
    case 0xD5:  // PUSH DE
      push16(get_rp2(RP_DE));
      return 16;
    case 0xE5:  // PUSH HL
      push16(get_rp2(RP_HL));
      return 16;
    case 0xF5:  // PUSH AF
      push16(get_rp2(RP_AF));
      return 16;

    // JP / CALL / RET / RST
    // 条件付きはサイクル数が 2 通り: JP cc 16/12、CALL cc 24/12、RET cc 20/8。
    // 分岐しないときは PC を書き換える処理が無い (instr_timing が検査)。
    case 0xC3:  // JP nn
      pc_ = fetch16();
      return 16;
    case 0xC2:  // JP NZ, nn
    case 0xCA:  // JP Z, nn
    case 0xD2:  // JP NC, nn
    case 0xDA: {  // JP C, nn
      int cond = (op >> 3) & 3;
      uint16_t addr = fetch16();
      if (cc(cond)) {
        pc_ = addr;
        return 16;
      }
      return 12;
    }
    case 0xE9:  // JP (HL) : メモリは読まず HL をそのまま PC へ。最速の 4
      pc_ = hl();
      return 4;
    case 0xCD: {  // CALL nn : 戻り番地 (オペランドの次) を push してジャンプ
      uint16_t addr = fetch16();
      push16(pc_);
      pc_ = addr;
      return 24;
    }
    case 0xC4:  // CALL NZ, nn
    case 0xCC:  // CALL Z, nn
    case 0xD4:  // CALL NC, nn
    case 0xDC: {  // CALL C, nn
      int cond = (op >> 3) & 3;
      uint16_t addr = fetch16();
      if (cc(cond)) {
        push16(pc_);
        pc_ = addr;
        return 24;
      }
      return 12;
    }
    case 0xC9:  // RET
      pc_ = pop16();
      return 16;
    case 0xC0:  // RET NZ
    case 0xC8:  // RET Z
    case 0xD0:  // RET NC
    case 0xD8: {  // RET C
      int cond = (op >> 3) & 3;
      if (cc(cond)) {
        pc_ = pop16();
        return 20;
      }
      return 8;
    }
    case 0xD9:  // RETI : RET + IME を即 ON (EI と違って遅延しない)
      pc_ = pop16();
      ime_ = true;
      return 16;
    // RST : op & 0x38 ($00/$08/…/$38) へジャンプする 1 バイト版の CALL
    case 0xC7:  // RST $00
    case 0xCF:  // RST $08
    case 0xD7:  // RST $10
    case 0xDF:  // RST $18
    case 0xE7:  // RST $20
    case 0xEF:  // RST $28
    case 0xF7:  // RST $30
    case 0xFF: {  // RST $38
      push16(pc_);
      pc_ = uint16_t(op & 0x38);
      return 16;
    }

    // LDH / LD (C)/(nn) : 0xFF00 番台の I/O レジスタへ高速アクセス
    // LDH は番地を「$FF00 + 1 バイト」で指定するので 2 バイト・12 cycle。
    // 同じ番地を LD (nn),A で書くと 3 バイト・16 cycle かかる。
    // I/O は毎フレーム読み書きするので、実 ROM では短くて速い LDH が多く
    // 使われる。0xE2/0xF2 の LD (C),A は $FF00 + C。番地を計算で作れるので、
    // 連続した I/O をループで順に読み書きするときに使う。
    case 0xE0: {  // LDH (n), A
      uint8_t offset = fetch8();
      bus_.write8(uint16_t(0xFF00 + offset), a_);
      return 12;
    }
    case 0xF0: {  // LDH A, (n)
      uint8_t offset = fetch8();
      a_ = bus_.read8(uint16_t(0xFF00 + offset));
      return 12;
    }
    case 0xE2:  // LD (C), A
      bus_.write8(uint16_t(0xFF00 + c_), a_);
      return 8;
    case 0xF2:  // LD A, (C)
      a_ = bus_.read8(uint16_t(0xFF00 + c_));
      return 8;
    case 0xEA: {  // LD (nn), A
      uint16_t addr = fetch16();
      bus_.write8(addr, a_);
      return 16;
    }
    case 0xFA: {  // LD A, (nn)
      uint16_t addr = fetch16();
      a_ = bus_.read8(addr);
      return 16;
    }

    // ADD SP, r8 / LD HL, SP+r8 / LD SP, HL
    // r8 は符号付きなのに、H と C は「SP の下位 1 バイトと r8 を符号なしで
    // 足した結果」で決まる。Z と N は常に 0。16bit で判定すると Blargg の
    // 03 (op sp,hl) が不合格になる。
    case 0xE8:  // ADD SP, r8
      add_sp_r8();
      return 16;
    case 0xF8: {  // LD HL, SP+e
      int8_t offset = int8_t(fetch8());
      uint16_t sp = sp_;
      int result = sp + offset;
      bool h = ((sp & 0xF) + (uint8_t(offset) & 0xF)) >
               0xF;  // H/C は下位バイトの符号なし加算で判定 (SM83 の仕様)
      bool c = ((sp & 0xFF) + (uint8_t(offset) & 0xFF)) > 0xFF;
      set_hl(uint16_t(result));
      set_flags(false, false, h, c);
      return 12;
    }
    case 0xF9:  // LD SP, HL : 16bit を内部で移すぶん 4 増えて 8
      sp_ = hl();
      return 8;

    // EI / DI
    // EI は「次の 1 命令が終わってから」IME が立つ。ここでは予約するだけで、
    // step() が次の命令を実行し終えたところで ime_ を立てる。EI; RET と書けば、
    // 戻り終わるまで割り込みが入らない。DI は遅延なしですぐに 0 にし、
    // 予約も取り消す。
    case 0xF3:  // DI
      ime_ = false;
      ime_pending_ = false;
      return 4;
    case 0xFB:  // EI
      if (!ime_) ime_pending_ = true;  // すでに許可済みなら何もしない
      return 4;

    default:
      // 未定義 opcode (0xD3 0xDB 0xDD 0xE3 0xE4 0xEB 0xEC 0xED 0xF4 0xFC
      // 0xFD の 11 個)。実機は事実上ハングするが、ここでは NOP 扱いにして
      // 先へ進める。
      return 4;
  }
}

// CB 側の 256 命令。0xCB の次の 1 バイト (op) を 2・3・3 ビットに区切って
// 読む。区切り方は execute() 側の LD r,r' や ALU と同じ:
//
//   bit 7-6 | bit 5-3 | bit 2-0 | 命令
//   --------+---------+---------+--------------------------------
//     00    |   ooo   |   rrr   | 回転・シフト (ooo = 操作の種類)
//     01    |   bbb   |   rrr   | BIT b, r     (bbb = ビット番号)
//     10    |   bbb   |   rrr   | RES b, r
//     11    |   bbb   |   rrr   | SET b, r
//
//   値  | 0   | 1   | 2  | 3  | 4   | 5   | 6    | 7
//   ----+-----+-----+----+----+-----+-----+------+-----
//   ooo | RLC | RRC | RL | RR | SLA | SRA | SWAP | SRL
//   rrr | B   | C   | D  | E  | H   | L   | (HL) | A
//
// rrr の番号は execute() と共通。上位 2bit で 4 種類に分け、中 3bit は「操作の
// 種類」か「ビット番号」として読む。
int Cpu::execute_cb() {
  uint8_t op = fetch8();  // 0xCB の次の 1 バイトが本体
  int middle = (op >> 3) & 7;  // 操作の種類。BIT/RES/SET ではビット番号
  int reg = op & 7;
  // この命令にかかる T-cycle。命令は 0xCB と本体の 2 バイトで、1 バイト
  // 読むごとに 4 かかるので、対象がレジスタなら 4+4=8。reg==6 の (HL)
  // （HL が指すメモリ）が対象のときは、メモリから値を読む 4 と、結果を
  // メモリへ書き戻す 4 が加わって 16。
  int cycles = (reg == 6) ? 16 : 8;

  if (op < 0x40) {
    // 回転・シフト・SWAP・SRL。A 専用版 (0x07 など) と違い、こちらは結果が
    // 0 なら Z を立てる。同じ「回転」でもフラグの扱いが違うので、間違えやすい。
    uint8_t value = read_r8(reg);
    uint8_t result = 0;
    // 操作の種類 (ooo) の番号に付けた名前
    constexpr int CB_RLC = 0, CB_RRC = 1, CB_RL = 2, CB_RR = 3;
    constexpr int CB_SLA = 4, CB_SRA = 5, CB_SWAP = 6, CB_SRL = 7;
    switch (middle) {
      case CB_RLC:  // 左回転
        result = cb_rlc(value);
        break;
      case CB_RRC:  // 右回転
        result = cb_rrc(value);
        break;
      case CB_RL:  // C 経由の左回転
        result = cb_rl(value);
        break;
      case CB_RR:  // C 経由の右回転
        result = cb_rr(value);
        break;
      case CB_SLA:  // 左シフト
        result = cb_sla(value);
        break;
      case CB_SRA:  // 算術右シフト
        result = cb_sra(value);
        break;
      case CB_SWAP:  // 上下ニブル交換
        result = cb_swap(value);
        break;
      case CB_SRL:  // 論理右シフト
        result = cb_srl(value);
        break;
    }
    write_r8(reg, result);
    return cycles;
  }
  int bit = middle;
  if (op < 0x80) {
    // BIT b, r : 指定ビットが 0 なら Z=1。値は変えず、C も保存する。
    cb_bit(bit, read_r8(reg));
    // BIT は値を調べるだけで書き戻さないので、(HL) が対象でも 8+4=12。
    return (reg == 6) ? 12 : 8;
  }
  if (op < 0xC0) {
    // RES b, r : 指定ビットを 0 に。フラグは一切変わらない。
    write_r8(reg, uint8_t(read_r8(reg) & ~uint8_t(1 << bit)));
    return cycles;
  }
  // SET b, r : 指定ビットを 1 に。こちらもフラグは変わらない。
  write_r8(reg, uint8_t(read_r8(reg) | uint8_t(1 << bit)));
  return cycles;
}

}  // namespace gb

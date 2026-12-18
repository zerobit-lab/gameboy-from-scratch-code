// SM83 命令デコーダ — execute() と execute_cb()
//
// 256 個の opcode を 1 つずつ書き並べるのではなく、規則的なところは
// 「ビットを分解して 1 本にまとめる」、不規則なところだけ switch に並べる。
// このファイルは最終的にこう分かれる:
//
//   範囲                 | 中身               | 書き方
//   ---------------------+--------------------+----------------------
//   0x40-0x7F            | LD r, r' (64 命令) | ビット分解して 1 本に
//   0x80-0xBF            | ALU r (64 命令)    | ビット分解して 1 本に
//   0xCB xx              | CB 拡張 (256 命令) | execute_cb() へ
//   0x00-0x3F, 0xC0-0xFF | 残りの不規則な命令 | 個別の switch
//
// ビットの区切り方と番号の意味は、それぞれのブロックの表を参照。
//
// 戻り値は消費した T-cycle 数。ほとんどは「1 バイト読むごとに +4」
// 「メモリを 1 回読み書きするごとに +4」で説明がつく。各命令のコメントに
// 書いた「4+4」のような内訳はこの足し算のこと。

#include <cstdio>
#include <cstdlib>

#include "gb/bus.hpp"
#include "gb/cpu.hpp"

namespace gb {

namespace {

// 16bit レジスタペア (BC, DE, HL, SP)
// この 0-3 は opcode の bit5-4 そのもの。LD rp,nn が 0x01/0x11/0x21/0x31、
// INC rp が 0x03/0x13/0x23/0x33 と 0x10 刻みで並ぶのは、上位ニブル (上位
// 4bit のこと) の bit1-0 がそのままこの番号になっているから。
constexpr int RP_BC = 0, RP_DE = 1, RP_HL = 2, RP_SP = 3;

}  // namespace

int Cpu::execute(uint8_t op) {
  // 「番号 → レジスタペア」の表を 2 種類用意する。番号の付け方は同じでも
  // 3 番だけが違い、rp では SP を、rp2 では AF を指す。ハードウェアが 2 つの
  // 表を持っているので、こちらも 2 つ書く。
  auto get_rp = [&](int i) -> uint16_t {
    switch (i & 3) {
      case RP_BC:
        return bc();
      case RP_DE:
        return de();
      case RP_HL:
        return hl();
      case RP_SP:
        return sp_;
    }
    return 0;
  };
  // get_rp は set_rp と対の形を見せるために置いてあるだけで、読み出し側は
  // 各 case が bc()/de() を直接呼ぶ。未使用警告だけ潰しておく。
  (void)get_rp;
  auto set_rp = [&](int i, uint16_t v) {
    switch (i & 3) {
      case RP_BC:
        set_bc(v);
        break;
      case RP_DE:
        set_de(v);
        break;
      case RP_HL:
        set_hl(v);
        break;
      case RP_SP:
        sp_ = v;
        break;
    }
  };
  // PUSH/POP 用のレジスタペア（3 番が SP でなく AF になる点に注意）。
  // スタックに SP 自身を積んでも意味が無い一方、フラグごと退避したい場面は
  // 多い。だから PUSH/POP のときだけ 3 番が AF に差し替わる。
  auto get_rp2 = [&](int i) -> uint16_t {
    switch (i & 3) {
      case 0:  // 0 = BC
        return bc();
      case 1:  // 1 = DE
        return de();
      case 2:  // 2 = HL
        return hl();
      case 3:  // 3 = AF (rp と違い SP ではない)
        return af();
    }
    return 0;
  };
  auto set_rp2 = [&](int i, uint16_t v) {
    switch (i & 3) {
      case 0:  // 0 = BC
        set_bc(v);
        break;
      case 1:  // 1 = DE
        set_de(v);
        break;
      case 2:  // 2 = HL
        set_hl(v);
        break;
      case 3:  // 3 = AF (rp と違い SP ではない)
        set_af(v);
        break;
    }
  };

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
  // 6 番の (HL) は read_r8/write_r8 がメモリアクセスとして吸収するので、
  // 64 命令ぶんの表がこの数行で片づく。ただし 1 か所だけ穴がある。
  // 01 110 110 = 0x76 は LD (HL),(HL) という意味を成さない組み合わせで、
  // SM83 はそこに HALT を置いた。
  if (op >= 0x40 && op < 0x80) {
    if (op == 0x76) {
      halted_ = true;  // HALT（細部は第 9 章）
      return 4;
    }
    int dst = (op >> 3) & 7;  // ddd : 転送先
    int src = op & 7;  // sss : 転送元
    write_r8(dst, read_r8(src));
    // レジスタ同士なら 4。片方が (HL) ならメモリアクセスが 1 回増えて 8。
    return (dst == 6 || src == 6) ? 8 : 4;
  }

  // -------- 個別 --------
  // 残るは 0x00-0x3F と 0xC0-0xFF。ここも完全にバラバラではなく、0x00-0x3F は
  // 「下位ニブルで命令の種類、上位ニブルでレジスタペア」の表になっている:
  //   x1=LD rp,nn  x2=LD (rp),A  x3=INC rp  x9=ADD HL,rp  xA=LD A,(rp)
  //   xB=DEC rp  x4/xC=INC r  x5/xD=DEC r  x6/xE=LD r,n
  // 表の形をなぞりながら書くと、次に来る opcode が先に読めるようになる。
  switch (op) {
    case 0x00:
      return 4;  // NOP : 何もしないが 4 T-cycle は消費する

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
    // HL を自動で進める / 戻す」もので、転送ループの定番。ROM から VRAM へ
    // 1 バイトずつ転送するコードは、書き込みと HL 更新をこの 1 命令で済ませる。
    case 0x02:  // LD (BC), A
      bus_.write8(bc(), a_);
      return 8;
    case 0x12:  // LD (DE), A
      bus_.write8(de(), a_);
      return 8;
    case 0x22: {  // LD (HL+), A : 書き込み後に HL をインクリメント
      uint16_t v = hl();
      bus_.write8(v, a_);
      set_hl(v + 1);
      return 8;
    }
    case 0x32: {  // LD (HL-), A : 書き込み後に HL をデクリメント
      uint16_t v = hl();
      bus_.write8(v, a_);
      set_hl(v - 1);
      return 8;
    }

    // LD A, (BC)/(DE)/(HL+)/(HL-)
    // 上の逆向き。HL+ / HL- の自動更新も同じで、こちらはテーブルや文字列を
    // 先頭から順に読み進める用途で頻出する。
    case 0x0A:  // LD A, (BC)
      a_ = bus_.read8(bc());
      return 8;
    case 0x1A:  // LD A, (DE)
      a_ = bus_.read8(de());
      return 8;
    case 0x2A: {  // LD A, (HL+) : 読み込み後に HL をインクリメント
      uint16_t v = hl();
      a_ = bus_.read8(v);
      set_hl(v + 1);
      return 8;
    }
    case 0x3A: {  // LD A, (HL-) : 読み込み後に HL をデクリメント
      uint16_t v = hl();
      a_ = bus_.read8(v);
      set_hl(v - 1);
      return 8;
    }

    // LD (nn), SP
    // SP をメモリへ直接書ける唯一の命令。20 = opcode 4 + nn 8 + 16bit 書き 8。
    case 0x08: {  // LD (nn), SP
      uint16_t a = fetch16();
      bus_.write16(a, sp_);
      return 20;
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
      uint8_t v = fetch8();
      bus_.write8(hl(), v);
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

    // PUSH / POP
    // スタックは下位アドレスへ伸びる。PUSH は SP を 2 減らしてから 16bit を
    // 書き、POP はその逆。PUSH が 16 で POP が 12 なのは、PUSH 側に SP を
    // 減らす内部処理のぶん 4 が余分に要るから。
    // POP AF (0xF1) だけは注意で、F の下位 4bit は物理的に存在しないため
    // 捨てられる (set_af が 0xF0 でマスクしている)。
    case 0xC1:  // POP BC
      set_rp2(0, pop16());
      return 12;
    case 0xD1:  // POP DE
      set_rp2(1, pop16());
      return 12;
    case 0xE1:  // POP HL
      set_rp2(2, pop16());
      return 12;
    case 0xF1:  // POP AF
      set_rp2(3, pop16());
      return 12;
    case 0xC5:  // PUSH BC
      push16(get_rp2(0));
      return 16;
    case 0xD5:  // PUSH DE
      push16(get_rp2(1));
      return 16;
    case 0xE5:  // PUSH HL
      push16(get_rp2(2));
      return 16;
    case 0xF5:  // PUSH AF
      push16(get_rp2(3));
      return 16;

    // LDH / LD (C)/(nn) : 0xFF00 番台の I/O レジスタへ高速アクセス
    // LDH は「$FF00 + 1 バイト」で届くので 2 バイト・12 cycle。同じ番地を
    // LD (nn),A で書くと 3 バイト・16 cycle かかる。I/O へ毎フレーム読み書き
    // するゲームにはこの差が効くので、実 ROM では LDH が多用される。
    // 0xE2/0xF2 の LD (C),A は $FF00 + C。番地を計算で作れるので、
    // 連続した I/O をループで順に読み書きするときに使う。
    case 0xE0: {  // LDH (n), A
      uint8_t n = fetch8();
      bus_.write8(uint16_t(0xFF00 + n), a_);
      return 12;
    }
    case 0xF0: {  // LDH A, (n)
      uint8_t n = fetch8();
      a_ = bus_.read8(uint16_t(0xFF00 + n));
      return 12;
    }
    case 0xE2:  // LD (C), A
      bus_.write8(uint16_t(0xFF00 + c_), a_);
      return 8;
    case 0xF2:  // LD A, (C)
      a_ = bus_.read8(uint16_t(0xFF00 + c_));
      return 8;
    case 0xEA: {  // LD (nn), A
      uint16_t a = fetch16();
      bus_.write8(a, a_);
      return 16;
    }
    case 0xFA: {  // LD A, (nn)
      uint16_t a = fetch16();
      a_ = bus_.read8(a);
      return 16;
    }

    // ADD SP, r8 / LD HL, SP+r8 / LD SP, HL
    case 0xF9:  // LD SP, HL : 16bit を内部で移すぶん 4 増えて 8
      sp_ = hl();
      return 8;

    default:
      std::fprintf(stderr, "unimplemented opcode: %02X at %04X\n", op,
                   uint16_t(pc_ - 1));
      std::abort();
  }
}

}  // namespace gb

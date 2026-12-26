#include "gb/ppu.hpp"

#include <algorithm>
#include <array>

#include "gb/cpu.hpp"

namespace gb {

namespace {

// DMG は白黒 4 階調。実機は緑がかった液晶なので、それに近い色の ARGB を
// 並べておく。番号 0 が一番明るい。
constexpr uint32_t SHADES[4] = {
    0xFFE0F8D0u,  // 0
    0xFF88C070u,  // 1
    0xFF346856u,  // 2
    0xFF081820u,  // 3
};
// パレットレジスタ (BGP/OBP) は 2bit × 4 個の対応表で、「色番号 → 4 階調の
// どれか」を決める。タイルのビットを書き換えずにこのレジスタだけ差し替えると
// 画面全体が反転する。フェードイン / アウトの演出はこれで作る。
inline uint32_t shade(uint8_t pal, int color_id) {
  int level = (pal >> (color_id * 2)) & 3;
  return SHADES[level];
}

}  // namespace

// STAT 割り込みは 4 つの条件を OR した「1 本の線」として作られている。線が
// Low→High に立ち上がった瞬間だけ割り込みが出るので、すでに High のときに
// 別の条件が加わっても何も起きない。この作りを STAT ブロッキングと呼ぶ。
bool Ppu::stat_line() const {
  if ((stat_ & 0x40) && (ly_ == lyc_)) return true;  // LYC=LY 一致
  if ((stat_ & 0x20) && (stat_ & 3) == 2) return true;  // Mode2 (OAM)
  if ((stat_ & 0x10) && mode_ == 1) return true;  // Mode1 (VBlank)
  if ((stat_ & 0x08) && mode_ == 0) return true;  // Mode0 (HBlank)
  return false;
}

void Ppu::update_stat_line() {
  if (!(lcdc_ & 0x80)) return;  // LCD が消えている間は線も変わらない
  bool now = stat_line();
  if (now && !stat_line_prev_)
    cpu_.request_interrupt(1);  // Low→High の瞬間だけ割り込みを出す
  stat_line_prev_ = now;
}

void Ppu::enter_mode(int mode) {
  mode_ = mode;
  stat_ = uint8_t((stat_ & 0xFC) | (mode & 3));
  if (mode == 0) hblank_flag_ = true;  // HBlank 進入を HDMA 用に記録
  update_stat_line();
}
void Ppu::check_lyc() {
  if (!(lcdc_ & 0x80)) return;  // LCD が消えている間は比べない
  bool match = (ly_ == lyc_);
  if (match)
    stat_ |= 0x04;
  else
    stat_ &= ~uint8_t(0x04);
  update_stat_line();
}

// CPU が進んだぶんだけ dot を進める。LCD が消えている間は LY もモードも 0 の
// まま変わらない。VBlank が来ないので、代わりに 1 フレームぶんの時間を数えて
// frame_ready_ を立てる。立てないと、メインループが次のフレームへ進めない。
void Ppu::step(int cycles) {
  if (!(lcdc_ & 0x80)) {
    ly_ = 0;
    dot_ = 0;
    mode_ = 0;
    stat_ = uint8_t(stat_ & 0xFC);
    off_dots_ += cycles;
    if (off_dots_ >= 154 * 456) {
      off_dots_ -= 154 * 456;
      frame_ready_ = true;
    }
    return;
  }
  while (cycles-- > 0) {
    ++dot_;
    // Window の縦の開始条件。LY が WY と等しくなったら、そのフレームの間は
    // 成立したまま。あとから WY を書き換えても取り消されない。
    if (ly_ == wy_) wy_reached_ = true;
    if (mode_ == 2 && dot_ >= 80) {
      enter_mode(3);
    }  // OAM 探索は 80 dot
    else if (mode_ == 3 &&
             dot_ >= 80 + 172) {  // 描画は固定 172 dot (実機は伸縮)
      render_scanline();  // Mode3→0 の境目で 1 ライン描く
      enter_mode(0);
    } else if (mode_ == 0 && dot_ >= 456) {
      dot_ = 0;
      if (ly_ == H - 1) {  // 表示 144 行を終えたら VBlank へ
        enter_mode(1);
        cpu_.request_interrupt(0);  // VBlank 割り込み
        frame_ready_ = true;
      } else {
        enter_mode(2);
      }
      ++ly_;  // LY と LYC の比較が変わるのは、モードが変わったあと
      check_lyc();
    } else if (mode_ == 1 && dot_ >= 456) {
      dot_ = 0;
      ++ly_;
      if (ly_ > 153) {  // 154 行で 1 フレーム完了
        ly_ = 0;
        window_line_ = 0;  // Window の状態はフレーム先頭でリセット
        wy_reached_ = false;
        enter_mode(2);
      }
      check_lyc();
    }
  }
}

// CGB のパレットは 1 色 15bit (RGB 各 5bit)。5bit を 8bit へ広げるとき、
// 単純に << 3 すると最大値が 248 止まりで白が少し暗くなる。上位 3bit を下位にも
// 写す (c8 = c5<<3 | c5>>2) と 31 がちょうど 255 になる。
uint32_t Ppu::cgb_color(uint16_t rgb555) {
  // RGB555 → ARGB8888。各 5bit を 8bit へ拡張（c8 = c5<<3 | c5>>2）。
  int r5 = rgb555 & 0x1F, g5 = (rgb555 >> 5) & 0x1F, b5 = (rgb555 >> 10) & 0x1F;
  uint32_t r8 = (r5 << 3) | (r5 >> 2);
  uint32_t g8 = (g5 << 3) | (g5 >> 2);
  uint32_t b8 = (b5 << 3) | (b5 >> 2);
  return 0xFF000000u | (r8 << 16) | (g8 << 8) | b8;
}

void Ppu::render_scanline() {
  if (cgb_)
    render_scanline_cgb();
  else
    render_scanline_dmg();
}

// 1 スキャンラインをまとめて描く。実機は 1 dot ごとに 1 ピクセルずつ
// 出力するが、ここでは Mode3 が終わる瞬間に 1 行ぶんを作る。
// 描く順は BG → Window → OBJ で、後から描いたものが上に重なる。
void Ppu::render_scanline_dmg() {
  if (ly_ >= H) return;
  std::array<uint8_t, W> bg_color_id{};  // OBJ の優先判定で使う (第 13 章)

  // Background: 背景の絵は、32×32 個のタイル番号が並んだ「タイルマップ」と、
  // 8×8 の絵が並んだ「タイルデータ」に分けて置かれている。
  // 1 タイルは 16 バイト、1 行ぶんが 2 バイトで、その 2 バイトの同じ列の
  // 2bit が色番号になる (プレーン方式)。表示するのは 256×256 のうち
  // (SCX, SCY) から始まる 160×144 の範囲で、端を越えたら & 0xFF で反対側の端へ
  // 戻る。
  if (lcdc_ & 0x01) {
    bool unsigned_addr = lcdc_ & 0x10;
    uint16_t map_base = (lcdc_ & 0x08) ? 0x9C00 : 0x9800;
    int bg_y = (ly_ + scy_) & 0xFF;
    int tile_y = bg_y >> 3, line = bg_y & 7;
    for (int x = 0; x < W; ++x) {
      int bg_x = (x + scx_) & 0xFF;
      int tile_no = vram_[map_base + tile_y * 32 + (bg_x >> 3) - 0x8000];
      // タイルデータの引き方は LCDC bit4 で 2 通りある。$8000 起点なら番号は
      // 符号なし 0-255、$9000 起点なら符号つき -128〜127。同じ番号でも別の
      // 絵になるので、ここを取り違えると、間違ったタイルが画面に並ぶ。
      uint16_t tile_addr =
          unsigned_addr ? uint16_t(0x8000 + uint16_t(tile_no) * 16)
                        : uint16_t(0x9000 + int16_t(int8_t(tile_no)) * 16);
      uint8_t lo = vram_[tile_addr + line * 2 - 0x8000];
      uint8_t hi = vram_[tile_addr + line * 2 + 1 - 0x8000];
      int bit = 7 - (bg_x & 7);
      int color = ((hi >> bit) & 1) << 1 | ((lo >> bit) & 1);
      bg_color_id[x] = uint8_t(color);
      fb_[ly_ * W + x] = shade(bgp_, color);
    }
  } else {
    for (int x = 0; x < W; ++x) fb_[ly_ * W + x] = SHADES[0];
  }

  // Window: BG と同じ描き方だが、スクロールせず常に左上から描き始める領域。
  // 画面上の位置は WX-7 / WY で決まる (-7 は実機の仕様)。行カウンタが LY と
  // 別なのは、「実際に描いた行だけ進む」ため。
  bool wnd_drawn = false;
  if ((lcdc_ & 0x21) == 0x21 && wy_reached_ && wx_ <= 166) {
    uint16_t map_base = (lcdc_ & 0x40) ? 0x9C00 : 0x9800;
    bool unsigned_addr = lcdc_ & 0x10;
    int win_y = window_line_;
    int tile_y = win_y >> 3, line = win_y & 7;
    for (int x = 0; x < W; ++x) {
      int win_x = x - (int(wx_) - 7);
      if (win_x < 0) continue;
      int tile_no = vram_[map_base + tile_y * 32 + (win_x >> 3) - 0x8000];
      uint16_t tile_addr =
          unsigned_addr ? uint16_t(0x8000 + uint16_t(tile_no) * 16)
                        : uint16_t(0x9000 + int16_t(int8_t(tile_no)) * 16);
      uint8_t lo = vram_[tile_addr + line * 2 - 0x8000];
      uint8_t hi = vram_[tile_addr + line * 2 + 1 - 0x8000];
      int bit = 7 - (win_x & 7);
      int color = ((hi >> bit) & 1) << 1 | ((lo >> bit) & 1);
      bg_color_id[x] = uint8_t(color);
      fb_[ly_ * W + x] = shade(bgp_, color);
      wnd_drawn = true;
    }
  }
  if (wnd_drawn) ++window_line_;

  if (!(lcdc_ & 0x02)) return;

  // OBJ (スプライト): OAM に 40 個ぶんの情報 (Y, X, タイル番号, 属性) が並ぶ。
  // 1 ラインに出せるのは先着 10 個まで。実機には、選んだ OBJ を覚えておく
  // 場所が 10 個ぶんしかない。11 個目からは、その行には描かれない。
  int sprite_h = (lcdc_ & 0x04) ? 16 : 8;
  struct Cand {
    int x, oam_index;
  };
  std::array<Cand, 10> cands{};
  int count = 0;
  for (int i = 0; i < 40 && count < 10; ++i) {
    int obj_y = int(oam_[i * 4 + 0]) - 16;
    if (int(ly_) >= obj_y && int(ly_) < obj_y + sprite_h)
      cands[count++] = {int(oam_[i * 4 + 1]) - 8, i};
  }
  // DMG の重なり順は「X が小さいほど手前」。同じ X なら OAM の若い方が手前で、
  // stable_sort だからその並びが保たれる。
  std::stable_sort(cands.begin(),
                   cands.begin() + count,  // DMG: X が小さいスプライトが手前
                   [](const Cand& a, const Cand& b) { return a.x < b.x; });

  // 手前の OBJ から順に見て、最初に当たった不透明なピクセルでその列の OBJ を
  // 決める。BG との前後を比べるのは、決まった 1 個だけ。
  std::array<bool, W> obj_decided{};
  for (int order = 0; order < count; ++order) {
    int oam_index = cands[order].oam_index;
    int obj_y = int(oam_[oam_index * 4 + 0]) - 16;
    int obj_x = cands[order].x;
    uint8_t tile_no = oam_[oam_index * 4 + 2];
    uint8_t attr = oam_[oam_index * 4 + 3];
    if (sprite_h == 16) tile_no &= 0xFE;

    int obj_line = int(ly_) - obj_y;
    if (attr & 0x40) obj_line = sprite_h - 1 - obj_line;
    uint16_t tile_addr =
        uint16_t(0x8000 + uint16_t(tile_no) * 16 + obj_line * 2);
    uint8_t lo = vram_[tile_addr - 0x8000];
    uint8_t hi = vram_[tile_addr + 1 - 0x8000];

    for (int px = 0; px < 8; ++px) {
      int x = obj_x + px;
      if (x < 0 || x >= W) continue;
      int bit = (attr & 0x20) ? px : (7 - px);  // 属性 bit5 で左右反転
      int color = ((hi >> bit) & 1) << 1 | ((lo >> bit) & 1);
      if (color == 0) continue;  // OBJ の色 0 は「透明」(BG が見える)
      if (obj_decided[x]) continue;  // もっと手前の OBJ で決まっている
      obj_decided[x] = true;
      // 属性 bit7 が立っていると BG の色 1-3 の後ろになる。キャラが草むらに
      // 隠れる、といった表現はこのビットで作る。奥にある OBJ が代わりに
      // 見えることはない。
      if ((attr & 0x80) && bg_color_id[x] != 0) continue;
      uint8_t pal = (attr & 0x10) ? obp1_ : obp0_;
      fb_[ly_ * W + x] = shade(pal, color);
    }
  }
}

void Ppu::render_scanline_cgb() {
  if (ly_ >= H) return;
  std::array<uint8_t, W> bg_color_id{};
  std::array<uint8_t, W> bg_priority{};  // BG 属性 bit7（BG-to-OAM 優先）

  // CGB では同じ座標のタイルマップが「VRAM バンク 1 側」にも存在し、そちらは
  // 絵ではなく属性 (パレット番号・タイルのバンク・反転・優先) を持つ。BG と
  // Window で処理が同じなので、1 ピクセルぶんをラムダに切り出す。
  auto draw_bg_pixel = [&](int x, int tile_no, uint8_t attr, int row, int col,
                           bool unsigned_addr) {
    int palnum = attr & 0x07;
    int tile_bank = (attr >> 3) & 1;
    bool xflip = attr & 0x20;
    uint16_t tile_addr = unsigned_addr
                             ? uint16_t(0x8000 + uint16_t(tile_no) * 16)
                             : uint16_t(0x9000 + int16_t(int8_t(tile_no)) * 16);
    int base = tile_bank * 0x2000 + (tile_addr - 0x8000);
    uint8_t lo = vram_[base + row * 2];
    uint8_t hi = vram_[base + row * 2 + 1];
    int bit = xflip ? (col & 7) : 7 - (col & 7);
    int color = ((hi >> bit) & 1) << 1 | ((lo >> bit) & 1);
    bg_color_id[x] = uint8_t(color);
    bg_priority[x] = (attr & 0x80) ? 1 : 0;
    uint16_t rgb555 = uint16_t(bg_cram_[palnum * 8 + color * 2] |
                               (bg_cram_[palnum * 8 + color * 2 + 1] << 8));
    fb_[ly_ * W + x] = cgb_color(rgb555);
  };

  // Background（CGB では LCDC bit0 は「マスター優先」の意味になり、常に描画）
  {
    bool unsigned_addr = lcdc_ & 0x10;
    uint16_t map_base = (lcdc_ & 0x08) ? 0x9C00 : 0x9800;
    int bg_y = (ly_ + scy_) & 0xFF;
    int tile_y = bg_y >> 3, line = bg_y & 7;
    for (int x = 0; x < W; ++x) {
      int bg_x = (x + scx_) & 0xFF;
      int map_offset = map_base + tile_y * 32 + (bg_x >> 3) - 0x8000;
      uint8_t attr = vram_[0x2000 + map_offset];
      int row = (attr & 0x40) ? 7 - line : line;
      draw_bg_pixel(x, vram_[map_offset], attr, row, bg_x, unsigned_addr);
    }
  }

  // Window（BG と同じく、CGB では LCDC bit0 に関係なく bit5 だけで表示が決まる）
  bool wnd_drawn = false;
  if ((lcdc_ & 0x20) && wy_reached_ && wx_ <= 166) {
    uint16_t map_base = (lcdc_ & 0x40) ? 0x9C00 : 0x9800;
    bool unsigned_addr = lcdc_ & 0x10;
    int win_y = window_line_;
    int tile_y = win_y >> 3, line = win_y & 7;
    for (int x = 0; x < W; ++x) {
      int win_x = x - (int(wx_) - 7);
      if (win_x < 0) continue;
      int map_offset = map_base + tile_y * 32 + (win_x >> 3) - 0x8000;
      uint8_t attr = vram_[0x2000 + map_offset];
      int row = (attr & 0x40) ? 7 - line : line;
      draw_bg_pixel(x, vram_[map_offset], attr, row, win_x, unsigned_addr);
      wnd_drawn = true;
    }
  }
  if (wnd_drawn) ++window_line_;

  if (!(lcdc_ & 0x02)) return;

  // OBJ（CGB は OAM 番号順に優先。X 座標では並べ替えない）
  int sprite_h = (lcdc_ & 0x04) ? 16 : 8;
  struct Cand {
    int x, oam_index;
  };
  std::array<Cand, 10> cands{};
  int count = 0;
  for (int i = 0; i < 40 && count < 10; ++i) {
    int obj_y = int(oam_[i * 4 + 0]) - 16;
    if (int(ly_) >= obj_y && int(ly_) < obj_y + sprite_h)
      cands[count++] = {int(oam_[i * 4 + 1]) - 8, i};
  }
  // DMG 版と同じく手前から順に見て、列ごとに OBJ を 1 個に決める
  std::array<bool, W> obj_decided{};
  for (int order = 0; order < count; ++order) {
    int oam_index = cands[order].oam_index;
    int obj_y = int(oam_[oam_index * 4 + 0]) - 16;
    int obj_x = cands[order].x;
    uint8_t tile_no = oam_[oam_index * 4 + 2];
    uint8_t attr = oam_[oam_index * 4 + 3];
    if (sprite_h == 16) tile_no &= 0xFE;
    int obj_line = int(ly_) - obj_y;
    if (attr & 0x40) obj_line = sprite_h - 1 - obj_line;
    int tile_bank = (attr >> 3) & 1;
    int palnum = attr & 0x07;
    uint16_t tile_addr =
        uint16_t(0x8000 + uint16_t(tile_no) * 16 + obj_line * 2);
    int base = tile_bank * 0x2000 + (tile_addr - 0x8000);
    uint8_t lo = vram_[base];
    uint8_t hi = vram_[base + 1];
    for (int px = 0; px < 8; ++px) {
      int x = obj_x + px;
      if (x < 0 || x >= W) continue;
      int bit = (attr & 0x20) ? px : (7 - px);
      int color = ((hi >> bit) & 1) << 1 | ((lo >> bit) & 1);
      if (color == 0) continue;
      if (obj_decided[x]) continue;
      obj_decided[x] = true;
      // CGB 優先: LCDC bit0=1 のときだけ BG を OBJ より前にできる
      if (lcdc_ & 0x01) {
        if (bg_priority[x] && bg_color_id[x] != 0) continue;
        if ((attr & 0x80) && bg_color_id[x] != 0) continue;
      }
      uint16_t rgb555 = uint16_t(obj_cram_[palnum * 8 + color * 2] |
                                 (obj_cram_[palnum * 8 + color * 2 + 1] << 8));
      fb_[ly_ * W + x] = cgb_color(rgb555);
    }
  }
}

// $FF40-$FF4B と CGB 用レジスタの読み書き。ここに来る前に Bus が番地で振り分け
// 済みなので、PPU 側はレジスタの意味だけを見ればいい。
uint8_t Ppu::read_reg(uint16_t addr) {
  switch (addr) {
    case 0xFF40:
      return lcdc_;
    case 0xFF41:
      return uint8_t(stat_ | 0x80);  // bit7 は常に 1
    case 0xFF42:
      return scy_;
    case 0xFF43:
      return scx_;
    case 0xFF44:
      return ly_;
    case 0xFF45:
      return lyc_;
    case 0xFF47:
      return bgp_;
    case 0xFF48:
      return obp0_;
    case 0xFF49:
      return obp1_;
    case 0xFF4A:
      return wy_;
    case 0xFF4B:
      return wx_;
    case 0xFF4F:
      return cgb_ ? uint8_t(0xFE | vbk_) : 0xFF;
    case 0xFF68:
      return cgb_ ? bcps_ : 0xFF;
    case 0xFF69:
      return cgb_ ? bg_cram_[bcps_ & 0x3F] : 0xFF;
    case 0xFF6A:
      return cgb_ ? ocps_ : 0xFF;
    case 0xFF6B:
      return cgb_ ? obj_cram_[ocps_ & 0x3F] : 0xFF;
  }
  return 0xFF;
}

void Ppu::write_reg(uint16_t addr, uint8_t value) {
  switch (addr) {
    case 0xFF40: {
      bool was_on = lcdc_ & 0x80;
      lcdc_ = value;
      if (was_on && !(value & 0x80)) {  // LCD off の瞬間に LY/モードをクリア
        ly_ = 0;
        dot_ = 0;
        off_dots_ = 0;
        mode_ = 0;
        stat_ = uint8_t(stat_ & 0xFC);
        window_line_ = 0;  // 点け直すと新しいフレームなので Window も最初から
        wy_reached_ = false;
      } else if (!was_on && (value & 0x80)) {  // LCD on: 0 行目の先頭から始める
        mode_ = 2;
        check_lyc();  // LY = 0 と LYC を比べ直す
      }
      break;
    }
    case 0xFF41:
      stat_ = uint8_t((stat_ & 0x07) | (value & 0x78));
      update_stat_line();
      break;
    case 0xFF42:
      scy_ = value;
      break;
    case 0xFF43:
      scx_ = value;
      break;
    case 0xFF44:
      break;  // LY は読み取り専用。書き込んでも値は変わらない
    case 0xFF45:
      lyc_ = value;
      check_lyc();
      break;
    case 0xFF47:
      bgp_ = value;
      break;
    case 0xFF48:
      obp0_ = value;
      break;
    case 0xFF49:
      obp1_ = value;
      break;
    case 0xFF4A:
      wy_ = value;
      break;
    case 0xFF4B:
      wx_ = value;
      break;
    case 0xFF4F:
      if (cgb_) vbk_ = value & 1;
      break;
    case 0xFF68:
      if (cgb_) bcps_ = value;
      break;
    case 0xFF69:
      // パレット RAM は「$FF68 で番地を指定し、$FF69 で 1 バイト書く」方式。
      // bit7 を立てておくと書くたびに番地が自動で進むので、番地を指定し直さずに
      // 64 バイトを続けて書ける。CGB のゲームは、色をまとめて転送するときに
      // 使う。
      if (cgb_) {
        bg_cram_[bcps_ & 0x3F] = value;
        if (bcps_ & 0x80)
          bcps_ = uint8_t(
              0x80 | ((bcps_ + 1) & 0x3F));  // bit7: 書くたび自動インクリメント
      }
      break;
    case 0xFF6A:
      if (cgb_) ocps_ = value;
      break;
    case 0xFF6B:
      if (cgb_) {
        obj_cram_[ocps_ & 0x3F] = value;
        if (ocps_ & 0x80) ocps_ = uint8_t(0x80 | ((ocps_ + 1) & 0x3F));
      }
      break;
  }
}

}  // namespace gb

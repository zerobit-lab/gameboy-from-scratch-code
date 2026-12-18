#include "gb/ppu.hpp"

#include <algorithm>
#include <array>

#include "gb/cpu.hpp"

namespace gb {

namespace {

// DMG は白黒 4 階調。実機は緑がかった液晶なので、その色味に寄せた ARGB を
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
  int s = (pal >> (color_id * 2)) & 3;
  return SHADES[s];
}

}  // namespace

// STAT 割り込みは 4 つの条件を OR した「1 本の線」として作られている。線が
// Low→High に立ち上がった瞬間だけ割り込みが出るので、すでに High のときに
// 別の条件が加わっても何も起きない。この作りを STAT ブロッキングと呼ぶ。
bool Ppu::stat_line() const {
  if ((stat_ & 0x40) && (ly_ == lyc_)) return true;  // LYC=LY 一致
  if ((stat_ & 0x20) && mode_ == 2) return true;  // Mode2 (OAM)
  if ((stat_ & 0x10) && mode_ == 1) return true;  // Mode1 (VBlank)
  if ((stat_ & 0x08) && mode_ == 0) return true;  // Mode0 (HBlank)
  return false;
}

void Ppu::update_stat_line() {
  bool now = stat_line();
  if (now && !stat_line_prev_)
    cpu_.request_interrupt(1);  // Low→High の瞬間だけ発火
  stat_line_prev_ = now;
}

void Ppu::enter_mode(int m) {
  mode_ = m;
  stat_ = uint8_t((stat_ & 0xFC) | (m & 3));
  if (m == 0) hblank_flag_ = true;  // HBlank 進入を HDMA 用に記録
  update_stat_line();
}
void Ppu::check_lyc() {
  bool eq = (ly_ == lyc_);
  if (eq)
    stat_ |= 0x04;
  else
    stat_ &= ~uint8_t(0x04);
  update_stat_line();
}

// CPU が進んだぶんだけ dot を進める。LCD が消えている間は LY もモードも 0 に
// 張り付き、時間が止まったように見えるのが実機の振る舞い。
void Ppu::step(int t) {
  if (!(lcdc_ & 0x80)) {
    ly_ = 0;
    dot_ = 0;
    mode_ = 0;
    stat_ = uint8_t(stat_ & 0xFC);
    return;
  }
  while (t-- > 0) {
    ++dot_;
    if (mode_ == 2 && dot_ >= 80) {
      enter_mode(3);
    }  // OAM 探索は 80 dot
    else if (mode_ == 3 &&
             dot_ >= 80 + 172) {  // 描画は固定 172 dot (実機は伸縮)
      render_scanline();  // Mode3→0 の境目で 1 ライン描く
      enter_mode(0);
    } else if (mode_ == 0 && dot_ >= 456) {
      dot_ = 0;
      ++ly_;
      check_lyc();
      if (ly_ == 144) {  // 表示 144 行を終えたら VBlank へ
        enter_mode(1);
        cpu_.request_interrupt(0);  // VBlank 割り込み
        frame_ready_ = true;
      } else {
        enter_mode(2);
      }
    } else if (mode_ == 1 && dot_ >= 456) {
      dot_ = 0;
      ++ly_;
      if (ly_ > 153) {  // 154 行で 1 フレーム完了
        ly_ = 0;
        window_line_ = 0;  // Window 行カウンタはフレーム先頭でリセット
        enter_mode(2);
      }
      check_lyc();
    }
  }
}

// CGB のパレットは 1 色 15bit (RGB 各 5bit)。5bit を 8bit へ広げるとき、単純に
// << 3 すると最大値が 248 止まりで白が濁る。上位 3bit を下へ足し込む
// (c8 = c5<<3 | c5>>2) と 31 がちょうど 255 になる。
uint32_t Ppu::cgb_color(uint16_t raw) {
  // RGB555 → ARGB8888。各 5bit を 8bit へ拡張（c8 = c5<<3 | c5>>2）。
  int r = raw & 0x1F, g = (raw >> 5) & 0x1F, b = (raw >> 10) & 0x1F;
  int R = (r << 3) | (r >> 2), G = (g << 3) | (g >> 2), B = (b << 3) | (b >> 2);
  return 0xFF000000u | (uint32_t(R) << 16) | (uint32_t(G) << 8) | uint32_t(B);
}

void Ppu::render_scanline() {
  if (cgb_)
    render_scanline_cgb();
  else
    render_scanline_dmg();
}

// 1 スキャンラインを一気に描く。実機は dot 単位のパイプラインで 1 ピクセル
// ずつ吐き出すが、ここでは Mode3 が終わる瞬間にまとめて 1 行ぶん作る。
// 描く順は BG → Window → OBJ で、後から描いたものが上に乗る。
void Ppu::render_scanline_dmg() {
  if (ly_ >= H) return;
  std::array<uint8_t, W> bg_color_id{};  // OBJ の優先判定で使う (第 13 章)

  // Background: 画面は 32×32 個のタイル番号が並んだ「タイルマップ」と、
  // 8×8 の絵が詰まった「タイルデータ」の 2 段構えで出来ている。1 タイルは
  // 16 バイト、1 行ぶんが 2 バイトで、その 2 バイトを縦に重ねた 2bit が色番号
  // になる (プレーン方式)。SCY/SCX ぶんずらして 256×256 の中を 160×144 の窓で
  // 覗くので、& 0xFF で素直に一周する。
  if (lcdc_ & 0x01) {
    bool unsigned_addr = lcdc_ & 0x10;
    uint16_t map_base = (lcdc_ & 0x08) ? 0x9C00 : 0x9800;
    int y = (ly_ + scy_) & 0xFF;
    int tile_y = y >> 3, line = y & 7;
    for (int x = 0; x < W; ++x) {
      int xx = (x + scx_) & 0xFF;
      int idx = vram_[map_base + tile_y * 32 + (xx >> 3) - 0x8000];
      // タイルデータの引き方は LCDC bit4 で 2 通りある。$8000 起点なら番号は
      // 符号なし 0-255、$9000 起点なら符号つき -128〜127。同じ番号でも別の絵に
      // なるので、ここを取り違えると画面が「それらしいゴミ」で埋まる。
      uint16_t ta = unsigned_addr
                        ? uint16_t(0x8000 + uint16_t(idx) * 16)
                        : uint16_t(0x9000 + int16_t(int8_t(idx)) * 16);
      uint8_t lo = vram_[ta + line * 2 - 0x8000];
      uint8_t hi = vram_[ta + line * 2 + 1 - 0x8000];
      int bit = 7 - (xx & 7);
      int color = ((hi >> bit) & 1) << 1 | ((lo >> bit) & 1);
      bg_color_id[x] = uint8_t(color);
      fb_[ly_ * W + x] = shade(bgp_, color);
    }
  } else {
    for (int x = 0; x < W; ++x) fb_[ly_ * W + x] = SHADES[0];
  }

  // Window: BG と同じ描き方だが、スクロールせず常に左上から描き始める領域。
  // 画面上の位置は WX-7 / WY で決まる (この -7 は実機の癖)。行カウンタが LY と
  // 別なのは、「実際に描いた行だけ進む」ため。途中で WY を動かすゲームがある。
  bool wnd_drawn = false;
  if ((lcdc_ & 0x21) == 0x21 && wy_ <= ly_ && wx_ <= 166) {
    uint16_t map_base = (lcdc_ & 0x40) ? 0x9C00 : 0x9800;
    bool unsigned_addr = lcdc_ & 0x10;
    int y = window_line_;
    int tile_y = y >> 3, line = y & 7;
    for (int x = 0; x < W; ++x) {
      int wx_off = x - (int(wx_) - 7);
      if (wx_off < 0) continue;
      int idx = vram_[map_base + tile_y * 32 + (wx_off >> 3) - 0x8000];
      uint16_t ta = unsigned_addr
                        ? uint16_t(0x8000 + uint16_t(idx) * 16)
                        : uint16_t(0x9000 + int16_t(int8_t(idx)) * 16);
      uint8_t lo = vram_[ta + line * 2 - 0x8000];
      uint8_t hi = vram_[ta + line * 2 + 1 - 0x8000];
      int bit = 7 - (wx_off & 7);
      int color = ((hi >> bit) & 1) << 1 | ((lo >> bit) & 1);
      bg_color_id[x] = uint8_t(color);
      fb_[ly_ * W + x] = shade(bgp_, color);
      wnd_drawn = true;
    }
  }
  if (wnd_drawn) ++window_line_;

  if (!(lcdc_ & 0x02)) return;

  // OBJ (スプライト): OAM に 40 個ぶんの情報 (Y, X, タイル番号, 属性) が並ぶ。
  // 1 ラインに出せるのは先着 10 個までで、これは実機の探索時間 (Mode2 の 80
  // dot) から来る制限。ちらつきを起こすゲームはこの上限に当たっている。
  int sprite_h = (lcdc_ & 0x04) ? 16 : 8;
  struct Cand {
    int x, oam_index;
  };
  std::array<Cand, 10> cands{};
  int n = 0;
  for (int i = 0; i < 40 && n < 10; ++i) {
    int oy = int(oam_[i * 4 + 0]) - 16;
    if (int(ly_) >= oy && int(ly_) < oy + sprite_h)
      cands[n++] = {int(oam_[i * 4 + 1]) - 8, i};
  }
  // DMG の重なり順は「X が小さいほど手前」。同じ X なら OAM の若い方が手前で、
  // stable_sort だからその並びが保たれる。描画は奥から順 (逆走査) に上書き。
  std::stable_sort(cands.begin(),
                   cands.begin() + n,  // DMG: X が小さいスプライトが手前
                   [](const Cand& a, const Cand& b) { return a.x < b.x; });

  for (int s = n - 1; s >= 0; --s) {
    int i = cands[s].oam_index;
    int oy = int(oam_[i * 4 + 0]) - 16;
    int ox = cands[s].x;
    uint8_t tile = oam_[i * 4 + 2];
    uint8_t attr = oam_[i * 4 + 3];
    if (sprite_h == 16) tile &= 0xFE;

    int ly_in = int(ly_) - oy;
    if (attr & 0x40) ly_in = sprite_h - 1 - ly_in;
    uint16_t ta = uint16_t(0x8000 + uint16_t(tile) * 16 + ly_in * 2);
    uint8_t lo = vram_[ta - 0x8000];
    uint8_t hi = vram_[ta + 1 - 0x8000];

    for (int px = 0; px < 8; ++px) {
      int x = ox + px;
      if (x < 0 || x >= W) continue;
      int bit = (attr & 0x20) ? px : (7 - px);  // 属性 bit5 で左右反転
      int color = ((hi >> bit) & 1) << 1 | ((lo >> bit) & 1);
      if (color == 0) continue;  // OBJ の色 0 は「透明」(BG が見える)
      // 属性 bit7 が立っていると BG の色 1-3 の裏に回る。キャラが草むらに
      // 隠れる、といった表現はこのビットで作る。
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
  auto draw_bg_pixel = [&](int x, int idx, uint8_t attr, int l, int xx_or_off,
                           bool unsigned_addr) {
    int palnum = attr & 0x07;
    int tbank = (attr >> 3) & 1;
    bool xflip = attr & 0x20;
    uint16_t ta = unsigned_addr ? uint16_t(0x8000 + uint16_t(idx) * 16)
                                : uint16_t(0x9000 + int16_t(int8_t(idx)) * 16);
    int base = tbank * 0x2000 + (ta - 0x8000);
    uint8_t lo = vram_[base + l * 2];
    uint8_t hi = vram_[base + l * 2 + 1];
    int bit = xflip ? (xx_or_off & 7) : 7 - (xx_or_off & 7);
    int color = ((hi >> bit) & 1) << 1 | ((lo >> bit) & 1);
    bg_color_id[x] = uint8_t(color);
    bg_priority[x] = (attr & 0x80) ? 1 : 0;
    uint16_t raw = uint16_t(bg_cram_[palnum * 8 + color * 2] |
                            (bg_cram_[palnum * 8 + color * 2 + 1] << 8));
    fb_[ly_ * W + x] = cgb_color(raw);
  };

  // Background（CGB では LCDC bit0 は「マスター優先」の意味になり、常に描画）
  {
    bool unsigned_addr = lcdc_ & 0x10;
    uint16_t map_base = (lcdc_ & 0x08) ? 0x9C00 : 0x9800;
    int y = (ly_ + scy_) & 0xFF;
    int tile_y = y >> 3, line = y & 7;
    for (int x = 0; x < W; ++x) {
      int xx = (x + scx_) & 0xFF;
      int moff = map_base + tile_y * 32 + (xx >> 3) - 0x8000;
      uint8_t attr = vram_[0x2000 + moff];
      int l = (attr & 0x40) ? 7 - line : line;
      draw_bg_pixel(x, vram_[moff], attr, l, xx, unsigned_addr);
    }
  }

  // Window（BG と同じく、CGB では LCDC bit0 に関係なく bit5 だけで表示が決まる）
  bool wnd_drawn = false;
  if ((lcdc_ & 0x20) && wy_ <= ly_ && wx_ <= 166) {
    uint16_t map_base = (lcdc_ & 0x40) ? 0x9C00 : 0x9800;
    bool unsigned_addr = lcdc_ & 0x10;
    int y = window_line_;
    int tile_y = y >> 3, line = y & 7;
    for (int x = 0; x < W; ++x) {
      int wx_off = x - (int(wx_) - 7);
      if (wx_off < 0) continue;
      int moff = map_base + tile_y * 32 + (wx_off >> 3) - 0x8000;
      uint8_t attr = vram_[0x2000 + moff];
      int l = (attr & 0x40) ? 7 - line : line;
      draw_bg_pixel(x, vram_[moff], attr, l, wx_off, unsigned_addr);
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
  int n = 0;
  for (int i = 0; i < 40 && n < 10; ++i) {
    int oy = int(oam_[i * 4 + 0]) - 16;
    if (int(ly_) >= oy && int(ly_) < oy + sprite_h)
      cands[n++] = {int(oam_[i * 4 + 1]) - 8, i};
  }
  for (int s = n - 1; s >= 0; --s) {
    int i = cands[s].oam_index;
    int oy = int(oam_[i * 4 + 0]) - 16;
    int ox = cands[s].x;
    uint8_t tile = oam_[i * 4 + 2];
    uint8_t attr = oam_[i * 4 + 3];
    if (sprite_h == 16) tile &= 0xFE;
    int ly_in = int(ly_) - oy;
    if (attr & 0x40) ly_in = sprite_h - 1 - ly_in;
    int obank = (attr >> 3) & 1;
    int palnum = attr & 0x07;
    uint16_t ta = uint16_t(0x8000 + uint16_t(tile) * 16 + ly_in * 2);
    int base = obank * 0x2000 + (ta - 0x8000);
    uint8_t lo = vram_[base];
    uint8_t hi = vram_[base + 1];
    for (int px = 0; px < 8; ++px) {
      int x = ox + px;
      if (x < 0 || x >= W) continue;
      int bit = (attr & 0x20) ? px : (7 - px);
      int color = ((hi >> bit) & 1) << 1 | ((lo >> bit) & 1);
      if (color == 0) continue;
      // CGB 優先: LCDC bit0=1 のときのみ BG が OBJ より前に出られる
      if (lcdc_ & 0x01) {
        if (bg_priority[x] && bg_color_id[x] != 0) continue;
        if ((attr & 0x80) && bg_color_id[x] != 0) continue;
      }
      uint16_t raw = uint16_t(obj_cram_[palnum * 8 + color * 2] |
                              (obj_cram_[palnum * 8 + color * 2 + 1] << 8));
      fb_[ly_ * W + x] = cgb_color(raw);
    }
  }
}

// $FF40-$FF4B と CGB 用レジスタの読み書き。ここに来る前に Bus が番地で振り分け
// 済みなので、PPU 側はレジスタの意味だけを見ればいい。
uint8_t Ppu::read_reg(uint16_t a) {
  switch (a) {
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

void Ppu::write_reg(uint16_t a, uint8_t v) {
  switch (a) {
    case 0xFF40: {
      bool was_on = lcdc_ & 0x80;
      lcdc_ = v;
      if (was_on && !(v & 0x80)) {  // LCD off の瞬間に LY/モードをクリア
        ly_ = 0;
        dot_ = 0;
        mode_ = 0;
        stat_ = uint8_t(stat_ & 0xFC);
      }
      break;
    }
    case 0xFF41:
      stat_ = uint8_t((stat_ & 0x07) | (v & 0x78));
      update_stat_line();
      break;
    case 0xFF42:
      scy_ = v;
      break;
    case 0xFF43:
      scx_ = v;
      break;
    case 0xFF44:
      ly_ = 0;
      break;  // LY への書込みは 0 リセット
    case 0xFF45:
      lyc_ = v;
      check_lyc();
      break;
    case 0xFF47:
      bgp_ = v;
      break;
    case 0xFF48:
      obp0_ = v;
      break;
    case 0xFF49:
      obp1_ = v;
      break;
    case 0xFF4A:
      wy_ = v;
      break;
    case 0xFF4B:
      wx_ = v;
      break;
    case 0xFF4F:
      if (cgb_) vbk_ = v & 1;
      break;
    case 0xFF68:
      if (cgb_) bcps_ = v;
      break;
    case 0xFF69:
      // パレット RAM は「$FF68 で番地を指し、$FF69 で 1 バイト書く」方式。
      // bit7 を立てておくと書くたびに番地が自動で進むので、64 バイトぶんを
      // 番地指定なしで流し込める。CGB のゲームはこれで一気に色を送る。
      if (cgb_) {
        bg_cram_[bcps_ & 0x3F] = v;
        if (bcps_ & 0x80)
          bcps_ = uint8_t(
              0x80 | ((bcps_ + 1) & 0x3F));  // bit7: 書くたび自動インクリメント
      }
      break;
    case 0xFF6A:
      if (cgb_) ocps_ = v;
      break;
    case 0xFF6B:
      if (cgb_) {
        obj_cram_[ocps_ & 0x3F] = v;
        if (ocps_ & 0x80) ocps_ = uint8_t(0x80 | ((ocps_ + 1) & 0x3F));
      }
      break;
  }
}

}  // namespace gb

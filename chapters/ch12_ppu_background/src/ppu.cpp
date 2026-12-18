#include "gb/ppu.hpp"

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

void Ppu::enter_mode(int m) {
  mode_ = m;
  stat_ = uint8_t((stat_ & 0xFC) | (m & 3));
  // STAT 割り込み（モード切替で発生。第 14 章で「STAT 線」方式に改める）
  bool fire = false;
  if (m == 0 && (stat_ & 0x08)) fire = true;
  if (m == 1 && (stat_ & 0x10)) fire = true;
  if (m == 2 && (stat_ & 0x20)) fire = true;
  if (fire) cpu_.request_interrupt(1);
}
void Ppu::check_lyc() {
  bool eq = (ly_ == lyc_);
  if (eq)
    stat_ |= 0x04;
  else
    stat_ &= ~uint8_t(0x04);
  if (eq && (stat_ & 0x40)) cpu_.request_interrupt(1);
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
        enter_mode(2);
      }
      check_lyc();
    }
  }
}

void Ppu::render_scanline() {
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
  }
}

}  // namespace gb

#pragma once
#include <array>
#include <cstdint>

namespace gb {

class Cpu;

// PPU は「1 dot ずつ進む状態機械」。1 ライン 456 dot を Mode2 (OAM 探索 80)
// → Mode3 (描画 172) → Mode0 (HBlank 残り) と進み、それを 144 行くり返して
// から Mode1 (VBlank) に 10 行ぶん留まる。合計 154 行 × 456 = 70224 dot が
// 1 フレームで、これを 1 秒に 59.7 回くり返す。
class Ppu {
 public:
  static constexpr int W = 160, H = 144;

  explicit Ppu(Cpu& cpu) : cpu_(cpu) {}

  void step(int cycles);
  bool frame_ready() {
    bool ready = frame_ready_;
    frame_ready_ = false;
    return ready;
  }
  int mode() const { return mode_; }
  bool take_hblank() {
    bool entered = hblank_flag_;
    hblank_flag_ = false;
    return entered;
  }

  // CGB モード設定（System から）
  void set_cgb(bool cgb) { cgb_ = cgb; }

  const uint32_t* framebuffer() const { return fb_.data(); }

  // VRAM は CGB で 2 バンク（$FF4F VBK で選択）
  uint8_t read_vram(uint16_t addr) const {
    return vram_[vbk_ * 0x2000 + (addr - 0x8000)];
  }
  void write_vram(uint16_t addr, uint8_t value) {
    vram_[vbk_ * 0x2000 + (addr - 0x8000)] = value;
  }
  uint8_t read_oam(uint16_t addr) const { return oam_[addr - 0xFE00]; }
  void write_oam(uint16_t addr, uint8_t value) { oam_[addr - 0xFE00] = value; }

  uint8_t read_reg(uint16_t addr);
  void write_reg(uint16_t addr, uint8_t value);

 private:
  Cpu& cpu_;

  std::array<uint8_t, 0x4000> vram_{};  // 2 バンク × 8KiB
  std::array<uint8_t, 0xA0> oam_{};
  std::array<uint32_t, W * H> fb_{};

  // LCDC ($FF40) のビット割り当て: bit7 LCD ON / bit6 Window のマップ選択 /
  // bit5 Window 表示 / bit4 タイルデータの並び / bit3 BG のマップ選択 /
  // bit2 OBJ サイズ (8x8 か 8x16) / bit1 OBJ 表示 / bit0 BG 表示。
  // 描画コードの 0x01 や 0x10 といったマスクは、すべてこの表を引いている。
  //
  // STAT ($FF41): bit6 LYC 一致で割り込み / bit5,4,3 Mode2,1,0 で割り込み /
  // bit2 LYC 一致フラグ / bit1-0 現在のモード。第 14 章の STAT 線は、この
  // 上位ビットと現在の状態を突き合わせて作る。
  uint8_t lcdc_ = 0x91, stat_ = 0x80;
  uint8_t scy_ = 0, scx_ = 0;
  uint8_t ly_ = 0, lyc_ = 0;
  uint8_t bgp_ = 0xFC, obp0_ = 0xFF, obp1_ = 0xFF;
  uint8_t wy_ = 0, wx_ = 0;

  // ----- CGB -----
  bool cgb_ = false;
  uint8_t vbk_ = 0;  // $FF4F VRAM バンク
  std::array<uint8_t, 64> bg_cram_{};  // BG パレット RAM（8×4×2B）
  std::array<uint8_t, 64> obj_cram_{};  // OBJ パレット RAM
  uint8_t bcps_ = 0, ocps_ = 0;  // $FF68/$FF6A: インデックス+自動加算

  int dot_ = 0;
  int off_dots_ = 0;  // LCD が消えてから数えた dot
  int mode_ = 2;
  bool frame_ready_ = false;
  bool stat_line_prev_ = false;
  bool hblank_flag_ = false;
  uint8_t window_line_ = 0;
  bool wy_reached_ = false;  // このフレームで LY が WY と等しくなったか

  void enter_mode(int mode);
  void render_scanline();
  void render_scanline_dmg();
  void render_scanline_cgb();
  void check_lyc();
  bool stat_line() const;
  void update_stat_line();

  static uint32_t cgb_color(uint16_t rgb555);
};

}  // namespace gb

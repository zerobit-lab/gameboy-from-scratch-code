#pragma once
#include <array>
#include <cstdint>
#include <functional>

namespace gb {

class Cartridge;
class Cpu;
class Ppu;
class Apu;
class Timer;
class Joypad;

// CPU から見えるのは $0000-$FFFF の 64KiB だけで、その番地を見て担当のチップや
// メモリへ振り分けるのが Bus の役割。接続先のチップは前方宣言 + ポインタで
// 持つので、まだ書いていないチップがあってもコンパイルが通る。
// 接続に使う attach とポインタ 5 個だけ先に用意しておく。
class Bus {
 public:
  explicit Bus(Cartridge& cart) : cart_(cart) {}

  void attach(Cpu* cpu, Ppu* ppu, Apu* apu, Timer* timer, Joypad* joypad) {
    cpu_ = cpu;
    ppu_ = ppu;
    apu_ = apu;
    timer_ = timer;
    joypad_ = joypad;
  }
  Cpu* cpu() { return cpu_; }
  Ppu* ppu() { return ppu_; }
  Apu* apu() { return apu_; }
  Timer* timer() { return timer_; }
  Joypad* joypad() { return joypad_; }

  uint8_t read8(uint16_t addr);
  void write8(uint16_t addr, uint8_t value);
  // SM83 はリトルエンディアン (下位バイトが先)。read8/write8 を 2 回呼ぶだけの
  // 短い関数なので、ヘッダに書いてインライン展開させる。
  uint16_t read16(uint16_t addr) {
    uint8_t lo = read8(addr);
    uint8_t hi = read8(addr + 1);
    return uint16_t(hi) << 8 | lo;
  }
  void write16(uint16_t addr, uint16_t value) {
    write8(addr, uint8_t(value & 0xFF));
    write8(addr + 1, uint8_t(value >> 8));
  }

  void set_serial_callback(std::function<void(char)> callback) {
    serial_cb_ = std::move(callback);
  }

  // ----- CGB -----
  void set_cgb(bool cgb) { cgb_ = cgb; }
  void hdma_hblank();  // HBlank ごとに System が呼ぶ

 private:
  Cartridge& cart_;
  Cpu* cpu_ = nullptr;
  Ppu* ppu_ = nullptr;
  Apu* apu_ = nullptr;
  Timer* timer_ = nullptr;
  Joypad* joypad_ = nullptr;

  // DMG が使うのは先頭 8KiB だけ。CGB は 4KiB × 8 バンクに増える (第 22 章)。
  // 配列は最初から 32KiB 取っておく。DMG では svbk_=1 固定なので $D000-$DFFF は
  // 常にバンク 1、つまり従来どおり連続した 8KiB として振る舞う。
  std::array<uint8_t, 0x8000> wram_{};  // CGB: 8 バンク × 4KiB
  std::array<uint8_t, 0x80> hram_{};  // $FF80-$FFFE。OAM DMA 中も使える RAM
  uint8_t ie_ = 0;  // $FFFF。I/O 領域から離れて 1 バイトだけここにある
  uint8_t if_reg_ = 0;
  uint8_t serial_data_ = 0;
  uint8_t serial_ctrl_ = 0;
  std::function<void(char)> serial_cb_;

  // ----- CGB -----
  bool cgb_ = false;
  uint8_t svbk_ = 1;  // $FF70 WRAM バンク
  uint16_t hdma_src_ = 0, hdma_dst_ = 0x8000;
  uint8_t hdma5_ = 0xFF;
  bool hdma_active_ = false;
  void hdma_copy_byte();  // 1 バイト写して、転送元と転送先を進める
  int wram_bank() const {
    int bank = svbk_ & 7;
    return bank ? bank : 1;
  }
};

}  // namespace gb

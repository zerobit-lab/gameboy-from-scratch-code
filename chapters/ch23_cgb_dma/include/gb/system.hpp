#pragma once
#include <string>

#include "gb/apu.hpp"
#include "gb/bus.hpp"
#include "gb/cartridge.hpp"
#include "gb/cpu.hpp"
#include "gb/joypad.hpp"
#include "gb/ppu.hpp"
#include "gb/timer.hpp"

namespace gb {

// ここまでに作った 7 つの部品 (Cartridge / Bus / Cpu / Ppu / Apu / Timer /
// Joypad) を 1 つにまとめ、attach による接続まで済ませたクラス。フロント側は
// System を作って run_one_frame() を呼ぶだけでよくなり、テストランナーも
// 同じクラスを使い回せる。
class System {
 public:
  explicit System(Cartridge cart);

  void run_one_frame();

  Cpu& cpu() { return cpu_; }
  Bus& bus() { return bus_; }
  Ppu& ppu() { return ppu_; }
  Apu& apu() { return apu_; }
  Timer& timer() { return timer_; }
  Joypad& joypad() { return joypad_; }
  Cartridge& cart() { return cart_; }

  const uint32_t* framebuffer() const { return ppu_.framebuffer(); }

  void load_battery(const std::string& path);
  void save_battery(const std::string& path) const;

 private:
  // 宣言順がそのまま構築順で、この並びが依存関係の順序になっている
  // (詳細は system.cpp のコンストラクタ)。
  Cartridge cart_;
  Bus bus_;
  Cpu cpu_;
  Ppu ppu_;
  Apu apu_;
  Timer timer_;
  Joypad joypad_;
};

}  // namespace gb

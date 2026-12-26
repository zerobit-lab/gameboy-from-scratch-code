#include "gb/system.hpp"

#include <fstream>

#include "gb/mbc.hpp"

namespace gb {

// メンバは「宣言した順」に構築される。bus_ は cart_ を、cpu_ は bus_ を
// 参照するので、ヘッダのメンバの並び順そのものが依存関係の順番になっている。
// 並べ替えると、まだ作られていない部品への参照を渡してしまうので注意。
System::System(Cartridge cart)
    : cart_(std::move(cart)),
      bus_(cart_),
      cpu_(bus_),
      ppu_(cpu_),
      timer_(cpu_),
      joypad_(cpu_) {
  bool cgb = (cart_.header().cgb_flag & 0x80) != 0;
  cpu_.set_cgb(cgb);
  ppu_.set_cgb(cgb);
  bus_.set_cgb(cgb);
  bus_.attach(&cpu_, &ppu_, &apu_, &timer_, &joypad_);
  cpu_.reset();
  apu_.reset();
}

// エミュレータの基本ループ。CPU を 1 命令進め、消費した T-cycle と同じだけ
// 他のチップを進める、を PPU が 1 フレーム描き終えるまで繰り返す。時間の基準は
// CPU の戻り値だけで、他のチップはその値のぶんだけ進む。
void System::run_one_frame() {
  while (true) {
    int cycles = cpu_.step();
    // CGB の倍速モードでは CPU/Timer が 2 倍速。PPU/APU は実時間で進むので、
    // 2 T-cycle を 1 dot に換算して渡す。
    int ppu_cycles = cpu_.double_speed() ? cycles / 2 : cycles;
    ppu_.step(ppu_cycles);
    if (ppu_.take_hblank()) bus_.hdma_hblank();
    apu_.step(ppu_cycles);
    timer_.step(cycles);
    if (ppu_.frame_ready()) break;
  }
}

// 電池付きカートリッジのセーブデータ。カートに載った RAM の
// 中身をそのまま .sav ファイルへ書き出し、起動時に戻すだけ。実機で電池が
// 切れると消えたのは、この RAM を電池で保持していたから。
void System::load_sram(const std::string& path) {
  if (!cart_.header().has_battery) return;
  std::ifstream file(path, std::ios::binary);
  if (!file) return;
  auto& ram = cart_.mbc().ram();
  if (!ram.empty())
    file.read(reinterpret_cast<char*>(ram.data()), std::streamsize(ram.size()));
}

void System::save_sram(const std::string& path) const {
  if (!cart_.header().has_battery) return;
  const auto& ram = cart_.mbc().ram();
  if (ram.empty()) return;
  std::ofstream file(path, std::ios::binary);
  file.write(reinterpret_cast<const char*>(ram.data()),
             std::streamsize(ram.size()));
}

}  // namespace gb

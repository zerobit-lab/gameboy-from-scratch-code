#include "gb/system.hpp"

#include <fstream>

#include "gb/mbc.hpp"

namespace gb {

// メンバは「宣言した順」に構築される。bus_ は cart_ を、cpu_ は bus_ を参照
// するので、ヘッダのメンバの並び順そのものが依存関係の順番になっている。
// 並べ替えると初期化されていない参照を掴む——ヘッダを触るときの注意点。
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
    int t = cpu_.step();
    // CGB ダブルスピード時は CPU/Timer が倍速。PPU/APU は実時間で進むので、
    // 2 T-cycle を 1 dot に換算して渡す。
    int pt = cpu_.double_speed() ? t / 2 : t;
    ppu_.step(pt);
    if (ppu_.take_hblank()) bus_.hdma_hblank();
    apu_.step(pt);
    timer_.step(t);
    if (ppu_.frame_ready()) break;
  }
}

// 電池付きカートリッジのセーブデータ。カートに載った RAM の中身をそのまま
// .sav ファイルへ落とし、起動時に戻すだけ。実機で電池が切れると消えたのは、
// この RAM を電池で保持していたから。
void System::load_battery(const std::string& path) {
  if (!cart_.header().has_battery) return;
  std::ifstream f(path, std::ios::binary);
  if (!f) return;
  auto& ram = cart_.mbc().ram();
  if (!ram.empty())
    f.read(reinterpret_cast<char*>(ram.data()), std::streamsize(ram.size()));
}

void System::save_battery(const std::string& path) const {
  if (!cart_.header().has_battery) return;
  const auto& ram = cart_.mbc().ram();
  if (ram.empty()) return;
  std::ofstream f(path, std::ios::binary);
  f.write(reinterpret_cast<const char*>(ram.data()),
          std::streamsize(ram.size()));
}

}  // namespace gb

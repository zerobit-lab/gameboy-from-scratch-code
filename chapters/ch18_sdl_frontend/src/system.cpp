#include "gb/system.hpp"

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
    ppu_.step(t);
    apu_.step(t);
    timer_.step(t);
    if (ppu_.frame_ready()) break;
  }
}

}  // namespace gb

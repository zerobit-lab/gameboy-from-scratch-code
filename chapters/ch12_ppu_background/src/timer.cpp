#include "gb/timer.hpp"

#include "gb/cpu.hpp"

namespace gb {

// CPU が消費した T-cycle ぶんカウンタを進める。1 サイクルずつ進めているのは、
// TIMA が「選択ビットの立ち下がり」という*エッジ*で増えるから。まとめて加算すると
// 途中の立ち下がりを見落とす。
void Timer::step(int cycles) {
  while (cycles-- > 0) {
    if (reload_pending_) {  // 前のサイクルまでにあふれていた
      if (--reload_delay_ == 0) {
        tima_ = tma_;
        cpu_.request_interrupt(2);  // Timer
        reload_pending_ = false;
      }
    }
    bool prev = and_result();  // 進める前の AND の結果
    ++div_;
    bool next = and_result();  // 進めた後の AND の結果
    if (prev && !next) increment_tima();  // 1→0 (立ち下がり) で TIMA++
  }
}

// TIMA を 1 進める。あふれても、すぐ TMA が入るわけではない。
// 実機は 4 T-cycle の間だけ TIMA が 0 のままで、それから TMA を読み込んで
// 割り込みを要求する。この 4T のずれは cpu_instrs では検査されず、
// Mooneye の tima_reload が検査する。
void Timer::increment_tima() {
  if (++tima_ == 0) {
    reload_pending_ = true;  // オーバーフローの 4T 後に TMA が入る
    reload_delay_ = 4;
  }
}

uint8_t Timer::read(uint16_t addr) const {
  switch (addr) {
    case 0xFF04:
      return uint8_t(div_ >> 8);  // DIV は内部 16bit カウンタの上位 8bit
    case 0xFF05:
      return tima_;
    case 0xFF06:
      return tma_;
    case 0xFF07:
      return uint8_t(tac_ | 0xF8);  // 未使用ビットは 1
  }
  return 0xFF;
}

// DIV と TAC への書込みは、選んだビットと有効ビットの AND の結果を変えること
// がある。回路は「AND の結果が 1→0 に変わったか」しか見ていないので、書込みで
// 変わったときも繰り上がりと区別がつかず TIMA が進む。書込みの前後で AND の結果
// を比べて再現する。
void Timer::write(uint16_t addr, uint8_t value) {
  bool prev = and_result();
  switch (addr) {
    case 0xFF04:
      div_ = 0;
      break;  // 書込みは値に関係なく 0 リセット
    case 0xFF05:
      // 遅延中に TIMA へ書くと、再ロードは取り消される (書いた値が残る)。
      tima_ = value;
      reload_pending_ = false;
      break;
    case 0xFF06:
      tma_ = value;
      break;
    case 0xFF07:
      tac_ = value & 7;
      break;  // bit2: enable, bit1-0: 周波数
  }
  if (prev && !and_result()) increment_tima();  // 書込みで 1→0 になった
}

}  // namespace gb

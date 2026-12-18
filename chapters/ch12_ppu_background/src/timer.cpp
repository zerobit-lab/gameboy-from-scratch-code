#include "gb/timer.hpp"

#include "gb/cpu.hpp"

namespace gb {

// CPU が消費した T-cycle ぶんカウンタを進める。1 サイクルずつ回しているのは、
// TIMA が「選択ビットの立下り」という*エッジ*で増えるから。まとめて加算すると
// 途中の立下りを見落とす。
void Timer::step(int t) {
  while (t-- > 0) {
    bool prev = timer_signal();  // 進める前の信号
    ++div_;
    bool next = timer_signal();  // 進めた後の信号
    if (prev && !next) increment_tima();  // 1→0 (立下り) で TIMA++
    if (reload_pending_) {
      if (--reload_delay_ == 0) {
        tima_ = tma_;
        cpu_.request_interrupt(2);  // Timer
        reload_pending_ = false;
      }
    }
  }
}

// TIMA を 1 進める。あふれても、すぐ TMA が入るわけではない。実機は 4 T-cycle の
// 間だけ TIMA=0 を見せ、それから TMA を読み込んで割り込みを上げる。
// この 4T のずれは cpu_instrs では検査されず、Mooneye の tima_reload が見る。
void Timer::increment_tima() {
  if (++tima_ == 0) {
    reload_pending_ = true;  // オーバーフローの 4T 後に TMA が入る
    reload_delay_ = 4;
  }
}

uint8_t Timer::read(uint16_t a) const {
  switch (a) {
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

// DIV と TAC への書込みは、信号 (選んだビット AND 有効) を変えることがある。
// 回路は「信号が 1→0 に落ちたか」しか見ていないので、書込みで落ちたときも
// 繰り上がりと区別がつかず TIMA が進む。書込みの前後で信号を比べて再現する。
void Timer::write(uint16_t a, uint8_t v) {
  bool prev = timer_signal();
  switch (a) {
    case 0xFF04:
      div_ = 0;
      break;  // 書込みは値に関係なく 0 リセット
    case 0xFF05:
      // 遅延中に TIMA へ書くと、再ロードは取り消される (書いた値が残る)。
      tima_ = v;
      reload_pending_ = false;
      break;
    case 0xFF06:
      tma_ = v;
      break;
    case 0xFF07:
      tac_ = v & 7;
      break;  // bit2: enable, bit1-0: 周波数
  }
  if (prev && !timer_signal()) increment_tima();  // 書込みで信号が落ちた
}

}  // namespace gb

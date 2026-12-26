#pragma once
#include <cstdint>

namespace gb {
class Cpu;

// 実機のタイマは「毎 T-cycle で +1 される 16bit カウンタ」1 つから出来ている。
// DIV ($FF04) はその上位 8bit をそのまま読み出したもので、TIMA ($FF05) は同じ
// カウンタのどこか 1 ビットの立ち下がりで進む。だからこのクラスも 16bit の
// div_ だけを持ち、2 つのレジスタをそこから作り出す。
class Timer {
 public:
  explicit Timer(Cpu& cpu) : cpu_(cpu) {}
  void step(int cycles);
  uint8_t read(uint16_t addr) const;
  void write(uint16_t addr, uint8_t value);

 private:
  Cpu& cpu_;
  uint16_t div_ = 0;
  uint8_t tima_ = 0, tma_ = 0, tac_ = 0;
  bool reload_pending_ = false;
  int reload_delay_ = 0;

  // TAC bit1-0 が選ぶ「見るビット」。番号が大きいほど桁上がりが遅いので、
  // 9→4096Hz、3→262144Hz、5→65536Hz、7→16384Hz に対応する。周波数を数える
  // のではなく、1 つのカウンタのどのビットを見るかで速さを変えている。
  // 返すのは「選んだビットがいま 1 か」。
  bool is_selected_bit_set() const {
    static const int bit[4] = {9, 3, 5, 7};
    return ((div_ >> bit[tac_ & 3]) & 1) != 0;
  }

  // TIMA を進めるかどうかを決める値。選んだビットとタイマ有効 (TAC bit2) の
  // AND で、これが 1→0 に変わった瞬間 (立ち下がり) に TIMA が 1 進む。
  bool and_result() const { return is_selected_bit_set() && (tac_ & 4); }
  void increment_tima();
};

}  // namespace gb

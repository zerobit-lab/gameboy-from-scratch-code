#pragma once
#include <cstdint>

namespace gb {
class Cpu;

// ジョイパッドは 8 個のボタンを「方向キー 4 個」「ボタン 4 個」の 2 行 × 4 列の
// マトリクスとして配線してある。$FF00 の bit4/bit5 でどちらの行を見るかを選び、
// 下位 4bit にその行の状態が出る。こうすると、状態を読む線は 4 本で足りる。
class Joypad {
 public:
  // 並び順は $FF00 の下位 4bit の並びに合わせてある (行内で 0-3 が対応)。
  enum Button { Right = 0, Left, Up, Down, A, B, Select, Start };

  explicit Joypad(Cpu& cpu) : cpu_(cpu) {}
  void set_button(Button button, bool pressed);

  uint8_t read() const;
  void write(uint8_t value);

 private:
  Cpu& cpu_;
  uint8_t buttons_ = 0;  // 内部表現は押下 = 1 ($FF00 の負論理とは逆)
  uint8_t select_ = 0x30;  // bit5-4: どちらの行を選んでいるか (1 = 非選択)
};

}  // namespace gb

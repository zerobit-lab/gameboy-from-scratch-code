#include "gb/joypad.hpp"

#include "gb/cpu.hpp"

namespace gb {

// フロントエンド (SDL) から呼ばれる入口。押した「瞬間」だけ割り込みを上げたい
// ので、変更の前後で $FF00 の下位 4bit を見比べ、High→Low へ落ちたときだけ
// request_interrupt する。押しっぱなしで割り込みが鳴り続けることはない。
void Joypad::set_button(Button b, bool pressed) {
  uint8_t mask = uint8_t(1 << b);
  bool was_low = (read() & 0x0F) != 0x0F;  // High→Low 遷移の検出用
  if (pressed)
    buttons_ |= mask;
  else
    buttons_ &= ~mask;
  bool now_low = (read() & 0x0F) != 0x0F;
  if (!was_low && now_low) cpu_.request_interrupt(4);  // Joypad
}

// $FF00 の読み出し。ここは負論理で、押されているビットが 0 になる。ボタンの
// 端子はプルアップされていて、押すとグランドに落ちる——という電気の都合が
// そのままレジスタの意味になっている。慣れないうちは読み間違えやすい。
uint8_t Joypad::read() const {
  uint8_t out = 0x0F;  // 押されていない = 1 (負論理)
  if (!(select_ & 0x10)) {  // bit4=0: 方向キーを選択中
    if (buttons_ & (1 << Right)) out &= ~uint8_t(0x01);
    if (buttons_ & (1 << Left)) out &= ~uint8_t(0x02);
    if (buttons_ & (1 << Up)) out &= ~uint8_t(0x04);
    if (buttons_ & (1 << Down)) out &= ~uint8_t(0x08);
  }
  if (!(select_ & 0x20)) {  // bit5=0: ボタンを選択中
    if (buttons_ & (1 << A)) out &= ~uint8_t(0x01);
    if (buttons_ & (1 << B)) out &= ~uint8_t(0x02);
    if (buttons_ & (1 << Select)) out &= ~uint8_t(0x04);
    if (buttons_ & (1 << Start)) out &= ~uint8_t(0x08);
  }
  return uint8_t(0xC0 | (select_ & 0x30) | out);  // bit7-6 は常に 1
}

void Joypad::write(uint8_t v) {
  select_ = v & 0x30;
}  // 書けるのは選択ビットだけ

}  // namespace gb

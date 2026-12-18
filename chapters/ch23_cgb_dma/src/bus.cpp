#include "gb/bus.hpp"

#include "gb/apu.hpp"
#include "gb/cartridge.hpp"
#include "gb/cpu.hpp"
#include "gb/joypad.hpp"
#include "gb/mbc.hpp"
#include "gb/ppu.hpp"
#include "gb/timer.hpp"

namespace gb {

// アドレスを担当先へ振り分けるだけの関数。if を「上限アドレスの昇順」に並べて
// あるので、上から順に落ちてきた時点で範囲が確定する (下限の判定が要らない)。
// どこにも当たらなければ 0xFF。これは実機のオープンバス —— 何も繋がっていない
// 番地はプルアップされて 0xFF に見える —— を模したもの。
uint8_t Bus::read8(uint16_t a) {
  if (a < 0x8000) return cart_.mbc().read(a);
  if (a < 0xA000) return ppu_->read_vram(a);
  if (a < 0xC000) return cart_.mbc().read(a);
  if (a < 0xD000) return wram_[a - 0xC000];  // bank 0
  if (a < 0xE000) return wram_[wram_bank() * 0x1000 + (a - 0xD000)];
  // Echo RAM: $E000-$FDFF には WRAM の同じ中身が二重に見える。設計というより
  // 配線の都合で生まれた副産物で、$2000 引けば本体の番地になる。
  if (a < 0xFE00) {  // echo
    uint16_t m = uint16_t(a - 0x2000);
    return (m < 0xD000) ? wram_[m - 0xC000]
                        : wram_[wram_bank() * 0x1000 + (m - 0xD000)];
  }
  if (a < 0xFEA0) return ppu_->read_oam(a);
  if (a < 0xFF00) return 0xFF;  // unused
  // ここから下は $FF00 番台の I/O レジスタ。担当チップへそのまま渡す。
  if (a == 0xFF00) return joypad_->read();
  if (a == 0xFF01) return serial_data_;
  if (a == 0xFF02) return uint8_t(serial_ctrl_ | 0x7E);
  if (a >= 0xFF04 && a <= 0xFF07) return timer_->read(a);
  if (a == 0xFF0F) return uint8_t(0xE0 | (if_reg_ & 0x1F));
  if (a >= 0xFF10 && a <= 0xFF3F) return apu_->read(a);
  if (a >= 0xFF40 && a <= 0xFF4B) return ppu_->read_reg(a);
  if (a == 0xFF4D) return cgb_ ? cpu_->read_key1() : 0xFF;
  if (a == 0xFF4F) return ppu_->read_reg(a);
  if (a == 0xFF55)
    return cgb_ ? (hdma_active_ ? uint8_t(hdma5_ & 0x7F) : 0xFF) : 0xFF;
  if (a >= 0xFF68 && a <= 0xFF6B) return ppu_->read_reg(a);
  if (a == 0xFF70) return cgb_ ? uint8_t(0xF8 | (svbk_ & 7)) : 0xFF;
  if (a >= 0xFF80 && a < 0xFFFF) return hram_[a - 0xFF80];
  if (a == 0xFFFF) return ie_;
  return 0xFF;
}

// read8 と同じ順に並べた書き込み側。違いは「書けない場所では何もしない」点と、
// ROM 領域 ($0000-$7FFF) への書き込みが MBC へのバンク切替コマンドとして
// 解釈されること (第 15 章)。ROM は書き換わらないが、書く動作に意味がある。
void Bus::write8(uint16_t a, uint8_t v) {
  if (a < 0x8000) {
    cart_.mbc().write(a, v);
    return;
  }
  if (a < 0xA000) {
    ppu_->write_vram(a, v);
    return;
  }
  if (a < 0xC000) {
    cart_.mbc().write(a, v);
    return;
  }
  if (a < 0xD000) {
    wram_[a - 0xC000] = v;
    return;
  }  // bank 0
  if (a < 0xE000) {
    wram_[wram_bank() * 0x1000 + (a - 0xD000)] = v;
    return;
  }
  if (a < 0xFE00) {  // echo
    uint16_t m = uint16_t(a - 0x2000);
    if (m < 0xD000)
      wram_[m - 0xC000] = v;
    else
      wram_[wram_bank() * 0x1000 + (m - 0xD000)] = v;
    return;
  }
  if (a < 0xFEA0) {
    ppu_->write_oam(a, v);
    return;
  }
  if (a < 0xFF00) return;
  if (a == 0xFF00) {
    joypad_->write(v);
    return;
  }
  if (a == 0xFF01) {
    serial_data_ = v;
    return;
  }
  // シリアル: bit7 に 1 を書くと送信開始。実機はケーブルの先へ送るが、ここでは
  // コールバックへ 1 文字流すだけ。Blargg のテスト ROM はこの口に結果を書く。
  if (a == 0xFF02) {
    serial_ctrl_ = v;
    if ((v & 0x80) && serial_cb_) serial_cb_(char(serial_data_));
    return;
  }
  if (a >= 0xFF04 && a <= 0xFF07) {
    timer_->write(a, v);
    return;
  }
  if (a == 0xFF0F) {
    if_reg_ = v & 0x1F;
    return;
  }
  if (a >= 0xFF10 && a <= 0xFF3F) {
    apu_->write(a, v);
    return;
  }
  // OAM DMA: 書いた値 × 0x100 を先頭に 160 バイトを OAM へ転送する。実機では
  // 640 T-cycle かかり、その間 CPU は HRAM しか触れない。だからゲームは DMA
  // 起動ルーチンを HRAM に置いて実行する。ここでは即時コピーで済ませる。
  if (a == 0xFF46) {
    uint16_t src = uint16_t(v) << 8;
    // DMA は CPU とは別に番地を解釈し、$E000 以上は 0x2000 引いた WRAM を読む
    // ($FE00 → $DE00、$FF00 → $DF00)。read8 に任せると OAM や I/O を読んでしまう。
    if (src >= 0xE000) src = uint16_t(src - 0x2000);
    for (int i = 0; i < 0xA0; ++i)
      ppu_->write_oam(uint16_t(0xFE00 + i), read8(uint16_t(src + i)));
    return;
  }
  if (a >= 0xFF40 && a <= 0xFF4B) {
    ppu_->write_reg(a, v);
    return;
  }
  if (a == 0xFF4D) {
    if (cgb_) cpu_->write_key1(v);
    return;
  }
  if (a == 0xFF4F) {
    ppu_->write_reg(a, v);
    return;
  }
  if (a == 0xFF51 && cgb_) {
    hdma_src_ = uint16_t((v << 8) | (hdma_src_ & 0x00F0));
    return;
  }
  if (a == 0xFF52 && cgb_) {
    hdma_src_ = uint16_t((hdma_src_ & 0xFF00) | (v & 0xF0));
    return;
  }
  if (a == 0xFF53 && cgb_) {
    hdma_dst_ = uint16_t(0x8000 | ((v & 0x1F) << 8) | (hdma_dst_ & 0x00F0));
    return;
  }
  if (a == 0xFF54 && cgb_) {
    hdma_dst_ = uint16_t(0x8000 | (hdma_dst_ & 0x1F00) | (v & 0xF0));
    return;
  }
  // HDMA5: bit7=0 は General DMA (その場で全部転送。CPU は止まる)、bit7=1 は
  // HBlank DMA (毎 HBlank に 16 バイトずつ小分け転送)。進行中に bit7=0 を書くと
  // 中断、というのが CGB の作法。
  if (a == 0xFF55 && cgb_) {
    if (hdma_active_ && !(v & 0x80)) {  // 進行中の HBlank DMA を中断
      hdma_active_ = false;
      hdma5_ |= 0x80;
      return;
    }
    int len = ((v & 0x7F) + 1) * 16;
    if (v & 0x80) {  // HBlank DMA を予約
      hdma_active_ = true;
      hdma5_ = v & 0x7F;
    } else {  // General DMA を即時実行
      for (int i = 0; i < len; ++i)
        ppu_->write_vram(uint16_t(hdma_dst_ + i),
                         read8(uint16_t(hdma_src_ + i)));
      hdma_src_ = uint16_t(hdma_src_ + len);
      hdma_dst_ = uint16_t(hdma_dst_ + len);
      hdma_active_ = false;
      hdma5_ = 0xFF;
    }
    return;
  }
  if (a >= 0xFF68 && a <= 0xFF6B) {
    ppu_->write_reg(a, v);
    return;
  }
  if (a == 0xFF70) {
    if (cgb_) svbk_ = v & 7;
    return;
  }
  if (a >= 0xFF80 && a < 0xFFFF) {
    hram_[a - 0xFF80] = v;
    return;
  }
  if (a == 0xFFFF) {
    ie_ = v;
    return;
  }
}

// System が HBlank のたびに呼ぶ。1 回で 16 バイトだけ転送し、残り長さ (hdma5_)
// を 1 つ減らす。画面が描かれていない隙間を使うので、General DMA と違って
// ゲームの進行を止めずに VRAM を更新できる。
void Bus::hdma_hblank() {
  if (!hdma_active_) return;
  for (int i = 0; i < 16; ++i) {
    ppu_->write_vram(hdma_dst_, read8(hdma_src_));
    hdma_dst_ = uint16_t(hdma_dst_ + 1);
    hdma_src_ = uint16_t(hdma_src_ + 1);
  }
  if (hdma5_ == 0) {
    hdma_active_ = false;
    hdma5_ = 0xFF;
  } else
    --hdma5_;
}

}  // namespace gb

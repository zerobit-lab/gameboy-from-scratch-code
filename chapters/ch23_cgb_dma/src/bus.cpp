#include "gb/bus.hpp"

#include "gb/apu.hpp"
#include "gb/cartridge.hpp"
#include "gb/cpu.hpp"
#include "gb/joypad.hpp"
#include "gb/mbc.hpp"
#include "gb/ppu.hpp"
#include "gb/timer.hpp"

namespace gb {

// アドレスを担当先へ振り分けるだけの関数。if を「上限アドレスの昇順」に
// 並べてあるので、上から順に判定すれば範囲が決まる (下限の判定が要らない)。
// どの範囲にも当てはまらなければ 0xFF。実機でも、レジスタの無い I/O 領域の
// 番地を読むと 0xFF になる。
uint8_t Bus::read8(uint16_t addr) {
  if (addr < 0x8000) return cart_.mbc().read(addr);
  if (addr < 0xA000) return ppu_->read_vram(addr);
  if (addr < 0xC000) return cart_.mbc().read(addr);
  if (addr < 0xD000) return wram_[addr - 0xC000];  // bank 0
  if (addr < 0xE000) return wram_[wram_bank() * 0x1000 + (addr - 0xD000)];
  // Echo RAM: $E000-$FDFF には WRAM の同じ中身が二重に見える。意図した
  // 機能ではなく、配線の都合でそうなっている。$2000 引けば本体の番地になる。
  if (addr < 0xFE00) {  // echo
    uint16_t wram_addr = uint16_t(addr - 0x2000);
    return (wram_addr < 0xD000)
               ? wram_[wram_addr - 0xC000]
               : wram_[wram_bank() * 0x1000 + (wram_addr - 0xD000)];
  }
  if (addr < 0xFEA0) return ppu_->read_oam(addr);
  if (addr < 0xFF00) return 0xFF;  // unused
  // ここから下は $FF00 番台の I/O レジスタ。担当チップへそのまま渡す。
  if (addr == 0xFF00) return joypad_->read();
  if (addr == 0xFF01) return serial_data_;
  if (addr == 0xFF02) return uint8_t(serial_ctrl_ | 0x7E);
  if (addr >= 0xFF04 && addr <= 0xFF07) return timer_->read(addr);
  if (addr == 0xFF0F) return uint8_t(0xE0 | (if_reg_ & 0x1F));
  if (addr >= 0xFF10 && addr <= 0xFF3F) return apu_->read(addr);
  if (addr >= 0xFF40 && addr <= 0xFF4B) return ppu_->read_reg(addr);
  if (addr == 0xFF4D) return cgb_ ? cpu_->read_key1() : 0xFF;
  if (addr == 0xFF4F) return ppu_->read_reg(addr);
  if (addr == 0xFF55) return cgb_ ? hdma5_ : 0xFF;
  if (addr >= 0xFF68 && addr <= 0xFF6B) return ppu_->read_reg(addr);
  if (addr == 0xFF70) return cgb_ ? uint8_t(0xF8 | (svbk_ & 7)) : 0xFF;
  if (addr >= 0xFF80 && addr < 0xFFFF) return hram_[addr - 0xFF80];
  if (addr == 0xFFFF) return ie_;
  return 0xFF;
}

// read8 と同じ順に並べた書き込み側。違いは「書けない場所では何もしない」点と、
// ROM 領域 ($0000-$7FFF) への書き込みが MBC へのバンク切替コマンドとして
// 解釈されること (第 15 章)。ROM は書き換わらないが、書く動作に意味がある。
void Bus::write8(uint16_t addr, uint8_t value) {
  if (addr < 0x8000) {
    cart_.mbc().write(addr, value);
    return;
  }
  if (addr < 0xA000) {
    ppu_->write_vram(addr, value);
    return;
  }
  if (addr < 0xC000) {
    cart_.mbc().write(addr, value);
    return;
  }
  if (addr < 0xD000) {
    wram_[addr - 0xC000] = value;
    return;
  }  // bank 0
  if (addr < 0xE000) {
    wram_[wram_bank() * 0x1000 + (addr - 0xD000)] = value;
    return;
  }
  if (addr < 0xFE00) {  // echo
    uint16_t wram_addr = uint16_t(addr - 0x2000);
    if (wram_addr < 0xD000)
      wram_[wram_addr - 0xC000] = value;
    else
      wram_[wram_bank() * 0x1000 + (wram_addr - 0xD000)] = value;
    return;
  }
  if (addr < 0xFEA0) {
    ppu_->write_oam(addr, value);
    return;
  }
  if (addr < 0xFF00) return;
  if (addr == 0xFF00) {
    joypad_->write(value);
    return;
  }
  if (addr == 0xFF01) {
    serial_data_ = value;
    return;
  }
  // シリアル: bit7 に 1 を書くと送信開始。実機はケーブルの先へ送るが、ここでは
  // コールバックへ 1 文字渡すだけ。Blargg のテスト ROM はここに結果を書く。
  if (addr == 0xFF02) {
    serial_ctrl_ = value;
    if ((value & 0x80) && serial_cb_) serial_cb_(char(serial_data_));
    return;
  }
  if (addr >= 0xFF04 && addr <= 0xFF07) {
    timer_->write(addr, value);
    return;
  }
  if (addr == 0xFF0F) {
    if_reg_ = value & 0x1F;
    return;
  }
  if (addr >= 0xFF10 && addr <= 0xFF3F) {
    apu_->write(addr, value);
    return;
  }
  // OAM DMA: 書いた値 × 0x100 を先頭に 160 バイトを OAM へ転送する。
  // 実機では 640 T-cycle かかり、その間 CPU は HRAM しか正しく
  // 読み書きできない。だからゲームは DMA 起動ルーチンを HRAM に置いて実行する。
  // ここでは即時コピーで済ませる。
  if (addr == 0xFF46) {
    uint16_t src = uint16_t(value) << 8;
    // DMA は CPU とは別に番地を解釈し、$E000 以上は 0x2000 引いた WRAM を読む
    // ($FE00 → $DE00、$FF00 → $DF00)。read8 に任せると OAM や I/O を読んでしまう。
    if (src >= 0xE000) src = uint16_t(src - 0x2000);
    for (int i = 0; i < 0xA0; ++i)
      ppu_->write_oam(uint16_t(0xFE00 + i), read8(uint16_t(src + i)));
    return;
  }
  if (addr >= 0xFF40 && addr <= 0xFF4B) {
    ppu_->write_reg(addr, value);
    return;
  }
  if (addr == 0xFF4D) {
    if (cgb_) cpu_->write_key1(value);
    return;
  }
  if (addr == 0xFF4F) {
    ppu_->write_reg(addr, value);
    return;
  }
  if (addr == 0xFF51 && cgb_) {
    hdma_src_ = uint16_t((value << 8) | (hdma_src_ & 0x00F0));
    return;
  }
  if (addr == 0xFF52 && cgb_) {
    hdma_src_ = uint16_t((hdma_src_ & 0xFF00) | (value & 0xF0));
    return;
  }
  if (addr == 0xFF53 && cgb_) {
    hdma_dst_ = uint16_t(0x8000 | ((value & 0x1F) << 8) | (hdma_dst_ & 0x00F0));
    return;
  }
  if (addr == 0xFF54 && cgb_) {
    hdma_dst_ = uint16_t(0x8000 | (hdma_dst_ & 0x1F00) | (value & 0xF0));
    return;
  }
  // HDMA5: bit7=0 は General DMA (その場で全部転送。CPU は止まる)、
  // bit7=1 は HBlank DMA (毎 HBlank に 16 バイトずつ小分け転送)。
  // 進行中に bit7=0 を書くと中断になる。
  if (addr == 0xFF55 && cgb_) {
    if (hdma_active_ && !(value & 0x80)) {  // 進行中の HBlank DMA を中断
      hdma_active_ = false;
      hdma5_ |= 0x80;
      return;
    }
    int len = ((value & 0x7F) + 1) * 16;
    if (value & 0x80) {  // HBlank DMA を予約
      hdma_active_ = true;
      hdma5_ = value & 0x7F;
    } else {  // General DMA を即時実行
      for (int i = 0; i < len; ++i) hdma_copy_byte();
      hdma_active_ = false;
      hdma5_ = 0xFF;
    }
    return;
  }
  if (addr >= 0xFF68 && addr <= 0xFF6B) {
    ppu_->write_reg(addr, value);
    return;
  }
  if (addr == 0xFF70) {
    if (cgb_) svbk_ = value & 7;
    return;
  }
  if (addr >= 0xFF80 && addr < 0xFFFF) {
    hram_[addr - 0xFF80] = value;
    return;
  }
  if (addr == 0xFFFF) {
    ie_ = value;
    return;
  }
}

// 1 バイト写して、転送元と転送先を 1 つ進める。転送先は VRAM の 8KiB の中だけ
// を動くので、$9FFF の次は $8000 に戻す。
void Bus::hdma_copy_byte() {
  ppu_->write_vram(hdma_dst_, read8(hdma_src_));
  hdma_src_ = uint16_t(hdma_src_ + 1);
  hdma_dst_ = uint16_t(0x8000 | ((hdma_dst_ + 1) & 0x1FFF));
}

// System が HBlank のたびに呼ぶ。1 回で 16 バイトだけ転送し、残り長さ (hdma5_)
// を 1 つ減らす。CPU が止まるのは 16 バイト写す間だけなので、General DMA と
// 違って、ゲームの処理を長く止めずに VRAM を更新できる。
void Bus::hdma_hblank() {
  if (!hdma_active_) return;
  for (int i = 0; i < 16; ++i) hdma_copy_byte();
  if (hdma5_ == 0) {
    hdma_active_ = false;
    hdma5_ = 0xFF;
  } else
    --hdma5_;
}

}  // namespace gb

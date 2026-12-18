#include "gb/mbc.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>

#include "gb/cartridge.hpp"

namespace gb {

namespace {

// 切替チップを積んでいない 32KiB カートリッジ。ROM の番地がそのままアドレスに
// 対応し、$A000-$BFFF に RAM があれば素通しするだけ。Tetris はこれ。
class NoMbc : public Mbc {
 public:
  NoMbc(std::vector<uint8_t> rom, std::size_t ram_size)
      : rom_(std::move(rom)), ram_(ram_size, 0) {}
  uint8_t read(uint16_t a) const override {
    if (a < 0x8000)
      return a < rom_.size() ? rom_[a] : 0xFF;  // 32KB がそのまま見える
    if (a >= 0xA000 && a < 0xC000 && !ram_.empty()) return ram_[a - 0xA000];
    return 0xFF;
  }
  void write(uint16_t a, uint8_t v) override {
    if (a >= 0xA000 && a < 0xC000 && !ram_.empty()) ram_[a - 0xA000] = v;
  }
  const std::vector<uint8_t>& ram() const override { return ram_; }
  std::vector<uint8_t>& ram() override { return ram_; }

 private:
  std::vector<uint8_t> rom_;
  std::vector<uint8_t> ram_;
};

// MBC の目的はただ一つ、「32KiB ぶんの窓しかない CPU に、それより大きい ROM を
// 見せる」こと。下半分 ($0000-$3FFF) は常に Bank 0 を映し、上半分 ($4000-$7FFF)
// に映すバンクを切り替える。切替の指示は ROM 領域への「書き込み」で行う。ROM は
// 本来書けないので、その動作をコマンドとして流用するのが発想の肝。
// MBC1 のレジスタは 4 領域: $0000-$1FFF RAM 有効化、$2000-$3FFF バンク下位
// 5bit、$4000-$5FFF 上位 2bit (RAM バンクと兼用)、$6000-$7FFF モード。
class Mbc1 : public Mbc {
 public:
  Mbc1(std::vector<uint8_t> rom, std::size_t ram_size)
      : rom_(std::move(rom)), ram_(ram_size, 0) {
    rom_banks_ = std::max<std::size_t>(rom_.size() / 0x4000, 2);
    ram_banks_ = ram_.empty() ? 0 : ram_.size() / 0x2000;
  }
  uint8_t read(uint16_t a) const override {
    if (a < 0x4000) {
      int bank = mode_ ? ((bank_hi_ << 5) % rom_banks_)
                       : 0;  // mode1 では下半分の窓もずれる
      return rom_[bank * 0x4000 + a];
    }
    if (a < 0x8000) {
      int bank = ((bank_hi_ << 5) | (bank_lo_ ? bank_lo_ : 1)) %
                 rom_banks_;  // bank_lo=0 は 1 に読み替え (MBC1 の罠)
      return rom_[bank * 0x4000 + (a - 0x4000)];
    }
    if (a >= 0xA000 && a < 0xC000 && ram_enable_ && !ram_.empty()) {
      int bank = mode_ ? (bank_hi_ % std::max<int>(1, ram_banks_)) : 0;
      return ram_[bank * 0x2000 + (a - 0xA000)];
    }
    return 0xFF;
  }
  void write(uint16_t a, uint8_t v) override {
    if (a < 0x2000)
      ram_enable_ = (v & 0x0F) == 0x0A;  // 下位 4bit=0xA で RAM 有効
    else if (a < 0x4000)
      bank_lo_ = v & 0x1F;  // ROM bank 下位 5bit
    else if (a < 0x6000)
      bank_hi_ = v & 0x03;  // 上位 2bit (RAM bank と兼用)
    else if (a < 0x8000)
      mode_ = v & 0x01;  // 0=ROM / 1=RAM バンキングモード
    else if (a >= 0xA000 && a < 0xC000 && ram_enable_ && !ram_.empty()) {
      int bank = mode_ ? (bank_hi_ % std::max<int>(1, ram_banks_)) : 0;
      ram_[bank * 0x2000 + (a - 0xA000)] = v;
    }
  }
  const std::vector<uint8_t>& ram() const override { return ram_; }
  std::vector<uint8_t>& ram() override { return ram_; }

 private:
  std::vector<uint8_t> rom_;
  std::vector<uint8_t> ram_;
  std::size_t rom_banks_ = 0;
  int ram_banks_ = 0;
  bool ram_enable_ = false;
  int bank_lo_ = 1, bank_hi_ = 0;
  int mode_ = 0;
};

// MBC2 の変わっている点は「RAM をカートリッジに積まず、チップの中に 512×4bit
// だけ持つ」こと。上位ニブルが物理的に無いので、読むとそこは必ず 1 になる。
// レジスタもアドレスの bit8 で「バンク番号」と「RAM 有効化」を切り替える。
class Mbc2 : public Mbc {
 public:
  explicit Mbc2(std::vector<uint8_t> rom)
      : rom_(std::move(rom)), ram_(512, 0xFF) {
    rom_banks_ = std::max<std::size_t>(rom_.size() / 0x4000, 2);
  }
  uint8_t read(uint16_t a) const override {
    if (a < 0x4000) return rom_[a];
    if (a < 0x8000) {
      int bank = bank_ % rom_banks_;
      return rom_[bank * 0x4000 + (a - 0x4000)];
    }
    if (a >= 0xA000 && a < 0xC000 && ram_enable_)
      return uint8_t(0xF0 | (ram_[(a - 0xA000) & 0x1FF] &
                             0x0F));  // 内蔵 512×4bit RAM: 上位ニブルは常に 1
    return 0xFF;
  }
  void write(uint16_t a, uint8_t v) override {
    if (a < 0x4000) {
      if (a & 0x100)
        bank_ = std::max(
            1, v & 0x0F);  // アドレス bit8 で ROM bank / RAM enable を区別
      else
        ram_enable_ = (v & 0x0F) == 0x0A;
    } else if (a >= 0xA000 && a < 0xC000 && ram_enable_) {
      ram_[(a - 0xA000) & 0x1FF] = v & 0x0F;
    }
  }
  const std::vector<uint8_t>& ram() const override { return ram_; }
  std::vector<uint8_t>& ram() override { return ram_; }

 private:
  std::vector<uint8_t> rom_;
  std::vector<uint8_t> ram_;
  std::size_t rom_banks_ = 0;
  bool ram_enable_ = false;
  int bank_ = 1;
};

// MBC3 はバンク番号が 7bit に広がり、さらに RTC (時計) を積めるようになった。
// RTC は $A000-$BFFF の窓に時刻レジスタとして現れ、$6000-$7FFF へ 00→01 と
// 書いた瞬間の時刻がラッチされる。ポケモン金銀の朝夜はこの仕組み。
class Mbc3 : public Mbc {
 public:
  Mbc3(std::vector<uint8_t> rom, std::size_t ram_size, bool has_rtc)
      : rom_(std::move(rom)), ram_(ram_size, 0), has_rtc_(has_rtc) {
    rom_banks_ = std::max<std::size_t>(rom_.size() / 0x4000, 2);
  }
  uint8_t read(uint16_t a) const override {
    if (a < 0x4000) return rom_[a];
    if (a < 0x8000) {
      int bank = (bank_ ? bank_ : 1) % rom_banks_;
      return rom_[bank * 0x4000 + (a - 0x4000)];
    }
    if (a >= 0xA000 && a < 0xC000 && ram_enable_) {
      if (ram_select_ <= 3) {
        if (ram_.empty()) return 0xFF;
        std::size_t off = std::size_t(ram_select_) * 0x2000 + (a - 0xA000);
        return off < ram_.size() ? ram_[off] : 0xFF;
      }
      if (has_rtc_ && ram_select_ >= 0x08 && ram_select_ <= 0x0C)
        return rtc_latched_[ram_select_ - 0x08];  // RTC はラッチ値を読む
    }
    return 0xFF;
  }
  void write(uint16_t a, uint8_t v) override {
    if (a < 0x2000)
      ram_enable_ = (v & 0x0F) == 0x0A;  // 下位 4bit=0xA で RAM 有効
    else if (a < 0x4000)
      bank_ = v & 0x7F;  // 7bit バンク (0→1 読み替えは read 側)
    else if (a < 0x6000)
      ram_select_ = v;
    else if (a < 0x8000) {
      if (latch_prev_ == 0 && v == 1) latch_now();  // 00→01 で現在時刻をラッチ
      latch_prev_ = v;
    } else if (a >= 0xA000 && a < 0xC000 && ram_enable_) {
      if (ram_select_ <= 3 && !ram_.empty()) {
        std::size_t off = std::size_t(ram_select_) * 0x2000 + (a - 0xA000);
        if (off < ram_.size()) ram_[off] = v;
      } else if (has_rtc_ && ram_select_ >= 0x08 && ram_select_ <= 0x0C) {
        rtc_[ram_select_ - 0x08] = v;
      }
    }
  }
  const std::vector<uint8_t>& ram() const override { return ram_; }
  std::vector<uint8_t>& ram() override { return ram_; }

 private:
  void latch_now() {
    std::time_t t = std::time(nullptr);
    std::tm* g = std::gmtime(&t);
    if (!g) return;
    rtc_[0] = uint8_t(g->tm_sec);
    rtc_[1] = uint8_t(g->tm_min);
    rtc_[2] = uint8_t(g->tm_hour);
    rtc_[3] = uint8_t(g->tm_yday & 0xFF);
    rtc_[4] = uint8_t((g->tm_yday >> 8) & 1);
    for (int i = 0; i < 5; ++i) rtc_latched_[i] = rtc_[i];
  }
  std::vector<uint8_t> rom_;
  std::vector<uint8_t> ram_;
  std::size_t rom_banks_ = 0;
  bool ram_enable_ = false, has_rtc_ = false;
  int bank_ = 1, ram_select_ = 0;
  int latch_prev_ = 1;
  uint8_t rtc_[5]{}, rtc_latched_[5]{};
};

// MBC5 はバンク番号が 9bit (最大 512 バンク = 8MiB) まで広がり、MBC1 と違って
// バンク 0 をそのまま指定できる。CGB 世代のゲームはほぼこれ。
class Mbc5 : public Mbc {
 public:
  Mbc5(std::vector<uint8_t> rom, std::size_t ram_size)
      : rom_(std::move(rom)), ram_(ram_size, 0) {
    rom_banks_ = std::max<std::size_t>(rom_.size() / 0x4000, 2);
    ram_banks_ = ram_.empty() ? 0 : ram_.size() / 0x2000;
  }
  uint8_t read(uint16_t a) const override {
    if (a < 0x4000) return rom_[a];
    if (a < 0x8000) {
      int bank = bank_ % rom_banks_;
      return rom_[bank * 0x4000 + (a - 0x4000)];
    }
    if (a >= 0xA000 && a < 0xC000 && ram_enable_ && !ram_.empty()) {
      int bank = ram_bank_ % std::max<int>(1, ram_banks_);
      return ram_[bank * 0x2000 + (a - 0xA000)];
    }
    return 0xFF;
  }
  void write(uint16_t a, uint8_t v) override {
    if (a < 0x2000)
      ram_enable_ = (v & 0x0F) == 0x0A;  // 下位 4bit=0xA で RAM 有効
    else if (a < 0x3000)
      bank_ = (bank_ & 0x100) | v;  // ROM bank 下位 8bit (0 も有効)
    else if (a < 0x4000)
      bank_ =
          (bank_ & 0x0FF) | ((v & 1) << 8);  // ROM bank bit8 (最大 512 バンク)
    else if (a < 0x6000)
      ram_bank_ = v & 0x0F;
    else if (a >= 0xA000 && a < 0xC000 && ram_enable_ && !ram_.empty()) {
      int bank = ram_bank_ % std::max<int>(1, ram_banks_);
      ram_[bank * 0x2000 + (a - 0xA000)] = v;
    }
  }
  const std::vector<uint8_t>& ram() const override { return ram_; }
  std::vector<uint8_t>& ram() override { return ram_; }

 private:
  std::vector<uint8_t> rom_;
  std::vector<uint8_t> ram_;
  std::size_t rom_banks_ = 0;
  int ram_banks_ = 0;
  bool ram_enable_ = false;
  int bank_ = 1, ram_bank_ = 0;
};

}  // namespace

// ヘッダの種別から実体を作るファクトリ。ここを通り抜けたあとは、Bus も CPU も
// 「どの MBC なのか」を二度と気にしない。
std::unique_ptr<Mbc> Mbc::create(const CartHeader& h,
                                 std::vector<uint8_t> rom) {
  switch (h.mbc) {
    case MbcType::None:
      return std::make_unique<NoMbc>(std::move(rom), h.ram_size);
    case MbcType::Mbc1:
      return std::make_unique<Mbc1>(std::move(rom), h.ram_size);
    case MbcType::Mbc2:
      return std::make_unique<Mbc2>(std::move(rom));
    case MbcType::Mbc3:
      return std::make_unique<Mbc3>(std::move(rom), h.ram_size, h.has_rtc);
    case MbcType::Mbc5:
      return std::make_unique<Mbc5>(std::move(rom), h.ram_size);
  }
  return std::make_unique<NoMbc>(std::move(rom), h.ram_size);
}

}  // namespace gb

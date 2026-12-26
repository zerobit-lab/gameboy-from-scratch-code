#include "gb/mbc.hpp"

#include <algorithm>
#include <ctime>

#include "gb/cartridge.hpp"

namespace gb {

namespace {

// 切替チップを積んでいない 32KiB カートリッジ。ROM の番地がそのままアドレスに
// 対応し、$A000-$BFFF に RAM があれば、そのまま読み書きする。Tetris がこの
// 種類。
class NoMbc : public Mbc {
 public:
  NoMbc(std::vector<uint8_t> rom, std::size_t ram_size)
      : rom_(std::move(rom)), ram_(ram_size, 0) {}
  uint8_t read(uint16_t addr) const override {
    if (addr < 0x8000)
      return addr < rom_.size() ? rom_[addr] : 0xFF;  // 32KB がそのまま見える
    if (addr >= 0xA000 && addr < 0xC000 && !ram_.empty())
      return ram_[addr - 0xA000];
    return 0xFF;
  }
  void write(uint16_t addr, uint8_t value) override {
    if (addr >= 0xA000 && addr < 0xC000 && !ram_.empty())
      ram_[addr - 0xA000] = value;
  }
  const std::vector<uint8_t>& ram() const override { return ram_; }
  std::vector<uint8_t>& ram() override { return ram_; }

 private:
  std::vector<uint8_t> rom_;
  std::vector<uint8_t> ram_;
};

// MBC の目的は、ROM 用の番地を 32KiB ぶんしか持たない CPU に、それより大きい
// ROM を読ませること。下半分 ($0000-$3FFF) にはバンク 0 をつなぎ、
// 上半分 ($4000-$7FFF) につなぐバンクを切り替える。番号は、ROM の番地への
// 書き込みで受け取る。ROM は書き換えられないので、書き込みを設定に使える。
// MBC5 は、ROM バンクの番号 (9bit) と RAM バンクの番号 (4bit) を、別々の
// レジスタに入れる。番号 0 を書くと、バンク 0 がそのまま見える。
class Mbc5 : public Mbc {
 public:
  Mbc5(std::vector<uint8_t> rom, std::size_t ram_size)
      : rom_(std::move(rom)), ram_(ram_size, 0) {
    rom_banks_ = std::max<std::size_t>(rom_.size() / 0x4000, 2);
    ram_banks_ = ram_.empty() ? 0 : ram_.size() / 0x2000;
  }
  uint8_t read(uint16_t addr) const override {
    if (addr < 0x4000) return rom_[addr];
    if (addr < 0x8000) {
      int bank = bank_ % rom_banks_;
      return rom_[bank * 0x4000 + (addr - 0x4000)];
    }
    if (addr >= 0xA000 && addr < 0xC000 && ram_enable_ && !ram_.empty()) {
      int bank = ram_bank_ % std::max<int>(1, ram_banks_);
      return ram_[bank * 0x2000 + (addr - 0xA000)];
    }
    return 0xFF;
  }
  void write(uint16_t addr, uint8_t value) override {
    if (addr < 0x2000)
      ram_enable_ = (value & 0x0F) == 0x0A;  // 下位 4bit=0xA で RAM 有効
    else if (addr < 0x3000)
      bank_ = (bank_ & 0x100) | value;  // ROM バンクの番号の下位 8bit
    else if (addr < 0x4000)
      bank_ = (bank_ & 0x0FF) | ((value & 1) << 8);  // ROM バンクの番号の bit8
    else if (addr < 0x6000)
      ram_bank_ = value & 0x0F;
    else if (addr >= 0xA000 && addr < 0xC000 && ram_enable_ && !ram_.empty()) {
      int bank = ram_bank_ % std::max<int>(1, ram_banks_);
      ram_[bank * 0x2000 + (addr - 0xA000)] = value;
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

// MBC1 のレジスタは 4 個: $0000-$1FFF RAM の有効化、$2000-$3FFF ROM バンクの
// 下位 5bit、$4000-$5FFF 2bit の値 (ROM バンクの上位か RAM バンク)、
// $6000-$7FFF mode。下位 5bit に 0 を書くと 1 として扱う。mode 1 にすると、
// 下半分につながるバンクも変わる。
class Mbc1 : public Mbc {
 public:
  Mbc1(std::vector<uint8_t> rom, std::size_t ram_size)
      : rom_(std::move(rom)), ram_(ram_size, 0) {
    rom_banks_ = std::max<std::size_t>(rom_.size() / 0x4000, 2);
    ram_banks_ = ram_.empty() ? 0 : ram_.size() / 0x2000;
  }
  uint8_t read(uint16_t addr) const override {
    if (addr < 0x4000) {
      // mode 1 では、下半分につながるバンクも変わる
      int bank = mode_ ? ((bank_hi_ << 5) % rom_banks_) : 0;
      return rom_[bank * 0x4000 + addr];
    }
    if (addr < 0x8000) {
      int lo = bank_lo_ ? bank_lo_ : 1;  // 0 は 1 に読み替える
      int bank = ((bank_hi_ << 5) | lo) % rom_banks_;
      return rom_[bank * 0x4000 + (addr - 0x4000)];
    }
    if (addr >= 0xA000 && addr < 0xC000 && ram_enable_ && !ram_.empty()) {
      int bank = mode_ ? (bank_hi_ % std::max<int>(1, ram_banks_)) : 0;
      return ram_[bank * 0x2000 + (addr - 0xA000)];
    }
    return 0xFF;
  }
  void write(uint16_t addr, uint8_t value) override {
    if (addr < 0x2000)
      ram_enable_ = (value & 0x0F) == 0x0A;  // 下位 4bit=0xA で RAM 有効
    else if (addr < 0x4000)
      bank_lo_ = value & 0x1F;  // ROM バンクの番号の下位 5bit
    else if (addr < 0x6000)
      bank_hi_ = value & 0x03;  // 2bit の値 (ROM の番号の上位か、RAM の番号)
    else if (addr < 0x8000)
      mode_ = value & 0x01;  // 2bit の値を使う範囲を選ぶ
    else if (addr >= 0xA000 && addr < 0xC000 && ram_enable_ && !ram_.empty()) {
      int bank = mode_ ? (bank_hi_ % std::max<int>(1, ram_banks_)) : 0;
      ram_[bank * 0x2000 + (addr - 0xA000)] = value;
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

// MBC2 の RAM はチップの中にあり、512 個 × 4bit しかない。残りの上位 4bit は
// 実機では決まった値にならないので、本書では 1 を返す。レジスタは、番地の
// bit8 で「ROM バンクの番号」と「RAM の有効化」に分かれる。
class Mbc2 : public Mbc {
 public:
  explicit Mbc2(std::vector<uint8_t> rom)
      : rom_(std::move(rom)), ram_(512, 0xFF) {
    rom_banks_ = std::max<std::size_t>(rom_.size() / 0x4000, 2);
  }
  uint8_t read(uint16_t addr) const override {
    if (addr < 0x4000) return rom_[addr];
    if (addr < 0x8000) {
      int bank = bank_ % rom_banks_;
      return rom_[bank * 0x4000 + (addr - 0x4000)];
    }
    // 内蔵 RAM は 1 個が 4bit しかないので、上位 4bit は 1 を返す
    if (addr >= 0xA000 && addr < 0xC000 && ram_enable_)
      return uint8_t(0xF0 | (ram_[(addr - 0xA000) & 0x1FF] & 0x0F));
    return 0xFF;
  }
  void write(uint16_t addr, uint8_t value) override {
    if (addr < 0x4000) {
      if (addr & 0x100)  // 番地の bit8 で、設定する内容が変わる
        bank_ = std::max(1, value & 0x0F);
      else
        ram_enable_ = (value & 0x0F) == 0x0A;
    } else if (addr >= 0xA000 && addr < 0xC000 && ram_enable_) {
      ram_[(addr - 0xA000) & 0x1FF] = value & 0x0F;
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

// MBC3 は、7bit のバンク番号を 1 回で書ける。さらに RTC (時計) を積める。
// RTC の時刻は $A000-$BFFF から読め、$6000-$7FFF へ 00→01 と書いた瞬間の
// 時刻がラッチされる。ポケモン金銀の朝夜はこの仕組み。
class Mbc3 : public Mbc {
 public:
  Mbc3(std::vector<uint8_t> rom, std::size_t ram_size, bool has_rtc)
      : rom_(std::move(rom)), ram_(ram_size, 0), has_rtc_(has_rtc) {
    rom_banks_ = std::max<std::size_t>(rom_.size() / 0x4000, 2);
  }
  uint8_t read(uint16_t addr) const override {
    if (addr < 0x4000) return rom_[addr];
    if (addr < 0x8000) {
      int bank = (bank_ ? bank_ : 1) % rom_banks_;
      return rom_[bank * 0x4000 + (addr - 0x4000)];
    }
    if (addr >= 0xA000 && addr < 0xC000 && ram_enable_) {
      if (ram_select_ <= 3) {
        if (ram_.empty()) return 0xFF;
        std::size_t offset =
            std::size_t(ram_select_) * 0x2000 + (addr - 0xA000);
        return offset < ram_.size() ? ram_[offset] : 0xFF;
      }
      if (has_rtc_ && ram_select_ >= 0x08 && ram_select_ <= 0x0C)
        return rtc_latched_[ram_select_ - 0x08];  // RTC はラッチ値を読む
    }
    return 0xFF;
  }
  void write(uint16_t addr, uint8_t value) override {
    if (addr < 0x2000)
      ram_enable_ = (value & 0x0F) == 0x0A;  // 下位 4bit=0xA で RAM 有効
    else if (addr < 0x4000)
      bank_ = value & 0x7F;  // 7bit の番号 (0 の読み替えは read 側)
    else if (addr < 0x6000)
      ram_select_ = value;
    else if (addr < 0x8000) {
      if (latch_prev_ == 0 && value == 1)
        latch_now();  // 00→01 で現在時刻をラッチ
      latch_prev_ = value;
    } else if (addr >= 0xA000 && addr < 0xC000 && ram_enable_) {
      if (ram_select_ <= 3 && !ram_.empty()) {
        std::size_t offset =
            std::size_t(ram_select_) * 0x2000 + (addr - 0xA000);
        if (offset < ram_.size()) ram_[offset] = value;
      } else if (has_rtc_ && ram_select_ >= 0x08 && ram_select_ <= 0x0C) {
        rtc_[ram_select_ - 0x08] = value;
      }
    }
  }
  const std::vector<uint8_t>& ram() const override { return ram_; }
  std::vector<uint8_t>& ram() override { return ram_; }

 private:
  void latch_now() {
    std::time_t now = std::time(nullptr);
    std::tm* local = std::localtime(&now);  // パソコンの時計の現地時刻
    if (!local) return;
    rtc_[0] = uint8_t(local->tm_sec);
    rtc_[1] = uint8_t(local->tm_min);
    rtc_[2] = uint8_t(local->tm_hour);
    rtc_[3] = uint8_t(local->tm_yday & 0xFF);
    rtc_[4] = uint8_t((local->tm_yday >> 8) & 1);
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

}  // namespace

// ヘッダの種別から実体を作るファクトリ。このあと Bus と CPU は、MBC の種類を
// 区別せずに使える。
std::unique_ptr<Mbc> Mbc::create(const CartHeader& header,
                                 std::vector<uint8_t> rom) {
  switch (header.mbc) {
    case MbcType::None:
      return std::make_unique<NoMbc>(std::move(rom), header.ram_size);
    case MbcType::Mbc1:
      return std::make_unique<Mbc1>(std::move(rom), header.ram_size);
    case MbcType::Mbc2:
      return std::make_unique<Mbc2>(std::move(rom));
    case MbcType::Mbc3:
      return std::make_unique<Mbc3>(std::move(rom), header.ram_size,
                                    header.has_rtc);
    case MbcType::Mbc5:
      return std::make_unique<Mbc5>(std::move(rom), header.ram_size);
  }
  return std::make_unique<NoMbc>(std::move(rom), header.ram_size);
}

}  // namespace gb

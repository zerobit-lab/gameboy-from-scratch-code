#include "gb/mbc.hpp"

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

}  // namespace

// ヘッダの種別から実体を作るファクトリ。このあと Bus と CPU は、MBC の種類を
// 区別せずに使える。
std::unique_ptr<Mbc> Mbc::create(const CartHeader& header,
                                 std::vector<uint8_t> rom) {
  // MBC1/3/5 は第 15 章で実装する。いまはどのカートも NoMbc として扱う。
  return std::make_unique<NoMbc>(std::move(rom), header.ram_size);
}

}  // namespace gb

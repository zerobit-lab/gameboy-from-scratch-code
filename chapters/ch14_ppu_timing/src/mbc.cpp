#include "gb/mbc.hpp"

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

}  // namespace

// ヘッダの種別から実体を作るファクトリ。ここを通り抜けたあとは、Bus も CPU も
// 「どの MBC なのか」を二度と気にしない。
std::unique_ptr<Mbc> Mbc::create(const CartHeader& h,
                                 std::vector<uint8_t> rom) {
  // MBC1/3/5 は第 15 章で実装する。いまはどのカートも NoMbc として扱う。
  return std::make_unique<NoMbc>(std::move(rom), h.ram_size);
}

}  // namespace gb

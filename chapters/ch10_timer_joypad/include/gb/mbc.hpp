#pragma once
#include <cstdint>
#include <memory>
#include <vector>

namespace gb {
struct CartHeader;

// バンク切替チップの抽象。Bus はカートリッジ領域の read/write を
// mbc().read/write へそのまま渡すだけで、相手が MBC1 なのか MBC5 なのかを
// 知らない。この抽象を挟んであるので、第 15 章で 4 種類を足しても Bus は
// 1 行も変わらない。
class Mbc {
 public:
  virtual ~Mbc() = default;
  virtual uint8_t read(uint16_t addr) const = 0;
  virtual void write(uint16_t addr, uint8_t v) = 0;
  virtual const std::vector<uint8_t>& ram() const = 0;
  virtual std::vector<uint8_t>& ram() = 0;
  static std::unique_ptr<Mbc> create(const CartHeader& h,
                                     std::vector<uint8_t> rom);
};

}  // namespace gb

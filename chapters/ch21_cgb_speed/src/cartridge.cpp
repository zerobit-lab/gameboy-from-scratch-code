#include "gb/cartridge.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

#include "gb/mbc.hpp"

namespace gb {

namespace {

// $0149 の値 → 実バイト数 (Pan Docs の表そのまま)。[1] の 2KiB は実在の
// カートが無いので 0 にしてある。[4]=128KiB と [5]=64KiB で大小が逆転して
// いる点に注意。
constexpr uint32_t RAM_TABLE[6] = {0, 0, 0x2000, 0x8000, 0x20000, 0x10000};

// ROM の先頭 0x150 バイトからヘッダを読み取る。小さすぎるファイルを掴んだら
// ここで例外にしておくと、後の章で変な番地を読んで悩まずに済む。
CartHeader parse_header(const std::vector<uint8_t>& rom) {
  if (rom.size() < 0x150) throw std::runtime_error("ROM too small");
  CartHeader h{};
  h.title.assign(reinterpret_cast<const char*>(&rom[0x134]), 16);  // $0134-0143
  // 末尾の NUL・制御文字と、CGB フラグ (0x80/0xC0) のような 0x80 以上の値を
  // 刈る。char は環境によって符号付きにも符号なしにもなるので、uint8_t に
  // 直してから比べる。
  while (!h.title.empty()) {
    uint8_t c = uint8_t(h.title.back());
    if (c >= 0x20 && c < 0x80) break;
    h.title.pop_back();
  }

  // $0147 の 1 バイトが「載っているチップの組み合わせ」を表す。同じ MBC でも
  // 電池やタイマの有無で番号が分かれるので、Pan Docs の表をそのまま写して
  // 分解する。電池の有無はセーブデータを残すかどうかに効いてくる。
  uint8_t type = rom[0x147];  // カートリッジ種別
  switch (type) {
    case 0x00:
      h.mbc = MbcType::None;
      break;
    case 0x08:
      h.mbc = MbcType::None;
      break;
    case 0x09:
      h.mbc = MbcType::None;
      h.has_battery = true;
      break;
    case 0x01:
      h.mbc = MbcType::Mbc1;
      break;
    case 0x02:
      h.mbc = MbcType::Mbc1;
      break;
    case 0x03:
      h.mbc = MbcType::Mbc1;
      h.has_battery = true;
      break;
    case 0x05:
      h.mbc = MbcType::Mbc2;
      break;
    case 0x06:
      h.mbc = MbcType::Mbc2;
      h.has_battery = true;
      break;
    case 0x0F:
      h.mbc = MbcType::Mbc3;
      h.has_battery = true;
      h.has_rtc = true;
      break;
    case 0x10:
      h.mbc = MbcType::Mbc3;
      h.has_battery = true;
      h.has_rtc = true;
      break;
    case 0x11:
      h.mbc = MbcType::Mbc3;
      break;
    case 0x12:
      h.mbc = MbcType::Mbc3;
      break;
    case 0x13:
      h.mbc = MbcType::Mbc3;
      h.has_battery = true;
      break;
    case 0x19:
      h.mbc = MbcType::Mbc5;
      break;
    case 0x1A:
      h.mbc = MbcType::Mbc5;
      break;
    case 0x1B:
      h.mbc = MbcType::Mbc5;
      h.has_battery = true;
      break;
    case 0x1C:
      h.mbc = MbcType::Mbc5;
      break;
    case 0x1D:
      h.mbc = MbcType::Mbc5;
      break;
    case 0x1E:
      h.mbc = MbcType::Mbc5;
      h.has_battery = true;
      break;
    default:
      std::fprintf(stderr, "Unknown cart type 0x%02X, treating as MBC1\n",
                   type);
      h.mbc = MbcType::Mbc1;
      break;
  }

  h.rom_size = uint32_t(32 * 1024) << rom[0x148];  // 32KB << n
  uint8_t r = rom[0x149];  // RAM サイズコード（0-5）
  h.ram_size = (r < 6) ? RAM_TABLE[r] : 0;
  if (h.mbc == MbcType::Mbc2) h.ram_size = 512;  // MBC2 は内蔵 512×4bit
  h.cgb_flag = rom[0x143];
  return h;
}

}  // namespace

Cartridge::Cartridge() = default;
Cartridge::Cartridge(Cartridge&&) noexcept = default;
Cartridge& Cartridge::operator=(Cartridge&&) noexcept = default;
Cartridge::~Cartridge() = default;

Cartridge Cartridge::load_from_file(const std::string& path) {
  std::ifstream f(path, std::ios::binary |
                            std::ios::ate);  // ate: 末尾から開いてサイズを得る
  if (!f) throw std::runtime_error("cannot open ROM: " + path);
  std::streamsize sz = f.tellg();
  f.seekg(0);
  std::vector<uint8_t> rom(static_cast<size_t>(sz));
  f.read(reinterpret_cast<char*>(rom.data()), sz);
  return from_bytes(std::move(rom));
}

// 「ヘッダを解析 → ROM を保持 → 対応する MBC を作る」の 3 手。ファイルを介さず
// バイト列から組み立てる口を分けてあるので、テストから直接呼べる。
Cartridge Cartridge::from_bytes(std::vector<uint8_t> rom) {
  Cartridge c;
  c.header_ = parse_header(rom);
  c.rom_ = std::move(rom);
  c.mbc_ = Mbc::create(c.header_, c.rom_);
  return c;
}

}  // namespace gb

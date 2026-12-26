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

// ROM の先頭 0x150 バイトからヘッダを読み取る。ファイルが小さすぎるときは、
// ここで例外にする。後の章で範囲外の番地を読んでから気付くより、
// 原因が分かりやすい。
CartHeader parse_header(const std::vector<uint8_t>& rom) {
  if (rom.size() < 0x150) throw std::runtime_error("ROM too small");
  CartHeader header{};
  header.title.assign(reinterpret_cast<const char*>(&rom[0x134]),
                      16);  // $0134-0143
  // 末尾の NUL・制御文字と、CGB フラグ (0x80/0xC0) のような 0x80 以上の値を
  // 取り除く。char は環境によって符号付きにも符号なしにもなるので、uint8_t に
  // 直してから比べる。
  while (!header.title.empty()) {
    uint8_t last = uint8_t(header.title.back());
    if (last >= 0x20 && last < 0x80) break;
    header.title.pop_back();
  }

  // $0147 の 1 バイトが「載っているチップの組み合わせ」を表す。同じ MBC でも
  // 電池やタイマの有無で番号が分かれるので、Pan Docs の表をそのまま写して
  // 分解する。電池の有無で、セーブデータを残すかどうかが決まる。
  uint8_t type = rom[0x147];  // カートリッジ種別
  switch (type) {
    case 0x00:
      header.mbc = MbcType::None;
      break;
    case 0x08:
      header.mbc = MbcType::None;
      break;
    case 0x09:
      header.mbc = MbcType::None;
      header.has_battery = true;
      break;
    case 0x01:
      header.mbc = MbcType::Mbc1;
      break;
    case 0x02:
      header.mbc = MbcType::Mbc1;
      break;
    case 0x03:
      header.mbc = MbcType::Mbc1;
      header.has_battery = true;
      break;
    case 0x05:
      header.mbc = MbcType::Mbc2;
      break;
    case 0x06:
      header.mbc = MbcType::Mbc2;
      header.has_battery = true;
      break;
    case 0x0F:
      header.mbc = MbcType::Mbc3;
      header.has_battery = true;
      header.has_rtc = true;
      break;
    case 0x10:
      header.mbc = MbcType::Mbc3;
      header.has_battery = true;
      header.has_rtc = true;
      break;
    case 0x11:
      header.mbc = MbcType::Mbc3;
      break;
    case 0x12:
      header.mbc = MbcType::Mbc3;
      break;
    case 0x13:
      header.mbc = MbcType::Mbc3;
      header.has_battery = true;
      break;
    case 0x19:
      header.mbc = MbcType::Mbc5;
      break;
    case 0x1A:
      header.mbc = MbcType::Mbc5;
      break;
    case 0x1B:
      header.mbc = MbcType::Mbc5;
      header.has_battery = true;
      break;
    case 0x1C:
      header.mbc = MbcType::Mbc5;
      break;
    case 0x1D:
      header.mbc = MbcType::Mbc5;
      break;
    case 0x1E:
      header.mbc = MbcType::Mbc5;
      header.has_battery = true;
      break;
    default:
      std::fprintf(stderr, "Unknown cart type 0x%02X, treating as MBC1\n",
                   type);
      header.mbc = MbcType::Mbc1;
      break;
  }

  header.rom_size = uint32_t(32 * 1024) << rom[0x148];  // 32KB << n
  uint8_t ram_code = rom[0x149];  // RAM サイズコード（0-5）
  header.ram_size = (ram_code < 6) ? RAM_TABLE[ram_code] : 0;
  if (header.mbc == MbcType::Mbc2)
    header.ram_size = 512;  // MBC2 は内蔵 512×4bit
  header.cgb_flag = rom[0x143];
  return header;
}

}  // namespace

Cartridge::Cartridge() = default;
Cartridge::Cartridge(Cartridge&&) noexcept = default;
Cartridge& Cartridge::operator=(Cartridge&&) noexcept = default;
Cartridge::~Cartridge() = default;

Cartridge Cartridge::load_from_file(const std::string& path) {
  std::ifstream file(
      path,
      std::ios::binary | std::ios::ate);  // ate: 末尾から開いてサイズを得る
  if (!file) throw std::runtime_error("cannot open ROM: " + path);
  std::streamsize size = file.tellg();
  file.seekg(0);
  std::vector<uint8_t> rom(static_cast<size_t>(size));
  file.read(reinterpret_cast<char*>(rom.data()), size);
  return from_bytes(std::move(rom));
}

// 「ヘッダを解析 → ROM を保持 → 対応する MBC を作る」の 3 つを行う。ファイルを
// 介さずバイト列から組み立てる関数を分けてあるので、テストから直接呼べる。
Cartridge Cartridge::from_bytes(std::vector<uint8_t> rom) {
  Cartridge cart;
  cart.header_ = parse_header(rom);
  // ROM の領域 ($0000-$7FFF) より小さいファイルは、足りない分を 0xFF で
  // 埋める。埋めないと、配列の外を読んでしまう。
  if (rom.size() < 0x8000) rom.resize(0x8000, 0xFF);
  cart.rom_ = std::move(rom);
  cart.mbc_ = Mbc::create(cart.header_, cart.rom_);
  return cart;
}

}  // namespace gb

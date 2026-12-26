// tools/romdump.cpp — カートリッジヘッダを表示する動作確認ツール（第 2 章）
#include <cstdio>
#include <exception>

#include "gb/cartridge.hpp"

int main(int argc, char** argv) {
  if (argc < 2) {
    std::printf("usage: romdump <rom.gb>\n");
    return 1;
  }
  gb::Cartridge cart;
  try {
    cart = gb::Cartridge::load_from_file(argv[1]);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "load failed: %s\n", e.what());
    return 1;
  }
  const auto& header = cart.header();

  // 並び順は MbcType の宣言順と一致させること (int にキャストして引くため)。
  static const char* mbc_name[] = {"None", "MBC1", "MBC2", "MBC3", "MBC5"};
  std::printf("Title       : %s\n", header.title.c_str());
  std::printf("MBC         : %s\n", mbc_name[int(header.mbc)]);
  std::printf("ROM size    : %u KiB\n", header.rom_size / 1024);
  std::printf("RAM size    : %u KiB\n", header.ram_size / 1024);
  std::printf("Battery     : %s\n", header.has_battery ? "yes" : "no");
  std::printf("RTC         : %s\n", header.has_rtc ? "yes" : "no");
  return 0;
}

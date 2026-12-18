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
  const auto& h = cart.header();

  // 並び順は MbcType の宣言順と一致させること (int にキャストして引くため)。
  static const char* mbc_name[] = {"None", "MBC1", "MBC2", "MBC3", "MBC5"};
  std::printf("Title       : %s\n", h.title.c_str());
  std::printf("MBC         : %s\n", mbc_name[int(h.mbc)]);
  std::printf("ROM size    : %u KiB\n", h.rom_size / 1024);
  std::printf("RAM size    : %u KiB\n", h.ram_size / 1024);
  std::printf("Battery     : %s\n", h.has_battery ? "yes" : "no");
  std::printf("RTC         : %s\n", h.has_rtc ? "yes" : "no");
  return 0;
}

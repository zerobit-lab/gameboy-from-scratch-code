#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace gb {

// カートリッジは「ROM チップ + (あれば) セーブ用 RAM + バンク切替チップ」の
// 組み合わせ。どの切替チップが載っているかは ROM の $0147 に書いてあるので、
// それをこの enum に写し取る (中身の実装は第 15 章)。
enum class MbcType { None, Mbc1, Mbc2, Mbc3, Mbc5 };

// ROM の $0100-$014F に埋め込まれたヘッダから、エミュレータが必要とするぶんを
// 抜き出したもの。.gb ファイルは生バイナリで独自ヘッダを持たないので、この
// 情報は「ROM の中身の一部」として最初から焼き込まれている。
struct CartHeader {
  std::string title;
  MbcType mbc = MbcType::None;
  uint32_t rom_size = 0;
  uint32_t ram_size = 0;
  bool has_battery = false;
  bool has_rtc = false;
  uint8_t cgb_flag = 0;  // $0143: bit7=CGB対応, 0xC0=CGB専用
};

class Mbc;

// ROM 全体・解析済みヘッダ・MBC の実体をまとめて持つクラス。unique_ptr<Mbc> を
// 持つのでコピー禁止・ムーブ可。しかも Mbc はここでは前方宣言だけなので、
// コンストラクタ / デストラクタの定義は .cpp 側に置く必要がある (= default でも
// ヘッダに書くと不完全型エラーになる)。続く 5 行はそのための定型。
class Cartridge {
 public:
  Cartridge();
  Cartridge(Cartridge&&) noexcept;
  Cartridge& operator=(Cartridge&&) noexcept;
  Cartridge(const Cartridge&) = delete;
  Cartridge& operator=(const Cartridge&) = delete;
  ~Cartridge();

  static Cartridge load_from_file(const std::string& path);
  static Cartridge from_bytes(std::vector<uint8_t> rom);

  const CartHeader& header() const { return header_; }
  const std::vector<uint8_t>& rom() const { return rom_; }
  Mbc& mbc() { return *mbc_; }
  const Mbc& mbc() const { return *mbc_; }

 private:
  CartHeader header_{};
  std::vector<uint8_t> rom_;
  std::unique_ptr<Mbc> mbc_;
};

}  // namespace gb

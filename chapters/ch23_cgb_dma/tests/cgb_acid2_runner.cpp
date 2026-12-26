// tests/cgb_acid2_runner.cpp
//
// cgb-acid2 (mattcurrie) を使った CGB の描画の回帰テストランナー。
// 作りは acid2_runner.cpp と同じで、比べるものだけが違う。CGB の画面は
// 4 階調に収まらないので、color_id ではなく色 (RGB) をそのまま比べる。
//
// 参照データ tests/data/cgb-acid2-ref.bin は、cgb-acid2 リポジトリの公式
// 参照画像 img/reference.png (160x144) を、左上から順に R・G・B 各 1 バイトで
// 並べたもの。
//
// 終了コード:
//   0 = PASS / 1 = 不一致(FAIL) / それ以外 = ロード or 参照エラー
//
// 使い方:
//   ./cgb_acid2_runner path/to/cgb-acid2.gbc path/to/cgb-acid2-ref.bin
#include <cstdint>
#include <cstdio>
#include <exception>
#include <fstream>
#include <vector>

#include "gb/cartridge.hpp"
#include "gb/system.hpp"

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s <cgb-acid2.gbc> <cgb-acid2-ref.bin>\n",
                 argv[0]);
    return 3;
  }

  constexpr int W = 160, H = 144, N = W * H;

  std::vector<unsigned char> ref(N * 3);
  std::ifstream file(argv[2], std::ios::binary);
  if (!file.read(reinterpret_cast<char*>(ref.data()), N * 3)) {
    std::fprintf(stderr, "reference read failed: %s\n", argv[2]);
    return 3;
  }

  gb::Cartridge cart;
  try {
    cart = gb::Cartridge::load_from_file(argv[1]);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "load failed: %s\n", e.what());
    return 3;
  }

  gb::System sys(std::move(cart));
  for (int i = 0; i < 200; ++i) sys.run_one_frame();

  const uint32_t* fb = sys.framebuffer();
  int mismatch = 0, first = -1;
  for (int i = 0; i < N; ++i) {
    uint32_t want = 0xFF000000u | (uint32_t(ref[i * 3]) << 16) |
                    (uint32_t(ref[i * 3 + 1]) << 8) | ref[i * 3 + 2];
    if (fb[i] != want) {
      if (mismatch == 0) first = i;
      ++mismatch;
    }
  }

  if (mismatch > 0) {
    std::printf("cgb-acid2: FAIL (%d/%d pixels differ; first at x=%d y=%d)\n",
                mismatch, N, first % W, first / W);
    return 1;
  }
  std::printf("cgb-acid2: PASS (%d/%d pixels match reference)\n", N, N);
  return 0;
}

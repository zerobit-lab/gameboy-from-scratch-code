#pragma once
#include <cstdint>
#include <vector>

namespace gb {

// APU は独立した 4 つの音源 (矩形波 × 2・波形メモリ・ノイズ) の集まり。どれも、
// タイマが 0 になるたびに波形を 1 段階進め、その速さで音の高さが決まる。
// フレームシーケンサ (512Hz) は、それより遅い周期で「音を止める / 音量を変える
// / 周波数を変える」処理を呼ぶ。最後にミキサで左右に振り分けて、1 サンプルを
// 作る。
class Apu {
 public:
  void reset();
  void step(int cycles);
  uint8_t read(uint16_t addr);
  void write(uint16_t addr, uint8_t value);

  // 溜まったサンプルを取り出す。frames は L+R ペアの数
  int pull_samples(int16_t* out, int frames);

 private:
  // 4.19MHz で動く音源を 48kHz の音声に変換する。約 87.4 サイクルごとに 1 回、
  // そのときの値を取り出して 1 サンプルにする。
  static constexpr int SAMPLE_RATE = 48000;
  static constexpr int CPU_HZ = 4194304;

  // 矩形波チャンネル。duty で波形の形 (音色)、freq で高さ、vol とエンベロープ
  // で音量の変化、length で長さを決める。sweep は Ch1 だけが持つ機能で、
  // 発音中に周波数を自動で上下させる (ジャンプ音やレーザー音に使う)。
  struct Pulse {
    bool enabled = false;
    bool dac = false;
    int duty = 0, duty_step = 0;
    int length = 0;
    bool length_enable = false;
    int freq = 0;
    int timer = 0;
    int vol = 0;
    int init_vol = 0;
    int env_period = 0, env_timer = 0, env_dir = 0;
    int out = 0;
    // sweep (Ch1 only)
    int sweep_period = 0, sweep_shift = 0, sweep_dir = 0;
    int sweep_timer = 0;
    bool sweep_on = false;
    int shadow_freq = 0;
  };
  // 波形メモリチャンネル。$FF30-$FF3F の 16 バイトに 4bit × 32 サンプルの好きな
  // 波形を書いておくと、それを繰り返し再生する。矩形波では出せない音色や、
  // 短いドラム音を鳴らすのに使われる。
  struct Wave {
    bool enabled = false, dac = false;
    int length = 0;
    bool length_enable = false;
    int freq = 0;
    int timer = 0;
    int level = 0;
    int index = 0;
    uint8_t ram[16] = {};
    int out = 0;
  };
  // ノイズチャンネル。LFSR (線形帰還シフトレジスタ) が擬似乱数のビット列を
  // 出力し、その 0/1 をそのまま音にする。爆発音や足音、ドラムに使う。
  struct Noise {
    bool enabled = false, dac = false;
    int length = 0;
    bool length_enable = false;
    int vol = 0, init_vol = 0;
    int env_period = 0, env_timer = 0, env_dir = 0;
    int shift = 0, divisor = 0;
    bool width_7 = false;
    int timer = 0;
    uint16_t lfsr = 0x7FFF;
    int out = 0;
  };

  Pulse ch1_{}, ch2_{};
  Wave ch3_{};
  Noise ch4_{};

  bool power_ = true;
  // NR50=左右の音量, NR51=各 ch の出力先。初期値はブート ROM が残す値
  uint8_t nr50_ = 0x77, nr51_ = 0xF3;

  // フレームシーケンサの周期 8192 は 4194304 / 512、つまり 512Hz。
  // frame_step_ は 0-7 を繰り返し、偶数ステップで長さ (256Hz)、2 と 6 で
  // スイープ (128Hz)、7 でエンベロープ (64Hz) を進める。1 つのカウンタから
  // 3 つの速さを作る。
  int frame_step_ = 0;
  int frame_timer_ = 8192;
  int sample_phase_ = 0;  // CPU_HZ に達したら 1 サンプル作る

  std::vector<int16_t> queue_;

  void tick_pulse(Pulse& pulse);
  void tick_wave(Wave& wave);
  void tick_noise(Noise& noise);
  void length_step_pulse(Pulse& pulse);
  void length_step_wave(Wave& wave);
  void length_step_noise(Noise& noise);
  void envelope_step_pulse(Pulse& pulse);
  void envelope_step_noise(Noise& noise);
  void sweep_step();
  int sweep_calc();
  void trigger_pulse(Pulse& pulse);
  void trigger_wave(Wave& wave);
  void trigger_noise(Noise& noise);
  void frame_step();
  void emit_sample();
};

}  // namespace gb

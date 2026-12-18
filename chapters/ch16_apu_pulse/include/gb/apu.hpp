#pragma once
#include <cstdint>
#include <vector>

namespace gb {

// APU は独立した 4 つの音源 (矩形波 × 2・波形メモリ・ノイズ) の集まり。どれも
// 作りは同じで、「タイマが 0 になるたび波形を 1 歩進める」のが音の高さ、
// そこへ 512Hz のフレームシーケンサが「音を止める / 音量を動かす / 周波数を
// 動かす」を間引いて重ねる。ミキサで左右に振り分ければ 1 サンプルが出来る。
class Apu {
 public:
  void reset();
  void step(int t);
  uint8_t read(uint16_t a);
  void write(uint16_t a, uint8_t v);

  // SDL からポップ、frames は L+R ペアの数
  int pull_samples(int16_t* out, int frames);

 private:
  // 4.19MHz で動く音源を 48kHz の音声に落とす。cycles_per_sample_ サイクルごと
  // に 1 回スナップショットを取る、という素朴な間引きで足りる。
  static constexpr int SAMPLE_RATE = 48000;
  static constexpr int CPU_HZ = 4194304;

  // 矩形波チャンネル。duty で波形の形 (音色)、freq で高さ、vol とエンベロープ
  // で音量の変化、length で長さを決める。sweep は Ch1 だけが持つ機能で、
  // 発音中に周波数を自動で上下させる (ジャンプ音やレーザー音の正体)。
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

  Pulse ch1_{}, ch2_{};

  bool power_ = true;
  uint8_t nr50_ = 0, nr51_ = 0;  // NR50=左右の音量, NR51=各 ch の出力先

  // フレームシーケンサの周期 8192 は 4194304 / 512、つまり 512Hz。frame_step_
  // は 0-7 を巡り、偶数ステップで長さ (256Hz)、2 と 6 でスイープ (128Hz)、
  // 7 でエンベロープ (64Hz) を動かす。1 本のカウンタから 3 つの速さを作る。
  int frame_step_ = 0;
  int frame_timer_ = 8192;
  int sample_timer_ = 0;
  int cycles_per_sample_ = CPU_HZ / SAMPLE_RATE;

  std::vector<int16_t> queue_;

  void tick_pulse(Pulse& p);
  void length_step_pulse(Pulse& p);
  void envelope_step_pulse(Pulse& p);
  void sweep_step();
  int sweep_calc();
  void trigger_pulse(Pulse& p);
  void frame_step();
  void emit_sample();
};

}  // namespace gb

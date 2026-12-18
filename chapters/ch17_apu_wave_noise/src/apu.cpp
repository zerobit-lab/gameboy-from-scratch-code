#include "gb/apu.hpp"

#include <algorithm>
#include <cstring>

namespace gb {

namespace {

// 矩形波は 8 ステップを 1 周期として、この表の 0/1 を順に出すだけ。1 の割合
// (デューティ比) が音色を決める。12.5% は細く鋭い音、50% は太い音になる。
constexpr uint8_t DUTY_TABLE[4][8] = {
    // デューティ比 12.5/25/50/75%
    {0, 0, 0, 0, 0, 0, 0, 1},
    {1, 0, 0, 0, 0, 0, 0, 1},
    {1, 0, 0, 0, 0, 1, 1, 1},
    {0, 1, 1, 1, 1, 1, 1, 0},
};
// 波形チャンネルの音量は掛け算ではなく右シフトで作る (0=無音 / 1=100% /
// 2=50% / 3=25%)。ノイズのタイマ分周も同じく表引きで、掛け算を持たない
// ハードらしい割り切り。
constexpr int WAVE_SHIFT[4] = {4, 0, 1, 2};
constexpr int NOISE_DIV[8] = {8, 16, 32, 48, 64, 80, 96, 112};

}  // namespace

void Apu::reset() { *this = Apu{}; }

// 音の高さを作る部分。タイマが 0 になるたび波形を 1 歩進めるので、周期が短い
// ほど高い音になる。レジスタの freq は周波数そのものではなく「2048 から引く
// 値」で、2048 に近いほど周期が短く高い音になる、という逆向きの数え方をする。
void Apu::tick_pulse(Pulse& p) {
  if (--p.timer <= 0) {
    p.timer = (2048 - p.freq) * 4;  // 周期 = (2048-freq)×4 T-cycle
    p.duty_step = (p.duty_step + 1) & 7;
  }
  bool on = DUTY_TABLE[p.duty][p.duty_step] && p.enabled && p.dac;
  p.out = on ? p.vol : 0;
}

void Apu::tick_wave(Wave& w) {
  if (--w.timer <= 0) {
    w.timer = (2048 - w.freq) * 2;  // 矩形波の半分の周期
    w.index = (w.index + 1) & 31;
  }
  int sample = w.ram[w.index >> 1];
  sample = (w.index & 1) ? (sample & 0x0F)
                         : (sample >> 4);  // 1 バイトに 2 サンプル (上位が先)
  w.out = (w.enabled && w.dac && w.level) ? (sample >> WAVE_SHIFT[w.level])
                                          : 0;  // 音量は右シフト (乗算ではない)
}

// LFSR は「下位 2bit の XOR を上へ押し戻しながら右へずらす」だけで、周期の
// 長い擬似乱数列になる。15bit モードはザーッという白いノイズ、7bit モードは
// 周期が短いので金属的な音色に聞こえる。
void Apu::tick_noise(Noise& n) {
  if (--n.timer <= 0) {
    n.timer = NOISE_DIV[n.divisor] << n.shift;
    int x = (n.lfsr ^ (n.lfsr >> 1)) & 1;  // bit0 xor bit1 を bit14 へ戻す
    n.lfsr = uint16_t((n.lfsr >> 1) | (x << 14));
    if (n.width_7) {  // 7bit モードは bit6 にも書く (金属音)
      n.lfsr &= ~uint16_t(0x40);
      n.lfsr |= uint16_t(x << 6);
    }
  }
  bool on = ((~n.lfsr) & 1) && n.enabled && n.dac;  // 出力は LFSR bit0 の反転
  n.out = on ? n.vol : 0;
}

// 長さカウンタ: 音符の長さを担当する。length_enable が立っているときだけ
// 減っていき、0 になるとチャンネルが自分で止まる。CPU が止めに来なくていい。
void Apu::length_step_pulse(Pulse& p) {
  if (p.length_enable && p.length > 0 && --p.length == 0) p.enabled = false;
}
void Apu::length_step_wave(Wave& w) {
  if (w.length_enable && w.length > 0 && --w.length == 0) w.enabled = false;
}
void Apu::length_step_noise(Noise& n) {
  if (n.length_enable && n.length > 0 && --n.length == 0) n.enabled = false;
}

// エンベロープ: 音量を一定間隔で ±1 する。減らす向きなら鳴らした直後から音量が
// 下がっていき、増やす向きならフェードインになる。0-15 の範囲を出たら止まる。
void Apu::envelope_step_pulse(Pulse& p) {
  if (p.env_period == 0) return;
  if (--p.env_timer > 0) return;
  p.env_timer = p.env_period;
  int nv = p.vol + p.env_dir;
  if (nv >= 0 && nv <= 15) p.vol = nv;
}
void Apu::envelope_step_noise(Noise& n) {
  if (n.env_period == 0) return;
  if (--n.env_timer > 0) return;
  n.env_timer = n.env_period;
  int nv = n.vol + n.env_dir;
  if (nv >= 0 && nv <= 15) n.vol = nv;
}

// スイープ: 発音中に周波数そのものを動かす Ch1 専用の機能。現在値を右シフト
// した量を足し引きするので、音程が指数的に上下する。計算結果が 2047 を超えた
// らチャンネルを止める、というのも仕様のうち。
int Apu::sweep_calc() {
  int diff = ch1_.shadow_freq >> ch1_.sweep_shift;
  int newf =
      (ch1_.sweep_dir < 0) ? ch1_.shadow_freq - diff : ch1_.shadow_freq + diff;
  if (newf > 2047) ch1_.enabled = false;  // オーバーフローでチャンネル停止
  return newf;
}
void Apu::sweep_step() {
  if (--ch1_.sweep_timer > 0) return;
  ch1_.sweep_timer = ch1_.sweep_period ? ch1_.sweep_period : 8;
  if (!ch1_.sweep_on || ch1_.sweep_period == 0) return;
  int newf = sweep_calc();
  if (newf <= 2047 && ch1_.sweep_shift) {
    ch1_.shadow_freq = newf;
    ch1_.freq = newf;
    sweep_calc();  // overflow check 2 回目
  }
}

// トリガ: 各チャンネルの NRx4 の bit7 に 1 を書くと「今から鳴らせ」の合図に
// なる。タイマ・音量・長さを初期状態へ戻して発音を開始する。曲の 1 音 1 音が
// この書き込みで始まる。
void Apu::trigger_pulse(Pulse& p) {
  p.enabled = p.dac;
  if (p.length == 0) p.length = 64;
  p.timer = (2048 - p.freq) * 4;  // 周期 = (2048-freq)×4 T-cycle
  p.env_timer = p.env_period;
  p.vol = p.init_vol;
}
void Apu::trigger_wave(Wave& w) {
  w.enabled = w.dac;
  if (w.length == 0) w.length = 256;
  w.timer = (2048 - w.freq) * 2;  // 矩形波の半分の周期
  w.index = 0;
}
void Apu::trigger_noise(Noise& n) {
  n.enabled = n.dac;
  if (n.length == 0) n.length = 64;
  n.timer = NOISE_DIV[n.divisor] << n.shift;
  n.env_timer = n.env_period;
  n.vol = n.init_vol;
  n.lfsr = 0x7FFF;  // LFSR は全ビット 1 で初期化
}

// フレームシーケンサ: 512Hz で 8 ステップを巡回し、そこから 3 つの遅い処理を
// 間引いて呼ぶ。長さは 256Hz (2 回に 1 回)、スイープは 128Hz (8 回に 2 回)、
// エンベロープは 64Hz (8 回に 1 回)。1 本のカウンタから 3 種類の速さを作る、
// タイマの is_selected_bit_set と同じ発想。
void Apu::frame_step() {
  if (frame_step_ % 2 == 0) {  // 長さは 256Hz (偶数ステップ)
    length_step_pulse(ch1_);
    length_step_pulse(ch2_);
    length_step_wave(ch3_);
    length_step_noise(ch4_);
  }
  if (frame_step_ == 2 || frame_step_ == 6) sweep_step();  // スイープは 128Hz
  if (frame_step_ == 7) {  // エンベロープは 64Hz
    envelope_step_pulse(ch1_);
    envelope_step_pulse(ch2_);
    envelope_step_noise(ch4_);
  }
  frame_step_ = (frame_step_ + 1) & 7;
}

// ミキサ: 4ch の出力を左右へ振り分けて 1 サンプルにする。NR51 がどのチャンネル
// をどちらのスピーカーへ出すかのスイッチ、NR50 が左右それぞれのマスター音量。
// 各 ch は 0-15 なので、4ch 足すと 0-60。その真ん中の 30 を引いて -30〜+30
// にそろえ、int16 の範囲に上下対称に収める。
void Apu::emit_sample() {
  int chs[4] = {ch1_.out, ch2_.out, ch3_.out, ch4_.out};
  int l = 0, r = 0;
  for (int i = 0; i < 4; ++i) {
    if (nr51_ & (1 << (i + 4))) l += chs[i];
    if (nr51_ & (1 << i)) r += chs[i];
  }
  int vl = ((nr50_ >> 4) & 7) + 1;
  int vr = (nr50_ & 7) + 1;
  int sl = (l - 30) * vl * 70;
  int sr = (r - 30) * vr * 70;
  if (sl > 32767) sl = 32767;
  if (sl < -32768) sl = -32768;
  if (sr > 32767) sr = 32767;
  if (sr < -32768) sr = -32768;
  queue_.push_back(int16_t(sl));
  queue_.push_back(int16_t(sr));
}

void Apu::step(int t) {
  while (t-- > 0) {
    if (power_) {
      tick_pulse(ch1_);
      tick_pulse(ch2_);
      tick_wave(ch3_);
      tick_noise(ch4_);
      if (--frame_timer_ <= 0) {
        frame_timer_ = 8192;  // 512Hz (4194304 / 8192)
        frame_step();
      }
    }
    if (--sample_timer_ <= 0) {
      sample_timer_ = cycles_per_sample_;
      emit_sample();
    }
  }
}

// main のループから 1 フレームごとに呼ばれ、溜まっているサンプルを持っていく。
// 生成側 (エミュレータの進行) と消費側 (サウンドカード) の速さの差は、この
// キューの長さが吸収する。
int Apu::pull_samples(int16_t* out, int frames) {
  int n = std::min<int>(frames * 2, int(queue_.size()));
  std::copy_n(queue_.begin(), n, out);
  queue_.erase(queue_.begin(), queue_.begin() + n);
  return n / 2;
}

uint8_t Apu::read(uint16_t a) {
  if (a >= 0xFF30 && a < 0xFF40) return ch3_.ram[a - 0xFF30];
  switch (a) {
    case 0xFF24:
      return nr50_;
    case 0xFF25:
      return nr51_;
    case 0xFF26: {
      uint8_t v = power_ ? 0x80 : 0x00;
      if (ch1_.enabled) v |= 0x01;
      if (ch2_.enabled) v |= 0x02;
      if (ch3_.enabled) v |= 0x04;
      if (ch4_.enabled) v |= 0x08;
      return uint8_t(v | 0x70);
    }
  }
  return 0xFF;
}

void Apu::write(uint16_t a, uint8_t v) {
  if (a >= 0xFF30 && a < 0xFF40) {
    ch3_.ram[a - 0xFF30] = v;
    return;
  }
  // NR52 bit7 は APU 全体の電源。切るとレジスタが全部 0 に戻る——が、波形 RAM
  // だけは内容が保たれる。ここを取り違えると、電源を入れ直したゲームの波形音
  // が無音になる。
  if (a == 0xFF26) {
    bool np = v & 0x80;
    if (!np && power_) {
      // power off: clear regs (but keep wave RAM)
      ch1_ = Pulse{};
      ch2_ = Pulse{};
      ch3_.enabled = ch3_.dac = false;
      ch3_.length = 0;
      ch3_.length_enable = false;
      ch3_.freq = 0;
      ch3_.timer = 0;
      ch3_.level = 0;
      ch3_.index = 0;
      ch4_ = Noise{};
      nr50_ = 0;
      nr51_ = 0;
    }
    power_ = np;
    return;
  }
  if (!power_) return;

  auto pulse_write = [&](Pulse& p, int reg, bool is_ch1) {
    switch (reg) {
      case 0:  // NR10 (ch1 のみ): sweep
        if (is_ch1) {
          p.sweep_period = (v >> 4) & 7;
          p.sweep_dir = (v & 0x08) ? -1 : +1;
          p.sweep_shift = v & 0x07;
        }
        break;
      case 1:
        p.duty = (v >> 6) & 3;
        p.length = 64 - (v & 0x3F);
        break;
      case 2:
        p.dac = (v & 0xF8) != 0;
        p.init_vol = v >> 4;
        p.env_dir = (v & 0x08) ? +1 : -1;
        p.env_period = v & 7;
        if (!p.dac) p.enabled = false;
        break;
      case 3:
        p.freq = (p.freq & 0x700) | v;
        break;
      case 4:
        p.freq = (p.freq & 0xFF) | ((v & 7) << 8);
        p.length_enable = v & 0x40;
        if (v & 0x80) {
          trigger_pulse(p);
          if (is_ch1) {
            p.shadow_freq = p.freq;
            p.sweep_timer = p.sweep_period ? p.sweep_period : 8;
            p.sweep_on = (p.sweep_period || p.sweep_shift);
            if (p.sweep_shift) sweep_calc();
          }
        }
        break;
    }
  };

  if (a >= 0xFF10 && a <= 0xFF14) {
    pulse_write(ch1_, a - 0xFF10, true);
    return;
  }
  if (a >= 0xFF15 && a <= 0xFF19) {
    pulse_write(ch2_, a - 0xFF15, false);
    return;
  }  // ch2 は sweep なし

  switch (a) {
    case 0xFF1A:
      ch3_.dac = (v & 0x80) != 0;
      if (!ch3_.dac) ch3_.enabled = false;
      break;
    case 0xFF1B:
      ch3_.length = 256 - v;
      break;
    case 0xFF1C:
      ch3_.level = (v >> 5) & 3;
      break;
    case 0xFF1D:
      ch3_.freq = (ch3_.freq & 0x700) | v;
      break;
    case 0xFF1E:
      ch3_.freq = (ch3_.freq & 0xFF) | ((v & 7) << 8);
      ch3_.length_enable = v & 0x40;
      if (v & 0x80) trigger_wave(ch3_);
      break;

    case 0xFF20:
      ch4_.length = 64 - (v & 0x3F);
      break;
    case 0xFF21:
      ch4_.dac = (v & 0xF8) != 0;
      ch4_.init_vol = v >> 4;
      ch4_.env_dir = (v & 0x08) ? +1 : -1;
      ch4_.env_period = v & 7;
      if (!ch4_.dac) ch4_.enabled = false;
      break;
    case 0xFF22:
      ch4_.shift = (v >> 4) & 0x0F;
      ch4_.width_7 = (v & 0x08) != 0;
      ch4_.divisor = v & 7;
      break;
    case 0xFF23:
      ch4_.length_enable = v & 0x40;
      if (v & 0x80) trigger_noise(ch4_);
      break;

    case 0xFF24:
      nr50_ = v;
      break;
    case 0xFF25:
      nr51_ = v;
      break;
  }
}

}  // namespace gb

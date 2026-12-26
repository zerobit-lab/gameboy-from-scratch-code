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
// 波形チャンネルの音量は掛け算ではなく右シフトで作る (0=無音 / 1=100% / 2=50% /
// 3=25%)。ノイズの間隔も同じく表引き。どちらも掛け算を使わずに済む。
constexpr int WAVE_SHIFT[4] = {4, 0, 1, 2};
constexpr int NOISE_DIV[8] = {8, 16, 32, 48, 64, 80, 96, 112};

}  // namespace

void Apu::reset() { *this = Apu{}; }

// 音の高さを作る部分。タイマが 0 になるたび波形を 1 つ進めるので、周期が短い
// ほど高い音になる。レジスタの freq は周波数そのものではなく「2048 から引く
// 値」で、2048 に近いほど周期が短く高い音になる、という逆向きの数え方をする。
void Apu::tick_pulse(Pulse& pulse) {
  if (--pulse.timer <= 0) {
    pulse.timer = (2048 - pulse.freq) * 4;  // 周期 = (2048-freq)×4 T-cycle
    pulse.duty_step = (pulse.duty_step + 1) & 7;
  }
  bool on =
      DUTY_TABLE[pulse.duty][pulse.duty_step] && pulse.enabled && pulse.dac;
  pulse.out = on ? pulse.vol : 0;
}

void Apu::tick_wave(Wave& wave) {
  if (--wave.timer <= 0) {
    wave.timer = (2048 - wave.freq) * 2;  // 矩形波の半分の周期
    wave.index = (wave.index + 1) & 31;
  }
  int sample = wave.ram[wave.index >> 1];
  // 1 バイトに 2 サンプル (上位が先)
  sample = (wave.index & 1) ? (sample & 0x0F) : (sample >> 4);
  // 音量は右シフト (乗算ではない)
  bool on = wave.enabled && wave.dac && wave.level;
  wave.out = on ? (sample >> WAVE_SHIFT[wave.level]) : 0;
}

// LFSR は「下位 2bit の XOR を最上位へ戻しながら右へずらす」だけで、周期の長い
// 擬似乱数列になる。15bit モードはザーッというノイズ、7bit モードは周期が
// 短いので金属的な音色に聞こえる。
void Apu::tick_noise(Noise& noise) {
  if (--noise.timer <= 0) {
    noise.timer = NOISE_DIV[noise.divisor] << noise.shift;
    // bit0 xor bit1 を bit14 へ戻す
    int feedback = (noise.lfsr ^ (noise.lfsr >> 1)) & 1;
    noise.lfsr = uint16_t((noise.lfsr >> 1) | (feedback << 14));
    if (noise.width_7) {  // 7bit モードは bit6 にも書く (金属音)
      noise.lfsr &= ~uint16_t(0x40);
      noise.lfsr |= uint16_t(feedback << 6);
    }
  }
  // 出力は LFSR bit0 の反転
  bool on = ((~noise.lfsr) & 1) && noise.enabled && noise.dac;
  noise.out = on ? noise.vol : 0;
}

// 長さカウンタ: 音の長さを決める。length_enable が立っているときだけ
// 減っていき、0 になるとチャンネルが自動で止まる。CPU が止める必要はない。
void Apu::length_step_pulse(Pulse& pulse) {
  if (pulse.length_enable && pulse.length > 0 && --pulse.length == 0)
    pulse.enabled = false;
}
void Apu::length_step_wave(Wave& wave) {
  if (wave.length_enable && wave.length > 0 && --wave.length == 0)
    wave.enabled = false;
}
void Apu::length_step_noise(Noise& noise) {
  if (noise.length_enable && noise.length > 0 && --noise.length == 0)
    noise.enabled = false;
}

// エンベロープ: 音量を一定間隔で ±1 する。減らす向きなら鳴らした直後から音量が
// 下がっていき、増やす向きならフェードインになる。0-15 の範囲を出たら止まる。
void Apu::envelope_step_pulse(Pulse& pulse) {
  if (pulse.env_period == 0) return;
  if (--pulse.env_timer > 0) return;
  pulse.env_timer = pulse.env_period;
  int new_vol = pulse.vol + pulse.env_dir;
  if (new_vol >= 0 && new_vol <= 15) pulse.vol = new_vol;
}
void Apu::envelope_step_noise(Noise& noise) {
  if (noise.env_period == 0) return;
  if (--noise.env_timer > 0) return;
  noise.env_timer = noise.env_period;
  int new_vol = noise.vol + noise.env_dir;
  if (new_vol >= 0 && new_vol <= 15) noise.vol = new_vol;
}

// スイープ: 発音中に周波数そのものを動かす Ch1 専用の機能。現在値を右シフト
// した量を足し引きするので、音程が指数的に上下する。計算結果が 2047 を超えた
// らチャンネルを止める、というのも仕様のうち。
int Apu::sweep_calc() {
  int diff = ch1_.shadow_freq >> ch1_.sweep_shift;
  int new_freq =
      (ch1_.sweep_dir < 0) ? ch1_.shadow_freq - diff : ch1_.shadow_freq + diff;
  if (new_freq > 2047) ch1_.enabled = false;  // オーバーフローでチャンネル停止
  return new_freq;
}
void Apu::sweep_step() {
  if (--ch1_.sweep_timer > 0) return;
  ch1_.sweep_timer = ch1_.sweep_period ? ch1_.sweep_period : 8;
  if (!ch1_.sweep_on || ch1_.sweep_period == 0) return;
  int new_freq = sweep_calc();
  if (new_freq <= 2047 && ch1_.sweep_shift) {
    ch1_.shadow_freq = new_freq;
    ch1_.freq = new_freq;
    sweep_calc();  // overflow check 2 回目
  }
}

// トリガ: 各チャンネルの NRx4 の bit7 に 1 を書くと、音が鳴り始める。
// タイマ・音量・長さを初期状態へ戻して発音を開始する。曲の 1 音 1 音がこの
// 書き込みで始まる。
void Apu::trigger_pulse(Pulse& pulse) {
  pulse.enabled = pulse.dac;
  if (pulse.length == 0) pulse.length = 64;
  pulse.timer = (2048 - pulse.freq) * 4;  // 周期 = (2048-freq)×4 T-cycle
  pulse.env_timer = pulse.env_period;
  pulse.vol = pulse.init_vol;
}
void Apu::trigger_wave(Wave& wave) {
  wave.enabled = wave.dac;
  if (wave.length == 0) wave.length = 256;
  wave.timer = (2048 - wave.freq) * 2;  // 矩形波の半分の周期
  wave.index = 0;
}
void Apu::trigger_noise(Noise& noise) {
  noise.enabled = noise.dac;
  if (noise.length == 0) noise.length = 64;
  noise.timer = NOISE_DIV[noise.divisor] << noise.shift;
  noise.env_timer = noise.env_period;
  noise.vol = noise.init_vol;
  noise.lfsr = 0x7FFF;  // LFSR は全ビット 1 で初期化
}

// フレームシーケンサ: 512Hz で 8 ステップを繰り返し、ステップの番号に応じて
// 3 つの遅い処理を呼ぶ。長さは 256Hz (2 回に 1 回)、スイープは 128Hz (8 回に
// 2 回)、エンベロープは 64Hz (8 回に 1 回)。1 つのカウンタから 3 種類の速さを
// 作るのは、タイマの is_selected_bit_set と同じ考え方。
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

// ミキサ: 4ch の出力を左右へ振り分けて 1 サンプルにする。NR51 がどの
// チャンネルをどちらのスピーカーへ出すかを決め、NR50 が左右それぞれの
// マスター音量になる。各 ch は 0-15 なので、4ch 足すと 0-60。その真ん中の 30 を
// 引いて -30〜+30 にそろえ、int16 の範囲に上下対称に収める。
void Apu::emit_sample() {
  int ch_out[4] = {ch1_.out, ch2_.out, ch3_.out, ch4_.out};
  int left = 0, right = 0;
  for (int i = 0; i < 4; ++i) {
    if (nr51_ & (1 << (i + 4))) left += ch_out[i];
    if (nr51_ & (1 << i)) right += ch_out[i];
  }
  int left_vol = ((nr50_ >> 4) & 7) + 1;
  int right_vol = (nr50_ & 7) + 1;
  int left_out = (left - 30) * left_vol * 70;
  int right_out = (right - 30) * right_vol * 70;
  if (left_out > 32767) left_out = 32767;
  if (left_out < -32768) left_out = -32768;
  if (right_out > 32767) right_out = 32767;
  if (right_out < -32768) right_out = -32768;
  queue_.push_back(int16_t(left_out));
  queue_.push_back(int16_t(right_out));
}

void Apu::step(int cycles) {
  while (cycles-- > 0) {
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
    // 1 サイクルごとに 48000 を足し、4194304 に達したら 1 サンプル作る。
    // 引き算で余りを残すので、割り切れなくても平均はちょうど 48000Hz になる。
    sample_phase_ += SAMPLE_RATE;
    if (sample_phase_ >= CPU_HZ) {
      sample_phase_ -= CPU_HZ;
      emit_sample();
    }
  }
}

// main のループから 1 フレームごとに呼ばれ、溜まっているサンプルを渡す。
// 生成側 (エミュレータの進行) と消費側 (サウンドカード) の速さに差があると、
// このキューの長さが増減する。
int Apu::pull_samples(int16_t* out, int frames) {
  int count = std::min<int>(frames * 2, int(queue_.size()));
  std::copy_n(queue_.begin(), count, out);
  queue_.erase(queue_.begin(), queue_.begin() + count);
  return count / 2;
}

uint8_t Apu::read(uint16_t addr) {
  if (addr >= 0xFF30 && addr < 0xFF40) return ch3_.ram[addr - 0xFF30];
  switch (addr) {
    case 0xFF24:
      return nr50_;
    case 0xFF25:
      return nr51_;
    case 0xFF26: {
      uint8_t status = power_ ? 0x80 : 0x00;
      if (ch1_.enabled) status |= 0x01;
      if (ch2_.enabled) status |= 0x02;
      if (ch3_.enabled) status |= 0x04;
      if (ch4_.enabled) status |= 0x08;
      return uint8_t(status | 0x70);
    }
  }
  return 0xFF;
}

void Apu::write(uint16_t addr, uint8_t value) {
  if (addr >= 0xFF30 && addr < 0xFF40) {
    ch3_.ram[addr - 0xFF30] = value;
    return;
  }
  // NR52 bit7 は APU 全体の電源。切るとレジスタが全部 0 に戻る——が、波形 RAM
  // だけは内容が保たれる。ここを取り違えると、電源を入れ直したゲームの波形音
  // が無音になる。
  if (addr == 0xFF26) {
    bool new_power = value & 0x80;
    if (!new_power && power_) {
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
    power_ = new_power;
    return;
  }
  if (!power_) return;

  auto pulse_write = [&](Pulse& pulse, int reg_index, bool is_ch1) {
    // 先頭からの位置に付けた名前。x は 1 (ch1) か 2 (ch2)
    constexpr int REG_SWEEP = 0;              // NRx0 (ch1 のみ)
    constexpr int REG_DUTY_LENGTH = 1;        // NRx1
    constexpr int REG_ENVELOPE = 2;           // NRx2
    constexpr int REG_FREQ_LOW = 3;           // NRx3
    constexpr int REG_FREQ_HIGH_TRIGGER = 4;  // NRx4
    switch (reg_index) {
      case REG_SWEEP:
        if (is_ch1) {
          pulse.sweep_period = (value >> 4) & 7;
          pulse.sweep_dir = (value & 0x08) ? -1 : +1;
          pulse.sweep_shift = value & 0x07;
        }
        break;
      case REG_DUTY_LENGTH:
        pulse.duty = (value >> 6) & 3;
        pulse.length = 64 - (value & 0x3F);
        break;
      case REG_ENVELOPE:
        pulse.dac = (value & 0xF8) != 0;
        pulse.init_vol = value >> 4;
        pulse.env_dir = (value & 0x08) ? +1 : -1;
        pulse.env_period = value & 7;
        if (!pulse.dac) pulse.enabled = false;
        break;
      case REG_FREQ_LOW:
        pulse.freq = (pulse.freq & 0x700) | value;
        break;
      case REG_FREQ_HIGH_TRIGGER:
        pulse.freq = (pulse.freq & 0xFF) | ((value & 7) << 8);
        pulse.length_enable = value & 0x40;
        if (value & 0x80) {
          trigger_pulse(pulse);
          if (is_ch1) {
            pulse.shadow_freq = pulse.freq;
            pulse.sweep_timer = pulse.sweep_period ? pulse.sweep_period : 8;
            pulse.sweep_on = (pulse.sweep_period || pulse.sweep_shift);
            if (pulse.sweep_shift) sweep_calc();
          }
        }
        break;
    }
  };

  if (addr >= 0xFF10 && addr <= 0xFF14) {
    pulse_write(ch1_, addr - 0xFF10, true);
    return;
  }
  if (addr >= 0xFF15 && addr <= 0xFF19) {
    pulse_write(ch2_, addr - 0xFF15, false);
    return;
  }  // ch2 は sweep なし

  switch (addr) {
    case 0xFF1A:
      ch3_.dac = (value & 0x80) != 0;
      if (!ch3_.dac) ch3_.enabled = false;
      break;
    case 0xFF1B:
      ch3_.length = 256 - value;
      break;
    case 0xFF1C:
      ch3_.level = (value >> 5) & 3;
      break;
    case 0xFF1D:
      ch3_.freq = (ch3_.freq & 0x700) | value;
      break;
    case 0xFF1E:
      ch3_.freq = (ch3_.freq & 0xFF) | ((value & 7) << 8);
      ch3_.length_enable = value & 0x40;
      if (value & 0x80) trigger_wave(ch3_);
      break;

    case 0xFF20:
      ch4_.length = 64 - (value & 0x3F);
      break;
    case 0xFF21:
      ch4_.dac = (value & 0xF8) != 0;
      ch4_.init_vol = value >> 4;
      ch4_.env_dir = (value & 0x08) ? +1 : -1;
      ch4_.env_period = value & 7;
      if (!ch4_.dac) ch4_.enabled = false;
      break;
    case 0xFF22:
      ch4_.shift = (value >> 4) & 0x0F;
      ch4_.width_7 = (value & 0x08) != 0;
      ch4_.divisor = value & 7;
      break;
    case 0xFF23:
      ch4_.length_enable = value & 0x40;
      if (value & 0x80) trigger_noise(ch4_);
      break;

    case 0xFF24:
      nr50_ = value;
      break;
    case 0xFF25:
      nr51_ = value;
      break;
  }
}

}  // namespace gb

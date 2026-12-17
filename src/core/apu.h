#pragma once
#include <cstdint>
#include <functional>
#include <vector>

namespace apo {

// NES audio processing unit (2A03): two pulse channels, triangle, noise and
// the sample (DMC) channel. Clocked once per CPU cycle; produces mono float
// samples at the requested output rate.
class Apu {
 public:
  explicit Apu(std::function<uint8_t(uint16_t)> dmc_read) : dmc_read_(std::move(dmc_read)) {}

  void set_sample_rate(double rate) { cycles_per_sample_ = 1789773.0 / rate; }
  void write(uint16_t addr, uint8_t v);
  uint8_t read_status();
  void clock();  // one CPU cycle

  // Moves the samples produced so far into out (appends) and clears them.
  void take_samples(std::vector<float>& out);
  // Extra CPU cycles stolen by sample fetches since the last call.
  void discard_samples() { samples_.clear(); }
  int take_stall() { int s = stall_; stall_ = 0; return s; }

 private:
  struct Envelope {
    bool start = false, loop = false, constant = false;
    uint8_t period = 0, divider = 0, decay = 0;
    void clock();
    uint8_t volume() const { return constant ? period : decay; }
  };
  struct Pulse {
    bool enabled = false;
    uint8_t duty = 0, seq = 0, length = 0;
    uint16_t timer = 0, period = 0;
    Envelope env;
    bool sweep_en = false, sweep_neg = false, sweep_reload = false;
    uint8_t sweep_period = 0, sweep_shift = 0, sweep_div = 0;
    bool ones_complement = false;
    uint16_t target() const;
    void clock_sweep();
    uint8_t output() const;
  };
  struct Triangle {
    bool enabled = false, control = false, reload = false;
    uint8_t linear = 0, linear_load = 0, length = 0, seq = 0;
    uint16_t timer = 0, period = 0;
  };
  struct Noise {
    bool enabled = false, mode = false;
    uint8_t length = 0;
    uint16_t timer = 0, period = 0, shift = 1;
    Envelope env;
  };
  struct Dmc {
    bool enabled = false, irq_en = false, loop = false;
    uint16_t rate = 428, timer = 0;
    uint8_t level = 0;
    uint16_t start = 0xC000, len = 1, addr = 0, remaining = 0;
    uint8_t shift = 0, bits = 0;
    bool silence = true, has_buf = false;
    uint8_t buf = 0;
  };

  void quarter_frame();
  void half_frame();
  void dmc_fetch();
  float mix() const;

  std::function<uint8_t(uint16_t)> dmc_read_;
  Pulse p1_, p2_;
  Triangle tri_;
  Noise noise_;
  Dmc dmc_;

  bool five_step_ = false, irq_inhibit_ = false, frame_irq_ = false, dmc_irq_ = false;
  uint32_t frame_cycle_ = 0;
  bool odd_ = false;
  int stall_ = 0;

  double cycles_per_sample_ = 1789773.0 / 48000.0;
  double sample_clock_ = 0;
  double accum_ = 0;
  int accum_n_ = 0;
  float hp_prev_in_ = 0, hp_prev_out_ = 0, lp_ = 0;
  std::vector<float> samples_;
};

}  // namespace apo

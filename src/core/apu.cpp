#include "core/apu.h"

namespace apo {

namespace {
constexpr uint8_t kLength[32] = {10, 254, 20, 2,  40, 4,  80, 6,  160, 8,  60, 10, 14, 12, 26, 14,
                                 12, 16,  24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30};
constexpr uint8_t kDuty[4][8] = {{0, 1, 0, 0, 0, 0, 0, 0},
                                 {0, 1, 1, 0, 0, 0, 0, 0},
                                 {0, 1, 1, 1, 1, 0, 0, 0},
                                 {1, 0, 0, 1, 1, 1, 1, 1}};
constexpr uint8_t kTri[32] = {15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0,
                              0,  1,  2,  3,  4,  5,  6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
constexpr uint16_t kNoise[16] = {4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068};
constexpr uint16_t kDmcRate[16] = {428, 380, 340, 320, 286, 254, 226, 214, 190, 160, 142, 128, 106, 84, 72, 54};
}  // namespace

void Apu::Envelope::clock() {
  if (start) { start = false; decay = 15; divider = period; return; }
  if (divider) { divider--; return; }
  divider = period;
  if (decay) decay--;
  else if (loop) decay = 15;
}

uint16_t Apu::Pulse::target() const {
  uint16_t delta = period >> sweep_shift;
  if (!sweep_neg) return uint16_t(period + delta);
  return uint16_t(period - delta - (ones_complement ? 1 : 0));
}

void Apu::Pulse::clock_sweep() {
  uint16_t t = target();
  if (sweep_div == 0 && sweep_en && sweep_shift && period >= 8 && t <= 0x7FF) period = t;
  if (sweep_div == 0 || sweep_reload) { sweep_div = sweep_period; sweep_reload = false; }
  else sweep_div--;
}

uint8_t Apu::Pulse::output() const {
  if (!length || period < 8 || target() > 0x7FF || !kDuty[duty][seq]) return 0;
  return env.volume();
}

void Apu::write(uint16_t addr, uint8_t v) {
  switch (addr) {
    case 0x4000: case 0x4004: {
      Pulse& p = addr == 0x4000 ? p1_ : p2_;
      p.duty = v >> 6;
      p.env.loop = v & 0x20;
      p.env.constant = v & 0x10;
      p.env.period = v & 0x0F;
      break;
    }
    case 0x4001: case 0x4005: {
      Pulse& p = addr == 0x4001 ? p1_ : p2_;
      p.sweep_en = v & 0x80;
      p.sweep_period = (v >> 4) & 7;
      p.sweep_neg = v & 0x08;
      p.sweep_shift = v & 7;
      p.sweep_reload = true;
      break;
    }
    case 0x4002: case 0x4006: {
      Pulse& p = addr == 0x4002 ? p1_ : p2_;
      p.period = (p.period & 0x700) | v;
      break;
    }
    case 0x4003: case 0x4007: {
      Pulse& p = addr == 0x4003 ? p1_ : p2_;
      p.period = uint16_t((p.period & 0xFF) | ((v & 7) << 8));
      if (p.enabled) p.length = kLength[v >> 3];
      p.seq = 0;
      p.env.start = true;
      break;
    }
    case 0x4008:
      tri_.control = v & 0x80;
      tri_.linear_load = v & 0x7F;
      break;
    case 0x400A: tri_.period = (tri_.period & 0x700) | v; break;
    case 0x400B:
      tri_.period = uint16_t((tri_.period & 0xFF) | ((v & 7) << 8));
      if (tri_.enabled) tri_.length = kLength[v >> 3];
      tri_.reload = true;
      break;
    case 0x400C:
      noise_.env.loop = v & 0x20;
      noise_.env.constant = v & 0x10;
      noise_.env.period = v & 0x0F;
      break;
    case 0x400E:
      noise_.mode = v & 0x80;
      noise_.period = kNoise[v & 0x0F];
      break;
    case 0x400F:
      if (noise_.enabled) noise_.length = kLength[v >> 3];
      noise_.env.start = true;
      break;
    case 0x4010:
      dmc_.irq_en = v & 0x80;
      dmc_.loop = v & 0x40;
      dmc_.rate = kDmcRate[v & 0x0F];
      if (!dmc_.irq_en) dmc_irq_ = false;
      break;
    case 0x4011: dmc_.level = v & 0x7F; break;
    case 0x4012: dmc_.start = uint16_t(0xC000 | (v << 6)); break;
    case 0x4013: dmc_.len = uint16_t((v << 4) | 1); break;
    case 0x4015:
      p1_.enabled = v & 1;  if (!p1_.enabled) p1_.length = 0;
      p2_.enabled = v & 2;  if (!p2_.enabled) p2_.length = 0;
      tri_.enabled = v & 4; if (!tri_.enabled) tri_.length = 0;
      noise_.enabled = v & 8; if (!noise_.enabled) noise_.length = 0;
      dmc_irq_ = false;
      if (!(v & 0x10)) dmc_.remaining = 0;
      else if (!dmc_.remaining) { dmc_.addr = dmc_.start; dmc_.remaining = dmc_.len; }
      if (dmc_.remaining && !dmc_.has_buf) dmc_fetch();
      break;
    case 0x4017:
      five_step_ = v & 0x80;
      irq_inhibit_ = v & 0x40;
      if (irq_inhibit_) frame_irq_ = false;
      frame_cycle_ = 0;
      if (five_step_) { quarter_frame(); half_frame(); }
      break;
    default: break;
  }
}

uint8_t Apu::read_status() {
  uint8_t r = (p1_.length ? 1 : 0) | (p2_.length ? 2 : 0) | (tri_.length ? 4 : 0) |
              (noise_.length ? 8 : 0) | (dmc_.remaining ? 0x10 : 0) | (frame_irq_ ? 0x40 : 0) |
              (dmc_irq_ ? 0x80 : 0);
  frame_irq_ = false;
  return r;
}

void Apu::quarter_frame() {
  p1_.env.clock();
  p2_.env.clock();
  noise_.env.clock();
  if (tri_.reload) tri_.linear = tri_.linear_load;
  else if (tri_.linear) tri_.linear--;
  if (!tri_.control) tri_.reload = false;
}

void Apu::half_frame() {
  if (p1_.length && !p1_.env.loop) p1_.length--;
  if (p2_.length && !p2_.env.loop) p2_.length--;
  if (tri_.length && !tri_.control) tri_.length--;
  if (noise_.length && !noise_.env.loop) noise_.length--;
  p1_.clock_sweep();
  p2_.clock_sweep();
}

void Apu::dmc_fetch() {
  dmc_.buf = dmc_read_(dmc_.addr);
  dmc_.has_buf = true;
  stall_ += 4;
  dmc_.addr = dmc_.addr == 0xFFFF ? 0x8000 : uint16_t(dmc_.addr + 1);
  if (--dmc_.remaining == 0) {
    if (dmc_.loop) { dmc_.addr = dmc_.start; dmc_.remaining = dmc_.len; }
    else if (dmc_.irq_en) dmc_irq_ = true;
  }
}

float Apu::mix() const {
  float sq = float(p1_.output() + p2_.output());
  float pulse = sq ? 95.88f / (8128.0f / sq + 100.0f) : 0.0f;
  float t = float(kTri[tri_.seq]);
  float n = (noise_.length && !(noise_.shift & 1)) ? float(noise_.env.volume()) : 0.0f;
  float d = float(dmc_.level);
  float tnd_in = t / 8227.0f + n / 12241.0f + d / 22638.0f;
  float tnd = tnd_in ? 159.79f / (1.0f / tnd_in + 100.0f) : 0.0f;
  return pulse + tnd;
}

void Apu::clock() {
  // Triangle runs at CPU rate; the rest at half rate.
  if (tri_.timer == 0) {
    tri_.timer = tri_.period;
    if (tri_.length && tri_.linear && tri_.period >= 2) tri_.seq = (tri_.seq + 1) & 31;
  } else {
    tri_.timer--;
  }

  if (odd_) {
    for (Pulse* p : {&p1_, &p2_}) {
      if (p->timer == 0) { p->timer = p->period; p->seq = (p->seq + 1) & 7; }
      else p->timer--;
    }
    if (noise_.timer == 0) {
      noise_.timer = noise_.period;
      uint16_t fb = (noise_.shift ^ (noise_.shift >> (noise_.mode ? 6 : 1))) & 1;
      noise_.shift = uint16_t((noise_.shift >> 1) | (fb << 14));
    } else {
      noise_.timer--;
    }
  }

  // Sample channel output unit (timer counts in CPU cycles).
  if (dmc_.timer == 0) {
    dmc_.timer = dmc_.rate - 1;
    if (!dmc_.silence) {
      if (dmc_.shift & 1) { if (dmc_.level <= 125) dmc_.level += 2; }
      else if (dmc_.level >= 2) dmc_.level -= 2;
      dmc_.shift >>= 1;
    }
    if (dmc_.bits) dmc_.bits--;
    if (dmc_.bits == 0) {
      dmc_.bits = 8;
      if (dmc_.has_buf) { dmc_.silence = false; dmc_.shift = dmc_.buf; dmc_.has_buf = false; }
      else dmc_.silence = true;
      if (dmc_.remaining) dmc_fetch();
    }
  } else {
    dmc_.timer--;
  }

  // Frame sequencer (NTSC timings in CPU cycles).
  frame_cycle_++;
  if (!five_step_) {
    switch (frame_cycle_) {
      case 7457: quarter_frame(); break;
      case 14913: quarter_frame(); half_frame(); break;
      case 22371: quarter_frame(); break;
      case 29829: quarter_frame(); half_frame(); if (!irq_inhibit_) frame_irq_ = true; frame_cycle_ = 0; break;
      default: break;
    }
  } else {
    switch (frame_cycle_) {
      case 7457: quarter_frame(); break;
      case 14913: quarter_frame(); half_frame(); break;
      case 22371: quarter_frame(); break;
      case 37281: quarter_frame(); half_frame(); frame_cycle_ = 0; break;
      default: break;
    }
  }
  odd_ = !odd_;

  // Box-filter down to the output rate, then the NES's own output filters.
  accum_ += mix();
  accum_n_++;
  sample_clock_ += 1.0;
  if (sample_clock_ >= cycles_per_sample_) {
    sample_clock_ -= cycles_per_sample_;
    float s = float(accum_ / accum_n_);
    accum_ = 0;
    accum_n_ = 0;
    float hp = 0.996f * (hp_prev_out_ + s - hp_prev_in_);  // ~30 Hz high-pass
    hp_prev_in_ = s;
    hp_prev_out_ = hp;
    lp_ += 0.6f * (hp - lp_);  // gentle low-pass
    samples_.push_back(lp_);
  }
}

void Apu::take_samples(std::vector<float>& out) {
  out.insert(out.end(), samples_.begin(), samples_.end());
  samples_.clear();
}

}  // namespace apo

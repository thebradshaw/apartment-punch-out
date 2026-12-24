#include "core/nes.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>

namespace apo {

bool Nes::load(const std::string& rom_path, std::string& err) {
  if (!load_cartridge(rom_path, cart_, err)) return false;
  mapper_ = std::make_unique<LatchMapper>(cart_);
  ppu_ = std::make_unique<Ppu>(*mapper_);
  cpu_ = std::make_unique<Cpu6502>(*this);
  apu_ = std::make_unique<Apu>([this](uint16_t a) { return mapper_->cpu_read(a); });
  reset();
  return true;
}

void Nes::reset() { cpu_->reset(); }

namespace {
template <typename T>
void copy_into(std::unique_ptr<T>& dst, const T& src) {
  if (dst) *dst = src;
  else dst = std::make_unique<T>(src);
}
}  // namespace

void Nes::save(Snapshot& s) const {
  copy_into(s.cpu, *cpu_);
  copy_into(s.ppu, *ppu_);
  copy_into(s.apu, *apu_);
  copy_into(s.mapper, *mapper_);
  std::memcpy(s.ram, ram_, sizeof ram_);
  std::memcpy(s.pad_state, pad_state_, 2);
  std::memcpy(s.pad_shift, pad_shift_, 2);
  s.strobe = strobe_;
  s.dma_stall = dma_stall_;
}

void Nes::load(const Snapshot& s) {
  // Components hold pointers to each other inside this Nes, so copying them
  // back in place keeps those links valid.
  *cpu_ = *s.cpu;
  *ppu_ = *s.ppu;
  *apu_ = *s.apu;
  *mapper_ = *s.mapper;
  std::memcpy(ram_, s.ram, sizeof ram_);
  std::memcpy(pad_state_, s.pad_state, 2);
  std::memcpy(pad_shift_, s.pad_shift, 2);
  strobe_ = s.strobe;
  dma_stall_ = s.dma_stall;
}

uint8_t Nes::read(uint16_t addr) {
  if (addr < 0x2000) return ram_[addr & 0x7FF];
  if (addr < 0x4000) return ppu_->read_reg(addr);
  if (addr == 0x4016 || addr == 0x4017) {
    int port = addr & 1;
    if (strobe_) return 0x40 | (pad_state_[port] & 1);
    uint8_t bit = pad_shift_[port] & 1;
    pad_shift_[port] = uint8_t(0x80 | (pad_shift_[port] >> 1));
    return 0x40 | bit;
  }
  if (addr == 0x4015) return apu_->read_status();
  if (addr < 0x4020) return 0;
  return mapper_->cpu_read(addr);
}

void Nes::write(uint16_t addr, uint8_t v) {
  if (addr < 0x2000) { ram_[addr & 0x7FF] = v; return; }
  if (addr < 0x4000) { ppu_->write_reg(addr, v); return; }
  if (addr == 0x4014) {
    uint16_t base = uint16_t(v << 8);
    for (int i = 0; i < 256; ++i) ppu_->write_oam(uint8_t(i), read(uint16_t(base + i)));
    dma_stall_ = 513 + int(cpu_->cycles & 1);
    return;
  }
  if (addr == 0x4016) {
    strobe_ = v & 1;
    if (strobe_) { pad_shift_[0] = pad_state_[0]; pad_shift_[1] = pad_state_[1]; }
    return;
  }
  if (addr < 0x4020) { apu_->write(addr, v); return; }
  mapper_->cpu_write(addr, v);
}

void Nes::clock(int cpu_cycles) {
  for (int c = 0; c < cpu_cycles; ++c) apu_->clock();
  if (ppu_->advance(cpu_cycles * 3)) cpu_->nmi();
}

void Nes::finish_step(int c) {
  if (dma_stall_) { c += dma_stall_; cpu_->cycles += dma_stall_; dma_stall_ = 0; }
  clock(c);
  if (int s = apu_->take_stall()) { cpu_->cycles += s; clock(s); }
}

void Nes::run_frame() {
  while (!ppu_->frame_ready()) {
    if (cpu_->jammed) { clock(1); continue; }
    if (native_ && run_native()) continue;
    if (on_jump) {
      const uint16_t before = cpu_->pc;
      const int c = cpu_->step();
      if (uint16_t(cpu_->pc - before) > 3) on_jump(bank_of(cpu_->pc), cpu_->pc);
      finish_step(c);
      continue;
    }
    finish_step(cpu_->step());
  }
}

bool Nes::use_native(const std::string& module_path, std::string& err) {
  native_ = NativeCode::open(module_path, cart_, err);
  return native_ != nullptr;
}

// CPU cycles during which nothing can interrupt the program: no NMI, no end
// of frame and no sample fetch.
int Nes::quiet_cycles() const {
  if (cpu_->nmi_waiting()) return 0;
  return std::min(ppu_->quiet_dots() / 3, apu_->quiet_cycles());
}

int Nes::bank_of(uint16_t pc) const {
  return pc < 0xA000 ? mapper_->prg_bank() : int(cart_.prg.size() / 0x2000) - 3 + ((pc - 0xA000) >> 13);
}

void Nes::native_sync(int cyc) {
  const int n = cyc - synced_;
  synced_ = cyc;
  cpu_->cycles += n;
  clock(n);
}

uint8_t Nes::native_read(ApoCtx* c, uint16_t addr) {
  Nes* n = static_cast<Nes*>(c->host);
  n->native_sync(c->cyc);
  return n->read(addr);
}

void Nes::native_write(ApoCtx* c, uint16_t addr, uint8_t v) {
  Nes* n = static_cast<Nes*>(c->host);
  n->native_sync(c->cyc);
  n->write(addr, v);
}

// Runs native routines until an event is near, hardware was written, or the
// program reaches code only the interpreter has. False if nothing ran.
bool Nes::run_native() {
  const int banks = int(cart_.prg.size() / 0x2000);
  const int low = mapper_->prg_bank();
  if (cpu_->pc < 0x8000 || !native_->find(bank_of(cpu_->pc), cpu_->pc)) return false;

  ApoCtx c;
  c.left = quiet_cycles();
  if (c.left <= 0) return false;
  c.a = cpu_->a; c.x = cpu_->x; c.y = cpu_->y; c.s = cpu_->sp; c.p = cpu_->p;
  c.pc = cpu_->pc;
  c.cyc = 0;
  c.stop = 0;
  c.ram = ram_;
  c.prg[0] = cart_.prg.data() + size_t(low) * 0x2000;
  for (int i = 1; i < 4; ++i) c.prg[i] = cart_.prg.data() + size_t(banks - 4 + i) * 0x2000;
  c.io_read = native_read;
  c.io_write = native_write;
  c.host = this;
  synced_ = 0;

  while (!c.stop && c.pc >= 0x8000) {
    ApoRoutine fn = native_->find(bank_of(c.pc), c.pc);
    if (!fn) break;
    const int before = c.cyc;
    fn(&c);
    if (c.cyc == before) break;
  }
  if (c.cyc == 0) return false;

  cpu_->a = c.a; cpu_->x = c.x; cpu_->y = c.y; cpu_->sp = c.s; cpu_->p = c.p;
  cpu_->pc = c.pc;
  native_cycles_ += uint64_t(c.cyc);
  const int rest = c.cyc - synced_;
  cpu_->cycles += rest;
  finish_step(rest);
  return true;
}

}  // namespace apo

namespace apo {

namespace {
constexpr char kStateMagic[4] = {'A', 'P', 'O', 'S'};
constexpr uint32_t kStateVersion = 1;
}  // namespace

std::vector<uint8_t> Nes::save_bytes(bool compact) {
  Archive a(false);
  a.compact = compact;
  char magic[4] = {kStateMagic[0], kStateMagic[1], kStateMagic[2], kStateMagic[3]};
  a.bytes(magic, 4);
  uint32_t version = kStateVersion;
  a.io(version);
  char sha[40];
  std::memcpy(sha, cart_.sha1.data(), 40);
  a.bytes(sha, 40);
  cpu_->serialize(a);
  ppu_->serialize(a);
  apu_->serialize(a);
  mapper_->serialize(a);
  a.io(ram_); a.io(pad_state_); a.io(pad_shift_); a.io(strobe_); a.io(dma_stall_);
  return a.data();
}

bool Nes::save_file(const std::string& path, std::string& err) {
  const std::vector<uint8_t> data = save_bytes(false);
  std::ofstream f(path, std::ios::binary);
  if (!f) { err = "Cannot write " + path; return false; }
  f.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
  return bool(f);
}

bool Nes::load_file(const std::string& path, std::string& err) {
  std::ifstream f(path, std::ios::binary);
  if (!f) { err = "Cannot open " + path; return false; }
  return load_bytes(std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {}), false, err);
}

bool Nes::readable(const std::vector<uint8_t>& data) {
  uint32_t version = 0;
  if (data.size() < 4 + sizeof version || std::memcmp(data.data(), kStateMagic, 4) != 0) return false;
  std::memcpy(&version, data.data() + 4, sizeof version);
  return version == kStateVersion;
}

bool Nes::load_bytes(const std::vector<uint8_t>& data, bool compact, std::string& err) {
  try {
    Archive a(data);
    a.compact = compact;
    char magic[4];
    a.bytes(magic, 4);
    if (std::memcmp(magic, kStateMagic, 4) != 0) { err = "Not a save state"; return false; }
    uint32_t version = 0;
    a.io(version);
    if (version != kStateVersion) { err = "Save state is from another version"; return false; }
    char sha[40];
    a.bytes(sha, 40);
    if (std::string(sha, 40) != cart_.sha1) { err = "Save state is for a different ROM"; return false; }
    // Load into copies first so a bad file leaves the running game untouched.
    Snapshot backup;
    save(backup);
    try {
      cpu_->serialize(a);
      ppu_->serialize(a);
      apu_->serialize(a);
      mapper_->serialize(a);
      a.io(ram_); a.io(pad_state_); a.io(pad_shift_); a.io(strobe_); a.io(dma_stall_);
      if (dma_stall_ < 0 || dma_stall_ > 1024) throw std::runtime_error("save state is damaged");
    } catch (...) {
      load(backup);
      throw;
    }
  } catch (const std::exception& e) {
    err = e.what();
    return false;
  }
  return true;
}

}  // namespace apo

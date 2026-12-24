#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/apu.h"
#include "core/cart.h"
#include "core/cpu6502.h"
#include "core/mapper.h"
#include "core/native.h"
#include "core/ppu.h"

namespace apo {

// Standard controller bits, in the order the NES shifts them out.
enum Button : uint8_t {
  kA = 1, kB = 2, kSelect = 4, kStart = 8, kUp = 16, kDown = 32, kLeft = 64, kRight = 128
};

class Nes : public Bus {
 public:
  bool load(const std::string& rom_path, std::string& err);
  void reset();

  // Runs the game's recompiled native code instead of interpreting it. The
  // interpreter still takes over around interrupts and for anything the
  // recompiler did not find; both give the same result to the cycle.
  bool use_native(const std::string& module_path, std::string& err);
  bool native() const { return native_ != nullptr; }
  // CPU cycles run each way, for the tests.
  uint64_t native_cycles() const { return native_cycles_; }
  // Called for every jump, call, return or interrupt taken by the interpreter.
  std::function<void(int bank, uint16_t pc)> on_jump;

  // Runs until the PPU finishes a frame. Input is sampled when the game
  // strobes the controller, so set it right before calling this.
  void run_frame();

  void set_buttons(int port, uint8_t buttons) { pad_state_[port & 1] = buttons; }

  const Cartridge& cart() const { return cart_; }
  const Ppu& ppu() const { return *ppu_; }
  const Cpu6502& cpu() const { return *cpu_; }

  uint8_t read(uint16_t addr) override;
  void write(uint16_t addr, uint8_t v) override;

  const uint8_t* ram() const { return ram_; }
  // Test tools only: change work RAM directly.
  void poke(uint16_t addr, uint8_t v) { ram_[addr & 0x7FF] = v; }

  // Whole-machine snapshot, used by run-ahead (and later by netplay).
  struct Snapshot {
    std::unique_ptr<Cpu6502> cpu;
    std::unique_ptr<Ppu> ppu;
    std::unique_ptr<Apu> apu;
    std::unique_ptr<LatchMapper> mapper;
    uint8_t ram[0x800];
    uint8_t pad_state[2], pad_shift[2];
    bool strobe;
    int dma_stall;
  };
  void save(Snapshot& s) const;
  void load(const Snapshot& s);

  // Save state files. The file records which ROM it came from and is
  // refused for any other. Returns false and fills err on failure.
  bool save_file(const std::string& path, std::string& err);
  bool load_file(const std::string& path, std::string& err);
  // The same as bytes in memory. Compact ones (about 13 KB) are for sending
  // to another player.
  std::vector<uint8_t> save_bytes(bool compact);
  bool load_bytes(const std::vector<uint8_t>& data, bool compact, std::string& err);
  // Whether load_bytes understands the data's format.
  static bool readable(const std::vector<uint8_t>& data);

  // Audio produced since the last call, mono float at the chosen rate.
  void set_sample_rate(double rate) { apu_->set_sample_rate(rate); }
  void take_audio(std::vector<float>& out) { apu_->take_samples(out); }
  void discard_audio() { apu_->discard_samples(); }

 private:
  void clock(int cpu_cycles);
  void finish_step(int cpu_cycles);
  bool run_native();
  int quiet_cycles() const;
  int bank_of(uint16_t pc) const;
  void native_sync(int cyc);
  static uint8_t native_read(ApoCtx* c, uint16_t addr);
  static void native_write(ApoCtx* c, uint16_t addr, uint8_t v);

  Cartridge cart_;
  std::unique_ptr<LatchMapper> mapper_;
  std::unique_ptr<Ppu> ppu_;
  std::unique_ptr<Cpu6502> cpu_;
  std::unique_ptr<Apu> apu_;
  uint8_t ram_[0x800] = {};
  uint8_t pad_state_[2] = {};
  uint8_t pad_shift_[2] = {};
  bool strobe_ = false;
  int dma_stall_ = 0;

  std::shared_ptr<const NativeCode> native_;
  int synced_ = 0;  // cycles of the current native run already clocked
  uint64_t native_cycles_ = 0;
};

}  // namespace apo

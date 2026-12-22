#pragma once
#include <memory>
#include <string>
#include <vector>

#include "core/cart.h"
#include "core/native_abi.h"

namespace apo {

// A recompiled game module (see native_abi.h) made ready for quick lookup.
class NativeCode {
 public:
  // Opens a module file. Returns null and fills err if it is missing, is not
  // a module, or was made from a different ROM or program version.
  static std::shared_ptr<const NativeCode> open(const std::string& path, const Cartridge& cart, std::string& err);
  ~NativeCode();

  ApoRoutine find(int bank, uint16_t addr) const { return table_[size_t(bank) * 0x2000 + (addr & 0x1FFF)]; }

 private:
  NativeCode() = default;
  void* lib_ = nullptr;
  std::vector<ApoRoutine> table_;
};

// File name of the module for a version, e.g. "native-mike-tyson.dll".
std::string native_module_name(GameVersion v);

}  // namespace apo

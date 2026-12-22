#include "core/native.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace apo {

namespace {
#ifdef _WIN32
void* lib_open(const std::string& path) {
  const int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
  std::wstring w(size_t(n > 0 ? n : 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, w.data(), n);
  return reinterpret_cast<void*>(LoadLibraryW(w.c_str()));
}
void* lib_symbol(void* lib, const char* name) {
  return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(lib), name));
}
void lib_close(void* lib) { FreeLibrary(static_cast<HMODULE>(lib)); }
constexpr const char* kSuffix = ".dll";
#else
void* lib_open(const std::string& path) { return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL); }
void* lib_symbol(void* lib, const char* name) { return dlsym(lib, name); }
void lib_close(void* lib) { dlclose(lib); }
constexpr const char* kSuffix = ".so";
#endif
}  // namespace

std::shared_ptr<const NativeCode> NativeCode::open(const std::string& path, const Cartridge& cart, std::string& err) {
  std::shared_ptr<NativeCode> code(new NativeCode);
  code->lib_ = lib_open(path);
  if (!code->lib_) { err = "Cannot open " + path; return nullptr; }
  auto get = reinterpret_cast<ApoNativeModuleFn>(lib_symbol(code->lib_, APO_NATIVE_SYMBOL));
  const ApoNativeModule* m = get ? get() : nullptr;
  if (!m || m->abi != APO_NATIVE_ABI) { err = "Native module is from another program version"; return nullptr; }
  if (cart.sha1 != m->sha1 || cart.mapper != 9) { err = "Native module is for a different ROM"; return nullptr; }
  code->table_.assign(cart.prg.size(), nullptr);
  for (uint32_t i = 0; i < m->count; ++i) {
    const ApoEntry& e = m->entries[i];
    const size_t at = size_t(e.bank) * 0x2000 + (e.addr & 0x1FFF);
    if (at < code->table_.size()) code->table_[at] = e.fn;
  }
  return code;
}

NativeCode::~NativeCode() {
  if (lib_) lib_close(lib_);
}

std::string native_module_name(GameVersion v) {
  const char* n = v == GameVersion::PunchOutUSA ? "native-punch-out-usa"
                : v == GameVersion::MikeTysonRev1 ? "native-mike-tyson"
                : v == GameVersion::GoldEdition ? "native-gold-edition" : "native-unknown";
  return std::string(n) + kSuffix;
}

}  // namespace apo

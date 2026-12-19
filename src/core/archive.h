#pragma once
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace apo {

// Field-by-field binary archive for save states. Each component lists its
// own fields, so the file layout doesn't depend on compiler struct layout.
class Archive {
 public:
  explicit Archive(bool loading) : loading_(loading) {}
  Archive(const std::vector<uint8_t>& data) : loading_(true), data_(data) {}

  bool loading() const { return loading_; }
  const std::vector<uint8_t>& data() const { return data_; }

  template <typename T>
  void io(T& v) {
    static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>, "scalar fields only");
    bytes(&v, sizeof v);
  }
  template <typename T, size_t N>
  void io(T (&arr)[N]) {
    if constexpr (std::is_arithmetic_v<T>) bytes(arr, sizeof arr);
    else for (auto& e : arr) e.serialize(*this);
  }

  void bytes(void* p, size_t n) {
    if (loading_) {
      if (pos_ + n > data_.size()) throw std::runtime_error("save state is truncated");
      std::memcpy(p, data_.data() + pos_, n);
      pos_ += n;
    } else {
      const uint8_t* b = static_cast<const uint8_t*>(p);
      data_.insert(data_.end(), b, b + n);
    }
  }

 private:
  bool loading_;
  std::vector<uint8_t> data_;
  size_t pos_ = 0;
};

}  // namespace apo

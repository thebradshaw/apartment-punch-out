#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace apo {
// Returns the lowercase hex SHA-1 of a buffer.
std::string sha1_hex(const uint8_t* data, size_t len);
}

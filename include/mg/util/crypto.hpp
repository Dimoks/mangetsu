#pragma once

#include <stdint.h>
#include <string>

#include <sha256.h>

namespace mg::util {

static std::string sha256_hash(const std::string &data) {
  uint8_t digest[32];
  sha256(reinterpret_cast<const uint8_t *>(data.data()), data.size(), digest);
  return std::string{reinterpret_cast<const char *>(digest), sizeof digest};
}

} // namespace mg::util

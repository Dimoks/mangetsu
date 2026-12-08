#pragma once

// BNTX texture container (AboodXD BNTX Editor 0.3, ported).

#include <string>
#include <string_view>

namespace mg::data {

// In-memory BNTX container. load() / save() / extract() / replace_named()
class Bntx {
public:
  Bntx();
  ~Bntx();
  Bntx(Bntx &&) noexcept;
  Bntx &operator=(Bntx &&) noexcept;
  Bntx(const Bntx &) = delete;
  Bntx &operator=(const Bntx &) = delete;

  // 0 on success. Non-zero:
  // 1 bad BOM, 2 bad magic, 3 bad target, 4 bad block,
  // 5 bad string-table reference, 6 truncated.
  int load(std::string_view data);

  // Rebuild the container into out. False if it could not be packed.
  bool save(std::string &out);

  const std::string &name() const;
  size_t texture_count() const;
  const std::string &texture_name(size_t index) const;
  std::string sanitized_texture_filename(std::size_t index) const;
  bool texture_is_astc(size_t index) const;

  // DDS (or ASTC) file bytes for one texture. False if it cannot be converted.
  bool extract(size_t index, std::string &out) const;

  // Find texture_name (case-insensitive) and replace it from DDS bytes.
  // srgb=true  — force sRGB type.
  // srgb=false — keep the DDS type as-is (classic → UNORM; DX10 → DXGI).
  // All mips from the DDS are imported; tile mode and sparse flags are
  // kept from the texture being replaced.
  bool replace_named(const std::string &texture_name,
                     std::string_view dds_bytes, bool srgb = true);

private:
  struct Impl;
  Impl *_impl;
};

} // namespace mg::data

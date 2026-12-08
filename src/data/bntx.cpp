#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <mg/data/bntx.hpp>
#include <mg/util/endian.hpp>
#include <mg/util/encoding.hpp>
#include <mg/util/string.hpp>

namespace mg::data {

constexpr uint64_t k_max_image = 1024ull * 1024ull * 1024ull;

static uint32_t div_round_up(uint32_t n, uint32_t d) {
  return static_cast<uint32_t>((static_cast<uint64_t>(n) + d - 1) / d);
}

static uint64_t round_up_bits(uint64_t x, uint64_t y) {
  return ((x - 1) | (y - 1)) + 1;
}

static uint32_t pow2_round_up(uint32_t x) {
  x -= 1;
  x |= x >> 1;
  x |= x >> 2;
  x |= x >> 4;
  x |= x >> 8;
  x |= x >> 16;
  return x + 1;
}

static uint32_t shr_u32(uint32_t v, int s) {
  if (s <= 0) return v;
  if (s >= 32) return 0;
  return v >> s;
}

// len(bin(v)[2:]) - 1, with bin(0) == '0b0'.
static int floor_log2_py(uint32_t v) {
  if (v == 0) return 0;
  return 31 - __builtin_clz(v);
}

static uint32_t get_block_height(uint32_t height) {
  uint32_t block_height = pow2_round_up(height / 8);
  if (block_height > 16) block_height = 16;
  return block_height;
}

static uint32_t dim_at(int32_t base, int mip) {
  uint32_t b = base > 0 ? static_cast<uint32_t>(base) : 0;
  if (mip > 0) b = shr_u32(b, mip);
  return b > 0 ? b : 1;
}

struct Reader {
  std::string_view d;
  bool le = true;

  bool ok_range(size_t off, size_t n) const {
    return off <= d.size() && n <= d.size() - off;
  }

  bool u8(size_t off, uint8_t &v) const {
    if (!ok_range(off, 1)) return false;
    v = static_cast<uint8_t>(d[off]);
    return true;
  }

  bool u16(size_t off, uint16_t &v) const {
    if (!ok_range(off, 2)) return false;
    uint16_t raw = 0;
    std::memcpy(&raw, d.data() + off, 2);
    v = le ? le_to_host_u16(raw) : be_to_host_u16(raw);
    return true;
  }

  bool u32(size_t off, uint32_t &v) const {
    if (!ok_range(off, 4)) return false;
    uint32_t raw = 0;
    std::memcpy(&raw, d.data() + off, 4);
    v = le ? le_to_host_u32(raw) : be_to_host_u32(raw);
    return true;
  }

  bool u64(size_t off, uint64_t &v) const {
    if (!ok_range(off, 8)) return false;
    uint64_t raw = 0;
    std::memcpy(&raw, d.data() + off, 8);
    v = le ? le_to_host_u64(raw) : be_to_host_u64(raw);
    return true;
  }

  bool i32(size_t off, int32_t &v) const {
    uint32_t u = 0;
    if (!u32(off, u)) return false;
    v = static_cast<int32_t>(u);
    return true;
  }

  bool i64(size_t off, int64_t &v) const {
    uint64_t u = 0;
    if (!u64(off, u)) return false;
    v = static_cast<int64_t>(u);
    return true;
  }

  bool bytes(size_t off, size_t n, std::string &out) const {
    if (!ok_range(off, n)) return false;
    out.assign(d.data() + off, n);
    return true;
  }
};

struct Writer {
  std::string &o;
  bool le;

  void u8(uint8_t v) { o.push_back(static_cast<char>(v)); }
  void z(size_t n) { o.append(n, '\0'); }
  void raw(const void *p, size_t n) {
    o.append(static_cast<const char *>(p), n);
  }
  void raw(const std::string &s) { o.append(s); }

  void u16(uint16_t v) {
    uint16_t stored = le ? host_to_le_u16(v) : host_to_be_u16(v);
    raw(&stored, 2);
  }
  void u32(uint32_t v) {
    uint32_t stored = le ? host_to_le_u32(v) : host_to_be_u32(v);
    raw(&stored, 4);
  }
  void u64(uint64_t v) {
    uint64_t stored = le ? host_to_le_u64(v) : host_to_be_u64(v);
    raw(&stored, 8);
  }
  void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
  void i64(int64_t v) { u64(static_cast<uint64_t>(v)); }
};

static void poke_u32_le(std::string &s, size_t off, uint32_t v) {
  uint32_t stored = host_to_le_u32(v);
  std::memcpy(&s[off], &stored, 4);
}

static bool format_supported(uint32_t fmt) {
  switch (fmt) {
    case 0x0101: case 0x0201: case 0x0301: case 0x0401:
    case 0x0501: case 0x0601: case 0x0701: case 0x0801:
    case 0x0901: case 0x0b01: case 0x0b06: case 0x0c01:
    case 0x0c06: case 0x0e01: case 0x1a01: case 0x1a06:
    case 0x1b01: case 0x1b06: case 0x1c01: case 0x1c06:
    case 0x1d01: case 0x1d02: case 0x1e01: case 0x1e02:
    case 0x1f05: case 0x1f0a: case 0x2001: case 0x2006:
    case 0x2d01: case 0x2d06: case 0x2e01: case 0x2e06:
    case 0x2f01: case 0x2f06: case 0x3001: case 0x3006:
    case 0x3101: case 0x3106: case 0x3201: case 0x3206:
    case 0x3301: case 0x3306: case 0x3401: case 0x3406:
    case 0x3501: case 0x3506: case 0x3601: case 0x3606:
    case 0x3701: case 0x3706: case 0x3801: case 0x3806:
    case 0x3901: case 0x3906: case 0x3a01: case 0x3a06:
    case 0x3b01:
      return true;
    default:
      return false;
  }
}

static bool is_astc(uint32_t fmt) {
  uint32_t hi = fmt >> 8;
  return hi >= 0x2d && hi <= 0x3a;
}

static bool is_bcn(uint32_t fmt) {
  uint32_t hi = fmt >> 8;
  return hi >= 0x1a && hi <= 0x20;
}

static uint32_t bpp_of(uint32_t fmt) {
  switch (fmt >> 8) {
    case 0x01: case 0x02: return 1;
    case 0x03: case 0x04: case 0x05: case 0x06:
    case 0x07: case 0x08: case 0x09: case 0x3b: return 2;
    case 0x0b: case 0x0c: case 0x0e: return 4;
    case 0x1a: case 0x1d: return 8;
    case 0x1b: case 0x1c: case 0x1e: case 0x1f: case 0x20:
    case 0x2d: case 0x2e: case 0x2f: case 0x30: case 0x31:
    case 0x32: case 0x33: case 0x34: case 0x35: case 0x36:
    case 0x37: case 0x38: case 0x39: case 0x3a: return 16;
    default: return 0;
  }
}

static void blk_of(uint32_t fmt, uint32_t &w, uint32_t &h) {
  w = 1;
  h = 1;
  switch (fmt >> 8) {
    case 0x1a: case 0x1b: case 0x1c: case 0x1d:
    case 0x1e: case 0x1f: case 0x20: case 0x2d:
      w = 4;
      h = 4;
      break;
    case 0x2e: w = 5; h = 4; break;
    case 0x2f: w = 5; h = 5; break;
    case 0x30: w = 6; h = 5; break;
    case 0x31: w = 6; h = 6; break;
    case 0x32: w = 8; h = 5; break;
    case 0x33: w = 8; h = 6; break;
    case 0x34: w = 8; h = 8; break;
    case 0x35: w = 10; h = 5; break;
    case 0x36: w = 10; h = 6; break;
    case 0x37: w = 10; h = 8; break;
    case 0x38: w = 10; h = 10; break;
    case 0x39: w = 12; h = 10; break;
    case 0x3a: w = 12; h = 12; break;
    default: break;
  }
}

static const char *dds_format_name(uint32_t fmt) {
  switch (fmt) {
    case 0x0101: return "la4";
    case 0x0201: return "l8";
    case 0x0301: return "rgba4";
    case 0x0401: return "abgr4";
    case 0x0501: return "rgb5a1";
    case 0x0601: return "a1bgr5";
    case 0x0701: return "rgb565";
    case 0x0801: return "bgr565";
    case 0x0901: return "la8";
    case 0x0e01: return "bgr10a2";
    case 0x1d01: return "BC4U";
    case 0x1d02: return "BC4S";
    case 0x1e01: return "BC5U";
    case 0x1e02: return "BC5S";
    case 0x1f05: return "BC6H_SF16";
    case 0x1f0a: return "BC6H_UF16";
    case 0x3b01: return "bgr5a1";
    default: break;
  }
  switch (fmt >> 8) {
    case 0x0b: return "rgba8";
    case 0x0c: return "bgra8";
    case 0x1a: return "BC1";
    case 0x1b: return "BC2";
    case 0x1c: return "BC3";
    case 0x20: return "BC7";
    default: return nullptr;
  }
}

// Decode a BNTX name string (often Shift-JIS / CP932) to UTF-8.
static std::string decode_name(const std::string &raw) {
  if (is_valid_utf8(raw)) return raw;
  std::string out = sjis_to_utf8(raw);
  if (!out.empty()) return out;
  return raw;
}

static std::string sanitize_filename(const std::string &name) {
  std::string out = name;
  for (char &c : out) {
    switch (c) {
    case '\\': case '/': case ':': case '*': case '?':
    case '"': case '<': case '>': case '|':
      c = '_';
      break;
    default: break;
    }
  }
  return out;
}

static bool iequals(const std::string& a, const std::string& b) {
    const std::string sanitized_a = sanitize_filename(a);
    return (mg::string::toLower(sanitized_a) == mg::string::toLower(b) ||
            mg::string::toLower(a) == mg::string::toLower(b));
}

static uint64_t get_addr_block_linear(uint32_t x, uint32_t y,
                                      uint32_t image_width,
                                      uint32_t bytes_per_pixel,
                                      uint32_t base_address,
                                      uint32_t block_height) {
  uint64_t width_in_gobs =
      (static_cast<uint64_t>(image_width) * bytes_per_pixel + 63) / 64;
  uint64_t bh = block_height;
  uint64_t gob = static_cast<uint64_t>(base_address) +
                 static_cast<uint64_t>(y / (8 * bh)) * 512 * bh * width_in_gobs
                 + (static_cast<uint64_t>(x) * bytes_per_pixel / 64) * 512 * bh
                 + static_cast<uint64_t>((y % (8 * bh)) / 8) * 512;
  uint64_t xb = static_cast<uint64_t>(x) * bytes_per_pixel;
  return gob + ((xb % 64) / 32) * 256 + static_cast<uint64_t>(y % 8) / 2 * 64 +
         ((xb % 32) / 16) * 32 + static_cast<uint64_t>(y % 2) * 16 + (xb % 16);
}

static bool swizzle_image(uint32_t width, uint32_t height, uint32_t blk_w,
                          uint32_t blk_h, int round_pitch, uint32_t bpp,
                          uint32_t tile_mode, int block_height_log2,
                          const uint8_t *data, size_t data_n,
                          bool to_swizzle, std::string &out) {
  if (block_height_log2 < 0 || block_height_log2 > 5 ||
      bpp == 0 || blk_w == 0 || blk_h == 0) {
    return false;
  }
  uint32_t block_height = 1u << block_height_log2;
  width = div_round_up(width, blk_w);
  height = div_round_up(height, blk_h);

  uint64_t pitch = 0;
  uint64_t surf = 0;
  if (tile_mode == 1) {
    pitch = static_cast<uint64_t>(width) * bpp;
    if (round_pitch) pitch = round_up_bits(pitch, 32);
    if (height != 0 && pitch > std::numeric_limits<uint64_t>::max() / height) {
      return false;
    }
    surf = pitch * height;
  } else {
    pitch = round_up_bits(static_cast<uint64_t>(width) * bpp, 64);
    uint64_t rows = round_up_bits(height,
                                  static_cast<uint64_t>(block_height) * 8);
    if (rows != 0 && pitch > std::numeric_limits<uint64_t>::max() / rows)
      return false;
    surf = pitch * rows;
  }
  if (surf > k_max_image) return false;

  try {
    out.assign(static_cast<size_t>(surf), '\0');
  } catch (const std::bad_alloc &) {
    return false;
  }

  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < width; ++x) {
      uint64_t pos = 0;
      if (tile_mode == 1) {
        pos = static_cast<uint64_t>(y) * pitch + static_cast<uint64_t>(x) * bpp;
      } else {
        pos = get_addr_block_linear(x, y, width, bpp, 0, block_height);
      }
      uint64_t linear = (static_cast<uint64_t>(y) * width + x) * bpp;
      if (pos + bpp <= surf && linear + bpp <= surf) {
        if (to_swizzle) {
          for (uint32_t i = 0; i < bpp; ++i) {
            uint8_t b = (linear + i < data_n) ? data[linear + i] : 0;
            out[static_cast<size_t>(pos + i)] = static_cast<char>(b);
          }
        } else {
          for (uint32_t i = 0; i < bpp; ++i) {
            uint8_t b = (pos + i < data_n) ? data[pos + i] : 0;
            out[static_cast<size_t>(linear + i)] = static_cast<char>(b);
          }
        }
      }
    }
  }
  return true;
}

struct OffSz {
  uint64_t offset;
  uint64_t size;
};

static OffSz mip_offset_size(int32_t width, int32_t height,
                             uint32_t blk_w, uint32_t blk_h,
                             uint32_t bpp, int level) {
  uint64_t offset = 0;
  for (int mip = 0; mip < level; ++mip) {
    uint32_t w = div_round_up(dim_at(width, mip), blk_w);
    uint32_t h = div_round_up(dim_at(height, mip), blk_h);
    offset += static_cast<uint64_t>(w) * h * bpp;
  }
  uint32_t w = div_round_up(dim_at(width, level), blk_w);
  uint32_t h = div_round_up(dim_at(height, level), blk_h);
  return {offset, static_cast<uint64_t>(w) * h * bpp};
}

struct Mask {
  int sel;
  uint32_t bits;
};

static uint32_t mask_of(const Mask *m, int n, int sel, int fallback) {
  for (int i = 0; i < n; ++i) {
    if (m[i].sel == sel) return m[i].bits;
  }
  for (int i = 0; i < n; ++i) {
    if (m[i].sel == fallback) return m[i].bits;
  }
  return 0;
}

// DXGI format, resourceDimension=TEXTURE2D(3),
// miscFlag=0, arraySize=1, miscFlags2=0
const uint8_t k_dx10_bc1_unorm[] = {0x47, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                                    0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_bc1_srgb[] = {0x48, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                                   0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_bc2_unorm[] = {0x4A, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                                    0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_bc2_srgb[] = {0x4B, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                                   0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_bc3_unorm[] = {0x4D, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                                    0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_bc3_srgb[] = {0x4E, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                                   0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_bc4u[] = {0x50, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                               0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_bc4s[] = {0x51, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                               0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_bc5u[] = {0x53, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                               0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_bc5s[] = {0x54, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                               0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_bc6u[] = {0x5F, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                               0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_bc6s[] = {0x60, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                               0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_bc7_unorm[] = {0x62, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                                    0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_bc7_srgb[] = {0x63, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                                   0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_rgba8_unorm[] = {0x1C, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                                      0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_rgba8_srgb[] = {0x1D, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                                     0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_bgra8_unorm[] = {0x57, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                                      0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
const uint8_t k_dx10_bgra8_srgb[] = {0x5B, 0, 0, 0, 3, 0, 0, 0, 0, 0,
                                     0, 0, 1, 0, 0, 0, 0, 0, 0, 0};

static std::string generate_header(int num_mipmaps, uint32_t w, uint32_t h,
                                   const char *format, const int comp_sel[4],
                                   uint32_t size, bool compressed, bool srgb) {
  const Mask rgba8[] = {{2, 0x000000ff}, {3, 0x0000ff00}, {4, 0x00ff0000},
                        {5, 0xff000000}, {1, 0}};
  const Mask bgra8[] = {{2, 0x00ff0000}, {3, 0x0000ff00}, {4, 0x000000ff},
                        {5, 0xff000000}, {1, 0}};
  const Mask bgr10a2[] = {{2, 0x3ff00000}, {3, 0x000ffc00}, {4, 0x000003ff},
                          {5, 0xc0000000}, {1, 0}};
  const Mask rgb565[] = {{2, 0x0000001f}, {3, 0x000007e0}, {4, 0x0000f800},
                         {5, 0}, {1, 0}};
  const Mask bgr565[] = {{2, 0x0000f800}, {3, 0x000007e0}, {4, 0x0000001f},
                         {5, 0}, {1, 0}};
  const Mask rgb5a1[] = {{2, 0x0000001f}, {3, 0x000003e0}, {4, 0x00007c00},
                         {5, 0x00008000}, {1, 0}};
  const Mask bgr5a1[] = {{2, 0x00007c00}, {3, 0x000003e0}, {4, 0x0000001f},
                         {5, 0x00008000}, {1, 0}};
  const Mask a1bgr5[] = {{2, 0x00008000}, {3, 0x00007c00}, {4, 0x000003e0},
                         {5, 0x0000001f}, {1, 0}};
  const Mask rgba4[] = {{2, 0x0000000f}, {3, 0x000000f0}, {4, 0x00000f00},
                        {5, 0x0000f000}, {1, 0}};
  const Mask abgr4[] = {{2, 0x0000f000}, {3, 0x00000f00}, {4, 0x000000f0},
                        {5, 0x0000000f}, {1, 0}};
  const Mask l8[] = {{2, 0x000000ff}, {3, 0}, {4, 0}, {5, 0}, {1, 0}};
  const Mask la8[] = {{2, 0x000000ff}, {3, 0x0000ff00}, {4, 0}, {5, 0}, {1, 0}};
  const Mask la4[] = {{2, 0x0000000f}, {3, 0x000000f0}, {4, 0}, {5, 0}, {1, 0}};

  bool luminance = false;
  bool rgb = false;
  bool has_alpha = true;
  bool known = false;
  uint32_t fmtbpp = 0;
  const Mask *masks = nullptr;
  int nmasks = 0;
  const uint8_t *dx10 = nullptr;

  if (std::strcmp(format, "rgba8") == 0) {
    rgb = true;
    masks = rgba8;
    nmasks = 5;
    fmtbpp = 4;
    known = true;
  } else if (std::strcmp(format, "bgra8") == 0) {
    rgb = true;
    masks = bgra8;
    nmasks = 5;
    fmtbpp = 4;
    known = true;
  } else if (std::strcmp(format, "bgr10a2") == 0) {
    rgb = true;
    masks = bgr10a2;
    nmasks = 5;
    fmtbpp = 4;
    known = true;
  } else if (std::strcmp(format, "rgb565") == 0) {
    rgb = true;
    masks = rgb565;
    nmasks = 5;
    fmtbpp = 2;
    has_alpha = false;
    known = true;
  } else if (std::strcmp(format, "bgr565") == 0) {
    rgb = true;
    masks = bgr565;
    nmasks = 5;
    fmtbpp = 2;
    has_alpha = false;
    known = true;
  } else if (std::strcmp(format, "rgb5a1") == 0) {
    rgb = true;
    masks = rgb5a1;
    nmasks = 5;
    fmtbpp = 2;
    known = true;
  } else if (std::strcmp(format, "bgr5a1") == 0) {
    rgb = true;
    masks = bgr5a1;
    nmasks = 5;
    fmtbpp = 2;
    known = true;
  } else if (std::strcmp(format, "a1bgr5") == 0) {
    rgb = true;
    masks = a1bgr5;
    nmasks = 5;
    fmtbpp = 2;
    known = true;
  } else if (std::strcmp(format, "rgba4") == 0) {
    rgb = true;
    masks = rgba4;
    nmasks = 5;
    fmtbpp = 2;
    known = true;
  } else if (std::strcmp(format, "abgr4") == 0) {
    rgb = true;
    masks = abgr4;
    nmasks = 5;
    fmtbpp = 2;
    known = true;
  } else if (std::strcmp(format, "l8") == 0) {
    luminance = true;
    masks = l8;
    nmasks = 5;
    fmtbpp = 1;
    if (comp_sel[3] != 2) has_alpha = false;
    known = true;
  } else if (std::strcmp(format, "la8") == 0) {
    luminance = true;
    masks = la8;
    nmasks = 5;
    fmtbpp = 2;
    known = true;
  } else if (std::strcmp(format, "la4") == 0) {
    luminance = true;
    masks = la4;
    nmasks = 5;
    fmtbpp = 1;
    known = true;
  } else if (std::strcmp(format, "BC1") == 0 ||
             std::strcmp(format, "BC2") == 0 ||
             std::strcmp(format, "BC3") == 0 ||
             std::strcmp(format, "BC4U") == 0 ||
             std::strcmp(format, "BC4S") == 0 ||
             std::strcmp(format, "BC5U") == 0 ||
             std::strcmp(format, "BC5S") == 0 ||
             std::strcmp(format, "BC6H_UF16") == 0 ||
             std::strcmp(format, "BC6H_SF16") == 0 ||
             std::strcmp(format, "BC7") == 0) {
    known = true;
  }
  if (!known) return {};

  // DX10 is required for sRGB variants of formats that have a DXGI sRGB enum,
  // and for BC4/BC5/BC6H (no classic fourcc).
  bool use_dx10 = false;
  if (std::strcmp(format, "BC4U") == 0 || std::strcmp(format, "BC4S") == 0 ||
      std::strcmp(format, "BC5U") == 0 || std::strcmp(format, "BC5S") == 0 ||
      std::strcmp(format, "BC6H_UF16") == 0 ||
      std::strcmp(format, "BC6H_SF16") == 0) {
    use_dx10 = true;
  } else if (srgb && (std::strcmp(format, "BC1") == 0 ||
                      std::strcmp(format, "BC2") == 0 ||
                      std::strcmp(format, "BC3") == 0 ||
                      std::strcmp(format, "BC7") == 0 ||
                      std::strcmp(format, "rgba8") == 0 ||
                      std::strcmp(format, "bgra8") == 0)) {
    use_dx10 = true;
  }

  uint32_t flags = 0x00000001 | 0x00001000 | 0x00000004 | 0x00000002;
  uint32_t caps = 0x00001000;
  if (num_mipmaps == 0) {
    num_mipmaps = 1;
  } else if (num_mipmaps != 1) {
    flags |= 0x00020000;
    caps |= 0x00000008 | 0x00400000;
  }

  uint32_t pflags = 0;
  bool alpha_only = false;
  char fourcc[4] = {0, 0, 0, 0};
  if (!compressed) {
    flags |= 0x00000008;  // DDSD_PITCH
    if (comp_sel[0] != 2 && comp_sel[1] != 2 &&
        comp_sel[2] != 2 && comp_sel[3] == 2) {
      alpha_only = true;
      pflags = 0x00000002;
    } else if (luminance) {
      pflags = 0x00020000;
    } else if (rgb) {
      pflags = 0x00000040;
    } else {
      return {};
    }
    if (has_alpha && !alpha_only) pflags |= 0x00000001;
    size = w * fmtbpp;

    // DX10 header requires DDPF_FOURCC; classic RGB/ALPHA flags must not be set.
    if (use_dx10) {
      pflags = 0x00000004;
      std::memcpy(fourcc, "DX10", 4);
      if (std::strcmp(format, "rgba8") == 0) {
        dx10 = srgb ? k_dx10_rgba8_srgb : k_dx10_rgba8_unorm;
      } else if (std::strcmp(format, "bgra8") == 0) {
        dx10 = srgb ? k_dx10_bgra8_srgb : k_dx10_bgra8_unorm;
      }
    }
  } else {
    flags |= 0x00080000;  // DDSD_LINEARSIZE
    pflags = 0x00000004;  // DDPF_FOURCC
    if (std::strcmp(format, "BC1") == 0) {
      if (use_dx10) {
        std::memcpy(fourcc, "DX10", 4);
        dx10 = srgb ? k_dx10_bc1_srgb : k_dx10_bc1_unorm;
      } else {
        std::memcpy(fourcc, "DXT1", 4);
      }
    } else if (std::strcmp(format, "BC2") == 0) {
      if (use_dx10) {
        std::memcpy(fourcc, "DX10", 4);
        dx10 = srgb ? k_dx10_bc2_srgb : k_dx10_bc2_unorm;
      } else {
        std::memcpy(fourcc, "DXT3", 4);
      }
    } else if (std::strcmp(format, "BC3") == 0) {
      if (use_dx10) {
        std::memcpy(fourcc, "DX10", 4);
        dx10 = srgb ? k_dx10_bc3_srgb : k_dx10_bc3_unorm;
      } else {
        std::memcpy(fourcc, "DXT5", 4);
      }
    } else if (std::strcmp(format, "BC4U") == 0) {
      std::memcpy(fourcc, "DX10", 4);
      dx10 = k_dx10_bc4u;
    } else if (std::strcmp(format, "BC4S") == 0) {
      std::memcpy(fourcc, "DX10", 4);
      dx10 = k_dx10_bc4s;
    } else if (std::strcmp(format, "BC5U") == 0) {
      std::memcpy(fourcc, "DX10", 4);
      dx10 = k_dx10_bc5u;
    } else if (std::strcmp(format, "BC5S") == 0) {
      std::memcpy(fourcc, "DX10", 4);
      dx10 = k_dx10_bc5s;
    } else if (std::strcmp(format, "BC6H_UF16") == 0) {
      std::memcpy(fourcc, "DX10", 4);
      dx10 = k_dx10_bc6u;
    } else if (std::strcmp(format, "BC6H_SF16") == 0) {
      std::memcpy(fourcc, "DX10", 4);
      dx10 = k_dx10_bc6s;
    } else if (std::strcmp(format, "BC7") == 0) {
      std::memcpy(fourcc, "DX10", 4);
      dx10 = srgb ? k_dx10_bc7_srgb : k_dx10_bc7_unorm;
    }
  }

  std::string hdr(128, '\0');
  std::memcpy(&hdr[0], "DDS ", 4);
  poke_u32_le(hdr, 4, 124);
  poke_u32_le(hdr, 8, flags);
  poke_u32_le(hdr, 12, h);
  poke_u32_le(hdr, 16, w);
  poke_u32_le(hdr, 20, size);
  poke_u32_le(hdr, 28, static_cast<uint32_t>(num_mipmaps));
  poke_u32_le(hdr, 76, 32);
  poke_u32_le(hdr, 80, pflags);
  if (compressed || use_dx10) {
    std::memcpy(&hdr[84], fourcc, 4);
  } else {
    poke_u32_le(hdr, 88, fmtbpp << 3);
    poke_u32_le(hdr, 92, mask_of(masks, nmasks, comp_sel[0], 2));
    poke_u32_le(hdr, 96, mask_of(masks, nmasks, comp_sel[1], 3));
    poke_u32_le(hdr, 100, mask_of(masks, nmasks, comp_sel[2], 4));
    poke_u32_le(hdr, 104, mask_of(masks, nmasks, comp_sel[3], 5));
  }
  poke_u32_le(hdr, 108, caps);
  if (dx10) hdr.append(reinterpret_cast<const char *>(dx10), 20);
  return hdr;
}

static uint32_t read_u32_le(std::string_view d, size_t off) {
  uint32_t raw = 0;
  std::memcpy(&raw, d.data() + off, 4);
  return le_to_host_u32(raw);
}

static bool mask_abgr8(uint32_t m, int &s) {
  switch (m) {
    case 0x000000ff: s = 2; return true;
    case 0x0000ff00: s = 3; return true;
    case 0x00ff0000: s = 4; return true;
    case 0xff000000u: s = 5; return true;
    case 0: s = 1; return true;
    default: return false;
  }
}
static bool mask_bgr8(uint32_t m, int &s) {
  switch (m) {
    case 0x000000ff: s = 2; return true;
    case 0x0000ff00: s = 3; return true;
    case 0x00ff0000: s = 4; return true;
    case 0: s = 1; return true;
    default: return false;
  }
}
static bool mask_a2rgb10(uint32_t m, int &s) {
  switch (m) {
    case 0x3ff00000: s = 2; return true;
    case 0x000ffc00: s = 3; return true;
    case 0x000003ff: s = 4; return true;
    case 0xc0000000u: s = 5; return true;
    case 0: s = 1; return true;
    default: return false;
  }
}
static bool mask_bgr565(uint32_t m, int &s) {
  switch (m) {
    case 0x1f: s = 2; return true;
    case 0x7e0: s = 3; return true;
    case 0xf800: s = 4; return true;
    case 0: s = 1; return true;
    default: return false;
  }
}
static bool mask_a1bgr5(uint32_t m, int &s) {
  switch (m) {
    case 0x1f: s = 2; return true;
    case 0x3e0: s = 3; return true;
    case 0x7c00: s = 4; return true;
    case 0x8000: s = 5; return true;
    case 0: s = 1; return true;
    default: return false;
  }
}
static bool mask_abgr4(uint32_t m, int &s) {
  switch (m) {
    case 0xf: s = 2; return true;
    case 0xf0: s = 3; return true;
    case 0xf00: s = 4; return true;
    case 0xf000: s = 5; return true;
    case 0: s = 1; return true;
    default: return false;
  }
}
static bool mask_l8(uint32_t m, int &s) {
  switch (m) {
    case 0xff: s = 2; return true;
    case 0: s = 1; return true;
    default: return false;
  }
}
static bool mask_a8l8(uint32_t m, int &s) {
  switch (m) {
    case 0xff: s = 2; return true;
    case 0xff00: s = 3; return true;
    case 0: s = 1; return true;
    default: return false;
  }
}
static bool mask_a4l4(uint32_t m, int &s) {
  switch (m) {
    case 0xf: s = 2; return true;
    case 0xf0: s = 3; return true;
    case 0: s = 1; return true;
    default: return false;
  }
}

template <typename Fn>
static bool map4(uint32_t c0, uint32_t c1, uint32_t c2,
                 uint32_t c3, Fn fn, int sel[4]) {
  return fn(c0, sel[0]) && fn(c1, sel[1]) && fn(c2, sel[2]) && fn(c3, sel[3]);
}

enum class DdsStatus { Ok, BadFile, BadFormat };

enum class ReplaceResult {
  Ok = 0,
  NotFound,
  UnsupportedFile,
  UnsupportedFormat,
};

struct DdsImage {
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t format = 0;
  uint32_t data_size = 0;
  int comp_sel[4] = {2, 3, 4, 5};
  int num_mips = 0;
  std::string data;
};

static uint64_t mip_tail_size(uint32_t width, uint32_t height,
                              uint32_t bpp, int num_mips, bool compressed) {
  if (num_mips <= 0) return 0;
  uint64_t size = 0;
  for (int i = 0; i < num_mips; ++i) {
    int level = i + 1;
    uint32_t w = 1;
    uint32_t h = 1;
    if (level < 31) {
      w = width >> level;
      h = height >> level;
    } else {
      w = 0;
      h = 0;
    }
    if (w == 0) w = 1;
    if (h == 0) h = 1;
    if (compressed) {
      size += static_cast<uint64_t>((w + 3) >> 2) * ((h + 3) >> 2) * bpp;
    } else {
      size += static_cast<uint64_t>(w) * h * bpp;
    }
  }
  return size;
}

static std::string rgb8_to_rgbx8(const std::string &data) {
  size_t pixels = data.size() / 3;
  std::string out(pixels * 4, '\0');
  for (size_t i = 0; i < pixels; ++i) {
    out[4 * i + 0] = data[3 * i + 0];
    out[4 * i + 1] = data[3 * i + 1];
    out[4 * i + 2] = data[3 * i + 2];
    out[4 * i + 3] = static_cast<char>(0xFF);
  }
  return out;
}

static bool same_bytes(std::string_view d, size_t off,
                       const uint8_t *p, size_t n) {
  if (off + n > d.size()) return false;
  return std::memcmp(d.data() + off, p, n) == 0;
}

// srgb=true  forces sRGB BNTX type for color formats that are UNORM in the
// DDS (classic DXT1/3/5/RGBA8 and DX10 BC1/2/3/7 UNORM, RGBA8 UNORM).
// srgb=false keeps those as UNORM. Explicit DX10 *_SRGB is never downgraded.
static DdsStatus read_dds(std::string_view in, bool srgb, DdsImage &img) {
  img = DdsImage();
  if (in.size() < 0x80 || std::memcmp(in.data(), "DDS ", 4) != 0)
    return DdsStatus::BadFile;

  img.width = read_u32_le(in, 16);
  img.height = read_u32_le(in, 12);
  uint32_t pflags = read_u32_le(in, 80);
  uint32_t bpp = read_u32_le(in, 88) >> 3;
  uint32_t channel0 = read_u32_le(in, 92);
  uint32_t channel1 = read_u32_le(in, 96);
  uint32_t channel2 = read_u32_le(in, 100);
  uint32_t channel3 = read_u32_le(in, 104);
  uint32_t caps = read_u32_le(in, 108);
  char fourcc[4] = {0, 0, 0, 0};
  std::memcpy(fourcc, in.data() + 84, 4);

  if (caps != 0x1000 && caps != 0x401008) return DdsStatus::BadFile;

  bool compressed = false;
  bool luminance = false;
  bool rgb = false;
  bool has_alpha = false;
  if (pflags == 4) {
    compressed = true;
  } else if (pflags == 0x20000 || pflags == 2) {
    luminance = true;
  } else if (pflags == 0x20001) {
    luminance = true;
    has_alpha = true;
  } else if (pflags == 0x40) {
    rgb = true;
  } else if (pflags == 0x41) {
    rgb = true;
    has_alpha = true;
  } else {
    return DdsStatus::BadFile;
  }

  size_t head_size = 0x80;
  uint32_t dxgi = 0;
  if (std::memcmp(fourcc, "DX10", 4) == 0) {
    // DX10 is valid for both compressed and uncompressed formats.
    head_size = 0x94;
    if (in.size() < 132) return DdsStatus::BadFile;
    dxgi = read_u32_le(in, 128);
    // Uncompressed DXGI formats we support.
    if (dxgi == 0x1C || dxgi == 0x1D || dxgi == 0x57 || dxgi == 0x5B) {
      compressed = false;
    } else {
      compressed = true;
    }
  }

  img.format = 0;
  img.comp_sel[0] = 2;
  img.comp_sel[1] = 3;
  img.comp_sel[2] = 4;
  img.comp_sel[3] = 5;

  uint64_t size = 0;
  if (compressed) {
    if (std::memcmp(fourcc, "DXT1", 4) == 0) {
      img.format = srgb ? 0x1a06 : 0x1a01;
      bpp = 8;
    } else if (std::memcmp(fourcc, "DXT3", 4) == 0) {
      img.format = srgb ? 0x1b06 : 0x1b01;
      bpp = 16;
    } else if (std::memcmp(fourcc, "DXT5", 4) == 0) {
      img.format = srgb ? 0x1c06 : 0x1c01;
      bpp = 16;
    } else if (std::memcmp(fourcc, "BC4U", 4) == 0 ||
               std::memcmp(fourcc, "ATI1", 4) == 0) {
      img.format = 0x1d01;
      bpp = 8;
      img.comp_sel[0] = 2;
      img.comp_sel[1] = 2;
      img.comp_sel[2] = 2;
      img.comp_sel[3] = 1;
    } else if (std::memcmp(fourcc, "BC4S", 4) == 0) {
      img.format = 0x1d02;
      bpp = 8;
      img.comp_sel[0] = 2;
      img.comp_sel[1] = 2;
      img.comp_sel[2] = 2;
      img.comp_sel[3] = 1;
    } else if (std::memcmp(fourcc, "BC5U", 4) == 0 ||
               std::memcmp(fourcc, "ATI2", 4) == 0) {
      img.format = 0x1e01;
      bpp = 16;
      img.comp_sel[0] = 2;
      img.comp_sel[1] = 3;
      img.comp_sel[2] = 0;
      img.comp_sel[3] = 1;
    } else if (std::memcmp(fourcc, "BC5S", 4) == 0) {
      img.format = 0x1e02;
      bpp = 16;
      img.comp_sel[0] = 2;
      img.comp_sel[1] = 3;
      img.comp_sel[2] = 0;
      img.comp_sel[3] = 1;
    } else if (std::memcmp(fourcc, "DX10", 4) == 0) {
      if (same_bytes(in, 128, k_dx10_bc1_srgb, 20)) {
        img.format = 0x1a06;
        bpp = 8;
      } else if (same_bytes(in, 128, k_dx10_bc1_unorm, 20)) {
        img.format = srgb ? 0x1a06 : 0x1a01;
        bpp = 8;
      } else if (same_bytes(in, 128, k_dx10_bc2_srgb, 20)) {
        img.format = 0x1b06;
        bpp = 16;
      } else if (same_bytes(in, 128, k_dx10_bc2_unorm, 20)) {
        img.format = srgb ? 0x1b06 : 0x1b01;
        bpp = 16;
      } else if (same_bytes(in, 128, k_dx10_bc3_srgb, 20)) {
        img.format = 0x1c06;
        bpp = 16;
      } else if (same_bytes(in, 128, k_dx10_bc3_unorm, 20)) {
        img.format = srgb ? 0x1c06 : 0x1c01;
        bpp = 16;
      } else if (same_bytes(in, 128, k_dx10_bc4u, 20)) {
        img.format = 0x1d01;
        bpp = 8;
        img.comp_sel[0] = 2;
        img.comp_sel[1] = 2;
        img.comp_sel[2] = 2;
        img.comp_sel[3] = 1;
      } else if (same_bytes(in, 128, k_dx10_bc4s, 20)) {
        img.format = 0x1d02;
        bpp = 8;
        img.comp_sel[0] = 2;
        img.comp_sel[1] = 2;
        img.comp_sel[2] = 2;
        img.comp_sel[3] = 1;
      } else if (same_bytes(in, 128, k_dx10_bc5u, 20)) {
        img.format = 0x1e01;
        bpp = 16;
        img.comp_sel[0] = 2;
        img.comp_sel[1] = 3;
        img.comp_sel[2] = 0;
        img.comp_sel[3] = 1;
      } else if (same_bytes(in, 128, k_dx10_bc5s, 20)) {
        img.format = 0x1e02;
        bpp = 16;
        img.comp_sel[0] = 2;
        img.comp_sel[1] = 3;
        img.comp_sel[2] = 0;
        img.comp_sel[3] = 1;
      } else if (same_bytes(in, 128, k_dx10_bc6u, 20)) {
        img.format = 0x1f0a;
        bpp = 16;
      } else if (same_bytes(in, 128, k_dx10_bc6s, 20)) {
        img.format = 0x1f05;
        bpp = 16;
      } else if (same_bytes(in, 128, k_dx10_bc7_srgb, 20)) {
        img.format = 0x2006;
        bpp = 16;
      } else if (same_bytes(in, 128, k_dx10_bc7_unorm, 20)) {
        img.format = srgb ? 0x2006 : 0x2001;
        bpp = 16;
      }
    }
    size = (static_cast<uint64_t>(img.width + 3) >> 2) *
           (static_cast<uint64_t>(img.height + 3) >> 2) * bpp;
  } else {
    if (std::memcmp(fourcc, "DX10", 4) == 0) {
      // Uncompressed DX10: map previously-read dxgiFormat.
      bpp = 4;
      img.comp_sel[0] = 2;
      img.comp_sel[1] = 3;
      img.comp_sel[2] = 4;
      img.comp_sel[3] = 5;
      if (dxgi == 0x1D) {          // R8G8B8A8_UNORM_SRGB
        img.format = 0xb06;
      } else if (dxgi == 0x1C) {   // R8G8B8A8_UNORM
        img.format = srgb ? 0xb06 : 0xb01;
      } else if (dxgi == 0x5B) {   // B8G8R8A8_UNORM_SRGB
        img.format = 0xc06;
      } else if (dxgi == 0x57) {   // B8G8R8A8_UNORM
        img.format = 0xc01;
      } else {
        return DdsStatus::BadFormat;
      }
    } else if (luminance) {
      if (has_alpha) {
        if (bpp == 2 && map4(channel0, channel1, channel2, channel3,
                             mask_a8l8, img.comp_sel)) {
          img.format = 0x901;
        } else if (bpp == 1 &&
                   map4(channel0, channel1, channel2, channel3,
                        mask_a4l4, img.comp_sel)) {
          img.format = 0x101;
        }
      } else if (bpp == 1 &&
                 map4(channel0, channel1, channel2, channel3,
                      mask_l8, img.comp_sel)) {
        img.format = 0x201;
      }
    } else if (rgb) {
      if (has_alpha) {
        if (bpp == 4) {
          if (map4(channel0, channel1, channel2, channel3,
                   mask_abgr8, img.comp_sel)) {
            img.format = 0xb01;
          } else if (map4(channel0, channel1, channel2, channel3,
                          mask_a2rgb10, img.comp_sel)) {
            img.format = 0xe01;
          }
        } else if (bpp == 2) {
          if (map4(channel0, channel1, channel2, channel3,
                   mask_a1bgr5, img.comp_sel)) {
            img.format = 0x501;
          } else if (map4(channel0, channel1, channel2, channel3,
                          mask_abgr4, img.comp_sel)) {
            img.format = 0x301;
          }
        }
      } else {
        if (channel3 == 0 && bpp == 3 &&
            map4(channel0, channel1, channel2, 0, mask_bgr8, img.comp_sel)) {
          img.format = 0xb01;
          img.comp_sel[3] = 1;
        }
        if (bpp == 2 && map4(channel0, channel1, channel2, channel3,
                             mask_bgr565, img.comp_sel)) {
          img.format = 0x701;
        }
      }
    }
    size = static_cast<uint64_t>(img.width) * img.height * bpp;
  }

  int num_mips = 0;
  uint64_t mip_size = 0;
  if (caps == 0x401008) {
    uint32_t declared = read_u32_le(in, 28);
    num_mips = static_cast<int>(declared) - 1;
    mip_size = mip_tail_size(img.width, img.height, bpp, num_mips, compressed);
  }
  img.num_mips = num_mips;

  if (head_size + size + mip_size > in.size()) return DdsStatus::BadFile;
  if (img.format == 0) return DdsStatus::BadFile;

  img.data.assign(in.data() + head_size, static_cast<size_t>(size + mip_size));
  if ((img.format == 0xb01 || img.format == 0xb06) && bpp == 3) {
    img.data = rgb8_to_rgbx8(img.data);
    bpp += 1;
    size = static_cast<uint64_t>(img.width) * img.height * bpp;
  }
  if (size > std::numeric_limits<uint32_t>::max()) return DdsStatus::BadFile;
  img.data_size = static_cast<uint32_t>(size);
  if ((img.width == 0 || img.data_size == 0) && img.data.empty())
    return DdsStatus::BadFile;
  if (!format_supported(img.format)) return DdsStatus::BadFormat;
  return DdsStatus::Ok;
}

struct StrEntry {
  uint64_t pos = 0;
  uint16_t size = 0;
  std::string raw;
  std::string text;
};

struct StringTable {
  uint64_t pos = 0;
  uint32_t count = 0;
  std::vector<StrEntry> entries;

  int index_of_pos(int64_t item) const {
    for (size_t i = 0; i < entries.size(); ++i) {
      if (static_cast<int64_t>(entries[i].pos) == item)
        return static_cast<int>(i);
    }
    return -1;
  }

  uint64_t pos_from_index(int index) const {
    if (index < 0) return pos + 4;
    return entries[static_cast<size_t>(index)].pos;
  }
};

struct DictEntry {
  uint32_t reference_bit = 0;
  uint16_t left = 0;
  uint16_t right = 0;
  int str_idx = -1;
};

struct TexDict {
  uint64_t pos = 0;
  char magic[4] = {0, 0, 0, 0};
  uint32_t count = 0;
  std::vector<DictEntry> entries;
};

struct Texture {
  int name_idx = 0;
  std::string name;
  uint8_t dim = 0;
  uint16_t tile_mode = 0;
  uint16_t swizzle = 0;
  uint16_t num_mips = 0;
  uint16_t num_samples = 0;
  uint32_t format = 0;
  uint32_t access_flags = 0;
  int32_t width = 0;
  int32_t height = 0;
  int32_t depth = 0;
  uint32_t array_length = 0;
  uint32_t texture_layout2 = 0;
  uint32_t image_size = 0;
  uint32_t alignment = 0;
  int comp_sel[4] = {0, 0, 0, 0};
  uint8_t img_dim = 0;
  int read_tex_layout = 0;
  int sparse_binding = 0;
  int sparse_residency = 0;
  int block_height_log2 = 0;
  std::vector<int64_t> mip_offsets;
  std::string data;
};

struct RelocEntry {
  uint32_t pos = 0;
  uint8_t padding_count = 0;
  std::vector<std::vector<uint32_t>> structs;
};

struct RelocBlock {
  uint64_t base_ptr = 0;
  uint32_t pos = 0;
  uint32_t size = 0;
  int32_t entry_idx = 0;
  int32_t entry_count = 0;
};

static void push_reloc(std::vector<RelocEntry> &entries, uint32_t pos,
                       std::vector<std::vector<uint32_t>> structs,
                       uint8_t padding_count = 0) {
  RelocEntry e;
  e.pos = pos;
  e.padding_count = padding_count;
  e.structs = std::move(structs);
  entries.push_back(std::move(e));
}

static void add_reloc_run(std::vector<RelocEntry> &entries,
                          uint64_t &pos, int count) {
  while (count > 0) {
    int n = std::min(count, 0xFF);
    std::vector<uint32_t> group;
    group.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
      group.push_back(static_cast<uint32_t>(pos + static_cast<uint64_t>(i) * 8));
    }
    push_reloc(entries, static_cast<uint32_t>(pos), {std::move(group)});
    pos += static_cast<uint64_t>(n) * 8;
    count -= 0xFF;
  }
}

static std::string write_block_header(const char *magic, uint32_t size0,
                                      uint32_t size1, bool le) {
  std::string out;
  Writer w{out, le};
  w.raw(magic, 4);
  w.u32(size0);
  w.u32(size1);
  w.z(4);
  return out;
}

// Updates entry.pos; returns the table body (count + entries, no _STR header).
static std::string write_string_table_body(StringTable &strings, bool le) {
  std::string out;
  Writer w{out, le};
  w.u32(strings.count);
  w.z(4);
  uint64_t ep = strings.pos + 8;
  for (uint32_t i = 0; i < strings.count; ++i) {
    StrEntry &entry = strings.entries[i];
    entry.pos = ep;
    w.u16(static_cast<uint16_t>(entry.raw.size()));
    w.raw(entry.raw);
    w.u8(0);
    ep += static_cast<uint64_t>(entry.raw.size()) + 3;
    uint64_t aligned = ((ep - 1) | 1ull) + 1ull;
    w.z(static_cast<size_t>(aligned - ep));
    ep = aligned;
  }
  return out;
}

// Returns pad + body. Updates dict.pos to the aligned address.
static std::string write_dict_bytes(TexDict &dict, const StringTable &strings,
                                    bool le) {
  uint64_t aligned = round_up_bits(dict.pos, 8);
  std::string pad(static_cast<size_t>(aligned - dict.pos), '\0');
  dict.pos = aligned;

  std::string body;
  Writer w{body, le};
  w.raw(dict.magic, 4);
  w.u32(dict.count);
  for (const DictEntry &e : dict.entries) {
    // Root entry uses str_idx == -1 (maps to strings.pos + 4).
    if (e.str_idx < -1 ||
        (e.str_idx >= 0 &&
         static_cast<size_t>(e.str_idx) >= strings.entries.size())) {
      return {};
    }
    w.u32(e.reference_bit);
    w.u16(e.left);
    w.u16(e.right);
    w.i64(static_cast<int64_t>(strings.pos_from_index(e.str_idx)));
  }
  return pad + body;
}

static std::string save_texture_info(const Texture &tex, bool le) {
  std::string bytes;
  Writer w{bytes, le};
  uint32_t comp = (static_cast<uint32_t>(tex.comp_sel[3]) << 24) |
                  (static_cast<uint32_t>(tex.comp_sel[2]) << 16) |
                  (static_cast<uint32_t>(tex.comp_sel[1]) << 8) |
                  static_cast<uint32_t>(tex.comp_sel[0]);
  uint32_t texture_layout = 0;
  if (tex.read_tex_layout) {
    texture_layout = (static_cast<uint32_t>(tex.sparse_residency) << 5) |
                     (static_cast<uint32_t>(tex.sparse_binding) << 4) |
                     static_cast<uint32_t>(tex.block_height_log2 & 7);
  }
  uint32_t flags = (static_cast<uint32_t>(tex.sparse_residency) << 2) |
                   (static_cast<uint32_t>(tex.sparse_binding) << 1) |
                   static_cast<uint32_t>(tex.read_tex_layout);

  // name / parent / ptrs / user / tex /
  // texview / desc / userdict are filled by save().
  w.u8(static_cast<uint8_t>(flags));
  w.u8(tex.dim);
  w.u16(tex.tile_mode);
  w.u16(tex.swizzle);
  w.u16(tex.num_mips);
  w.u16(tex.num_samples);
  w.u16(0);
  w.u32(tex.format);
  w.u32(tex.access_flags);
  w.i32(tex.width);
  w.i32(tex.height);
  w.i32(tex.depth);
  w.u32(tex.array_length);
  w.u32(texture_layout);
  w.u32(tex.texture_layout2);
  w.z(20);
  w.u32(tex.image_size);
  w.u32(tex.alignment);
  w.u32(comp);
  w.u8(tex.img_dim);
  w.z(3);
  return bytes;
}

// Appends BRTI + texture info + pointer table for one texture;
// updates reloc and data body.
static bool append_texture_block(std::string &info_blks,
                                 std::string &data_blk_body,
                                 std::vector<RelocEntry> &entries,
                                 const Texture &tex, uint64_t info_pos,
                                 uint64_t data_pos, size_t tex_index,
                                 size_t tex_total,
                                 const std::string &data_blk_align,
                                 const StringTable &strings, bool le,
                                 uint64_t &out_tex_pos) {
  if (tex.name_idx < 0 ||
    static_cast<size_t>(tex.name_idx) >= strings.entries.size()) {
    return false;
  }

  uint64_t tpos = info_pos + info_blks.size() + 16;
  out_tex_pos = tpos;

  push_reloc(entries, static_cast<uint32_t>(tpos + 0x50),
             {{static_cast<uint32_t>(tpos + 0x50),
               static_cast<uint32_t>(tpos + 0x58),
               static_cast<uint32_t>(tpos + 0x60)}});
  push_reloc(entries, static_cast<uint32_t>(tpos + 0x70),
             {{static_cast<uint32_t>(tpos + 0x70),
               static_cast<uint32_t>(tpos + 0x78)}});

  uint32_t info_size = static_cast<uint32_t>(0x2A0u + 8u * tex.num_mips);
  if (tex_index + 1 == tex_total) {
    info_size += static_cast<uint32_t>(data_blk_align.size());
  }
  info_blks += write_block_header("BRTI", info_size, info_size, le);
  info_blks += save_texture_info(tex, le);

  {
    Writer w{info_blks, le};
    w.i64(static_cast<int64_t>(strings.pos_from_index(tex.name_idx)));
    w.i64(0x20);
    w.i64(static_cast<int64_t>(tpos + 0x290));
    w.i64(0);
    w.i64(static_cast<int64_t>(tpos + 0x90));
    w.i64(static_cast<int64_t>(tpos + 0x190));
    w.i64(0);
    w.i64(0);
    w.z(0x200);
  }

  uint64_t cursor = data_pos + data_blk_body.size();
  uint64_t aligned = round_up_bits(cursor, tex.alignment ? tex.alignment : 1);
  data_blk_body.append(static_cast<size_t>(aligned - cursor), '\0');
  cursor = aligned;

  {
    Writer w{info_blks, le};
    for (int64_t offset : tex.mip_offsets) {
      w.i64(static_cast<int64_t>(cursor) + offset);
    }
  }
  data_blk_body += tex.data;
  return true;
}

static std::string write_reloc_table(uint32_t reloc_addr,
                                     const std::vector<RelocBlock> &blocks,
                                     const std::vector<RelocEntry> &entries,
                                     bool le) {
  std::string out;
  Writer w{out, le};
  w.raw("_RLT", 4);
  w.u32(reloc_addr);
  w.u32(2);
  w.z(4);
  for (const RelocBlock &b : blocks) {
    w.u64(b.base_ptr);
    w.u32(b.pos);
    w.u32(b.size);
    w.i32(b.entry_idx);
    w.i32(b.entry_count);
  }
  for (const RelocEntry &e : entries) {
    uint16_t struct_count = static_cast<uint16_t>(e.structs.size());
    uint8_t offset_count = 0;
    if (!e.structs.empty())
      offset_count = static_cast<uint8_t>(e.structs[0].size());
    w.u32(e.pos);
    w.u16(struct_count);
    w.u8(offset_count);
    w.u8(e.padding_count);
  }
  return out;
}

static std::string write_file_header(uint32_t version, uint8_t alignment_shift,
                                     uint8_t target_addr_size,
                                     uint32_t file_name_addr, uint16_t flag,
                                     uint16_t first_blk_addr,
                                     uint32_t reloc_addr,
                                     uint32_t file_size, bool le) {
  std::string header;
  Writer w{header, le};
  static const char k_magic[8] = {'B', 'N', 'T', 'X', 0, 0, 0, 0};
  w.raw(k_magic, 8);
  w.u32(version);
  w.u16(0xFEFF);
  w.u8(alignment_shift);
  w.u8(target_addr_size);
  w.u32(file_name_addr);
  w.u16(flag);
  w.u16(first_blk_addr);
  w.u32(reloc_addr);
  w.u32(file_size);
  return header;
}

struct Bntx::Impl {
  bool little = true;
  uint32_t version = 0;
  uint8_t alignment_shift = 0;
  uint8_t target_addr_size = 0;
  uint32_t file_name_addr = 0;
  uint16_t flag = 0;
  uint16_t first_blk_addr = 0;
  uint32_t reloc_addr = 0;
  uint32_t file_size = 0;
  int name_idx = 0;
  std::string name;
  std::string target;
  uint32_t tex_count = 0;
  char str_magic[4] = {'_', 'S', 'T', 'R'};
  StringTable strings;
  TexDict dict;
  std::vector<Texture> textures;

  int load(std::string_view data);
  bool save(std::string &out);
  bool extract(size_t index, std::string &out) const;
  bool replace_named(const std::string &texture_name,
                     std::string_view dds_bytes, bool srgb);

  bool raw_mips(const Texture &tex, std::vector<std::string> &mips,
                uint32_t &blk_w, uint32_t &blk_h) const;
  ReplaceResult replace_one(Texture &tex, const DdsImage &dds) const;
};

int Bntx::Impl::load(std::string_view data) {
  if (data.size() < 14) return 1;
  unsigned char b0 = static_cast<unsigned char>(data[12]);
  unsigned char b1 = static_cast<unsigned char>(data[13]);
  if (b0 == 0xFF && b1 == 0xFE) {
    little = true;
  } else if (b0 == 0xFE && b1 == 0xFF) {
    little = false;
  } else {
    return 1;
  }
  if (data.size() < 32) return 6;
  static const char k_magic[8] = {'B', 'N', 'T', 'X', 0, 0, 0, 0};
  if (std::memcmp(data.data(), k_magic, 8) != 0) return 2;

  Reader r{data, little};
  if (!r.u32(8, version) || !r.u8(14, alignment_shift) ||
      !r.u8(15, target_addr_size) || !r.u32(16, file_name_addr) ||
      !r.u16(20, flag) || !r.u16(22, first_blk_addr) ||
      !r.u32(24, reloc_addr) || !r.u32(28, file_size)) {
    return 6;
  }
  if (!r.bytes(32, 4, target)) return 6;
  if (target != "NX  " && target != "Gen ") return 3;
  if (!r.u32(36, tex_count)) return 6;

  int64_t info_ptrs = 0;
  int64_t dict_addr = 0;
  if (!r.i64(40, info_ptrs) || !r.i64(56, dict_addr)) return 6;

  if (static_cast<size_t>(first_blk_addr) + 16 > data.size()) return 6;
  std::string magic;
  if (!r.bytes(first_blk_addr, 4, magic) || magic.size() != 4) return 6;
  if (magic != "_STR") return 4;
  std::memcpy(str_magic, magic.data(), 4);

  size_t str_pos = static_cast<size_t>(first_blk_addr) + 16;
  uint32_t str_count = 0;
  if (!r.u32(str_pos, str_count)) return 6;
  if (str_count > data.size()) return 6;
  strings.pos = str_pos;
  strings.count = str_count;
  strings.entries.clear();
  size_t ep = str_pos + 8;
  for (uint32_t i = 0; i < str_count; ++i) {
    uint16_t sz = 0;
    if (!r.u16(ep, sz)) return 6;
    if (ep + 2 + static_cast<size_t>(sz) > data.size()) return 6;
    StrEntry entry;
    entry.pos = ep;
    entry.size = sz;
    entry.raw.assign(data.data() + ep + 2, sz);
    entry.text = decode_name(entry.raw);
    uint64_t next = static_cast<uint64_t>(ep) + sz + 3;
    next = ((next - 1) | 1ull) + 1ull;
    ep = static_cast<size_t>(next);
    strings.entries.push_back(std::move(entry));
  }

  name_idx = strings.index_of_pos(static_cast<int64_t>(file_name_addr) - 2);
  if (name_idx < 0) return 5;
  name = strings.entries[static_cast<size_t>(name_idx)].text;

  if (dict_addr < 0 || static_cast<uint64_t>(dict_addr) > data.size()) return 6;
  size_t dpos = static_cast<size_t>(dict_addr);
  std::string dmagic;
  if (!r.bytes(dpos, 4, dmagic)) return 6;
  std::memcpy(dict.magic, dmagic.data(), 4);
  if (!r.u32(dpos + 4, dict.count)) return 6;
  if (static_cast<uint64_t>(dict.count) + 1 > data.size() / 16) return 6;
  dict.pos = static_cast<uint64_t>(dpos);
  dict.entries.clear();
  size_t dent = dpos + 8;
  for (uint32_t i = 0; i < dict.count + 1; ++i) {
    DictEntry e;
    int64_t addr = 0;
    if (!r.u32(dent, e.reference_bit) || !r.u16(dent + 4, e.left) ||
        !r.u16(dent + 6, e.right) || !r.i64(dent + 8, addr)) {
      return 6;
    }
    if (i == 0) {
      e.str_idx = -1;
    } else {
      e.str_idx = strings.index_of_pos(addr);
      if (e.str_idx < 0) return 5;
    }
    dict.entries.push_back(e);
    dent += 16;
  }

  textures.clear();
  textures.reserve(tex_count);
  if (info_ptrs < 0) return 6;
  for (uint32_t i = 0; i < tex_count; ++i) {
    int64_t pos = 0;
    size_t poff = static_cast<size_t>(info_ptrs) + static_cast<size_t>(i) * 8;
    if (!r.i64(poff, pos)) return 6;
    if (pos < 0 || static_cast<uint64_t>(pos) + 4 > data.size()) return 6;
    if (std::memcmp(data.data() + pos, "BRTI", 4) != 0) return 4;
    size_t b = static_cast<size_t>(pos) + 16;
    if (b + 0x90 > data.size()) return 6;

    Texture tex;
    uint8_t flags = 0;
    uint32_t comp = 0;
    uint32_t layout = 0;
    int64_t name_addr = 0;
    int64_t ptrs_addr = 0;
    if (!r.u8(b + 0x00, flags) || !r.u8(b + 0x01, tex.dim) ||
        !r.u16(b + 0x02, tex.tile_mode) || !r.u16(b + 0x04, tex.swizzle) ||
        !r.u16(b + 0x06, tex.num_mips) || !r.u16(b + 0x08, tex.num_samples) ||
        !r.u32(b + 0x0c, tex.format) || !r.u32(b + 0x10, tex.access_flags) ||
        !r.i32(b + 0x14, tex.width) || !r.i32(b + 0x18, tex.height) ||
        !r.i32(b + 0x1c, tex.depth) || !r.u32(b + 0x20, tex.array_length) ||
        !r.u32(b + 0x24, layout) || !r.u32(b + 0x28, tex.texture_layout2) ||
        !r.u32(b + 0x40, tex.image_size) || !r.u32(b + 0x44, tex.alignment) ||
        !r.u32(b + 0x48, comp) || !r.u8(b + 0x4c, tex.img_dim) ||
        !r.i64(b + 0x50, name_addr) || !r.i64(b + 0x60, ptrs_addr)) {
      return 6;
    }
    tex.comp_sel[0] = static_cast<int>(comp & 0xff);
    tex.comp_sel[1] = static_cast<int>((comp >> 8) & 0xff);
    tex.comp_sel[2] = static_cast<int>((comp >> 16) & 0xff);
    tex.comp_sel[3] = static_cast<int>((comp >> 24) & 0xff);
    tex.read_tex_layout = flags & 1;
    tex.sparse_binding = flags & 2;
    tex.sparse_residency = flags & 4;
    tex.block_height_log2 = static_cast<int>(layout & 7);

    tex.name_idx = strings.index_of_pos(name_addr);
    if (tex.name_idx < 0) return 5;
    tex.name = strings.entries[static_cast<size_t>(tex.name_idx)].text;

    if (ptrs_addr < 0) return 6;
    int64_t first = 0;
    if (!r.i64(static_cast<size_t>(ptrs_addr), first)) return 6;
    tex.mip_offsets.clear();
    tex.mip_offsets.push_back(0);
    for (uint16_t m = 1; m < tex.num_mips; ++m) {
      int64_t mp = 0;
      if (!r.i64(static_cast<size_t>(ptrs_addr) +
                 static_cast<size_t>(m) * 8, mp))
        return 6;
      tex.mip_offsets.push_back(mp - first);
    }
    if (first < 0) return 6;
    size_t off = static_cast<size_t>(first);
    size_t n = tex.image_size;
    if (off > data.size()) {
      n = 0;
    } else if (n > data.size() - off) {
      n = data.size() - off;
    }
    tex.data.assign(data.data() + off, n);
    textures.push_back(std::move(tex));
  }

  if (static_cast<uint64_t>(reloc_addr) + 16 > data.size()) return 6;
  std::string rmagic;
  if (!r.bytes(reloc_addr, 4, rmagic) || rmagic != "_RLT") return 4;
  return 0;
}

bool Bntx::Impl::raw_mips(const Texture &tex, std::vector<std::string> &mips,
                          uint32_t &blk_w, uint32_t &blk_h) const {
  blk_of(tex.format, blk_w, blk_h);
  uint32_t bpp = bpp_of(tex.format);
  if (bpp == 0) return false;
  if (tex.block_height_log2 < 0 || tex.block_height_log2 > 5) return false;

  int round_pitch = target == "NX  " ? 1 : 0;
  uint32_t lines = (1u << tex.block_height_log2) * 8;
  int shift = 0;
  const auto *src = reinterpret_cast<const uint8_t *>(tex.data.data());
  mips.clear();
  for (size_t mi = 0; mi < tex.mip_offsets.size(); ++mi) {
    int mip = static_cast<int>(mi);
    uint32_t width = dim_at(tex.width, mip);
    uint32_t height = dim_at(tex.height, mip);
    uint64_t tight = static_cast<uint64_t>(div_round_up(width, blk_w)) *
                     div_round_up(height, blk_h) * bpp;
    if (pow2_round_up(div_round_up(height, blk_h)) < lines) ++shift;
    int log2 = std::max(0, tex.block_height_log2 - shift);
    int64_t mip_off = tex.mip_offsets[mi];
    const uint8_t *ptr = src;
    size_t avail = 0;
    if (mip_off >= 0 && static_cast<uint64_t>(mip_off) < tex.data.size()) {
      ptr = src + mip_off;
      avail = tex.data.size() - static_cast<size_t>(mip_off);
    } else {
      ptr = nullptr;
      avail = 0;
    }
    std::string image;
    if (!swizzle_image(width, height, blk_w, blk_h, round_pitch, bpp,
                       tex.tile_mode, log2, ptr, avail, false, image)) {
      return false;
    }
    if (tight > image.size()) tight = image.size();
    mips.emplace_back(image.data(), static_cast<size_t>(tight));
  }
  return true;
}

bool Bntx::Impl::extract(size_t index, std::string &out) const {
  if (index >= textures.size()) {
    fprintf(stderr, "extract: index %zu out of range (%zu textures)\n",
            index, textures.size());
    return false;
  }
  const Texture &tex = textures[index];
  if (!format_supported(tex.format) || tex.dim != 2 || tex.array_length >= 2 ||
      (tex.tile_mode != 0 && tex.tile_mode != 1)) {
    const char *why = "unsupported";
    if (!format_supported(tex.format))
      why = "unsupported format";
    else if (tex.tile_mode != 0 && tex.tile_mode != 1)
      why = "unsupported tiling mode";
    else if (tex.dim != 2)
      why = "unsupported image storage dimension";
    else
      why = "unsupported array length";
    fprintf(stderr, "Can't convert: %s\n%s.\n", tex.name.c_str(), why);
    return false;
  }
  std::vector<std::string> mips;
  uint32_t blk_w = 1;
  uint32_t blk_h = 1;
  if (!raw_mips(tex, mips, blk_w, blk_h) || mips.empty()) {
    fprintf(stderr, "Can't convert: %s\nFailed to deswizzle mip data.\n",
            tex.name.c_str());
    return false;
  }

  if (is_astc(tex.format)) {
    std::string buf;
    buf.push_back(static_cast<char>(0x13));
    buf.push_back(static_cast<char>(0xAB));
    buf.push_back(static_cast<char>(0xA1));
    buf.push_back(static_cast<char>(0x5C));
    buf.push_back(static_cast<char>(blk_w));
    buf.push_back(static_cast<char>(blk_h));
    buf.push_back(1);
    uint32_t w = tex.width > 0 ? static_cast<uint32_t>(tex.width) : 0;
    uint32_t h = tex.height > 0 ? static_cast<uint32_t>(tex.height) : 0;
    buf.push_back(static_cast<char>(w & 0xff));
    buf.push_back(static_cast<char>((w >> 8) & 0xff));
    buf.push_back(static_cast<char>((w >> 16) & 0xff));
    buf.push_back(static_cast<char>(h & 0xff));
    buf.push_back(static_cast<char>((h >> 8) & 0xff));
    buf.push_back(static_cast<char>((h >> 16) & 0xff));
    buf.push_back(1);
    buf.push_back(0);
    buf.push_back(0);
    buf += mips[0];
    out = std::move(buf);
    return true;
  }

  const char *fmt_name = dds_format_name(tex.format);
  if (!fmt_name) {
    fprintf(stderr, "Can't convert: %s\nNo DDS name for format 0x%x.\n",
            tex.name.c_str(), tex.format);
    return false;
  }
  uint32_t base_size = static_cast<uint32_t>(std::min<size_t>(mips[0].size(),
                                             0xffffffffu));
  const bool is_srgb = (tex.format & 0xff) == 0x06;
  std::string hdr = generate_header(tex.num_mips, tex.width > 0 ?
                                    static_cast<uint32_t>(tex.width) : 0,
                                    tex.height > 0 ?
                                    static_cast<uint32_t>(tex.height) : 0,
                                    fmt_name, tex.comp_sel, base_size,
                                    is_bcn(tex.format), is_srgb);
  if (hdr.empty()) {
    fprintf(stderr, "Can't convert: %s\nFailed to build DDS header.\n",
            tex.name.c_str());
    return false;
  }
  for (const std::string &mip : mips) hdr += mip;
  out = std::move(hdr);
  return true;
}

ReplaceResult Bntx::Impl::replace_one(Texture &tex, const DdsImage &dds) const {
  if (dds.width > 0x7fffffffu || dds.height > 0x7fffffffu)
    return ReplaceResult::UnsupportedFile;
  uint32_t blk_w = 1;
  uint32_t blk_h = 1;
  blk_of(dds.format, blk_w, blk_h);
  uint32_t bpp = bpp_of(dds.format);
  if (bpp == 0) return ReplaceResult::UnsupportedFormat;

  // Import every mip present in the DDS.
  int num_mips = std::max(1, dds.num_mips + 1);
  uint32_t tile_mode = tex.tile_mode;
  uint32_t alignment = tile_mode == 1 ? 1u : 512u;

  uint32_t block_height = 1;
  int block_height_log2 = 0;
  uint32_t lines = 1;
  if (tile_mode != 1) {
    block_height = get_block_height(div_round_up(dds.height, blk_h));
    block_height_log2 = floor_log2_py(block_height);
    lines = block_height * 8;
  }

  const auto *src = reinterpret_cast<const uint8_t *>(dds.data.data());
  int round_pitch = target == "NX  " ? 1 : 0;
  int shift = 0;
  uint64_t surf = 0;
  std::vector<int64_t> mip_offsets;
  std::string packed;
  for (int mip = 0; mip < num_mips; ++mip) {
    OffSz os = mip_offset_size(static_cast<int32_t>(dds.width),
                               static_cast<int32_t>(dds.height),
                               blk_w, blk_h, bpp, mip);
    const uint8_t *ptr = nullptr;
    size_t avail = 0;
    if (os.offset < dds.data.size()) {
      ptr = src + os.offset;
      avail = dds.data.size() - static_cast<size_t>(os.offset);
      if (avail > os.size) avail = static_cast<size_t>(os.size);
    }
    uint32_t width = dim_at(static_cast<int32_t>(dds.width), mip);
    uint32_t height = dim_at(static_cast<int32_t>(dds.height), mip);
    uint32_t width_b = div_round_up(width, blk_w);
    uint32_t height_b = div_round_up(height, blk_h);

    uint64_t aligned = round_up_bits(surf, alignment);
    uint64_t pad = aligned - surf;
    surf = aligned;
    mip_offsets.push_back(static_cast<int64_t>(surf));

    int use_log2 = block_height_log2;
    if (tile_mode == 1) {
      uint64_t pitch = static_cast<uint64_t>(width_b) * bpp;
      if (round_pitch) pitch = round_up_bits(pitch, 32);
      if (height_b != 0 &&
          pitch > std::numeric_limits<uint64_t>::max() / height_b) {
        return ReplaceResult::UnsupportedFile;
      }
      surf += pitch * height_b;
    } else {
      if (pow2_round_up(height_b) < lines) ++shift;
      use_log2 = std::max(0, block_height_log2 - shift);
      uint64_t pitch = round_up_bits(static_cast<uint64_t>(width_b) * bpp, 64);
      uint32_t rows_bh = std::max<uint32_t>(1, shr_u32(block_height, shift));
      uint64_t rows =
               round_up_bits(height_b, static_cast<uint64_t>(rows_bh) * 8);
      if (rows != 0 && pitch > std::numeric_limits<uint64_t>::max() / rows) {
        return ReplaceResult::UnsupportedFile;
      }
      surf += pitch * rows;
    }

    std::string sw;
    if (!swizzle_image(width, height, blk_w, blk_h, round_pitch, bpp,
                       tile_mode, use_log2, ptr, avail, true, sw)) {
      return ReplaceResult::UnsupportedFile;
    }
    packed.append(static_cast<size_t>(pad), '\0');
    packed += sw;
  }

  if (surf > 0xffffffffull || num_mips > 0xffff)
    return ReplaceResult::UnsupportedFile;
  tex.read_tex_layout = tile_mode == 0 ? 1 : 0;
  tex.dim = 2;
  tex.tile_mode = static_cast<uint16_t>(tile_mode);
  tex.num_mips = static_cast<uint16_t>(num_mips);
  tex.mip_offsets = std::move(mip_offsets);
  tex.width = static_cast<int32_t>(dds.width);
  tex.height = static_cast<int32_t>(dds.height);
  tex.format = dds.format;
  tex.access_flags = 0x20;
  tex.array_length = 1;
  tex.block_height_log2 = block_height_log2;
  tex.image_size = static_cast<uint32_t>(surf);
  tex.comp_sel[0] = dds.comp_sel[0];
  tex.comp_sel[1] = dds.comp_sel[1];
  tex.comp_sel[2] = dds.comp_sel[2];
  tex.comp_sel[3] = dds.comp_sel[3];
  tex.alignment = alignment;
  tex.img_dim = 1;
  tex.data = std::move(packed);
  return ReplaceResult::Ok;
}

bool Bntx::Impl::replace_named(const std::string &texture_name,
                               std::string_view dds_bytes, bool srgb) {
  int found = -1;
  for (size_t i = 0; i < textures.size(); ++i) {
    if (iequals(textures[i].name, texture_name)) {
      found = static_cast<int>(i);
      break;
    }
  }
  if (found < 0) {
    fprintf(stderr, "Cannot find texture to replace: %s\n",
                    texture_name.c_str());
    // Not found is not fatal: skip and continue.
    return true;
  }

  DdsImage dds;
  ReplaceResult res = ReplaceResult::Ok;
  DdsStatus st = read_dds(dds_bytes, srgb, dds);
  if (st == DdsStatus::Ok) {
    res = replace_one(textures[static_cast<size_t>(found)], dds);
  }
  if (st == DdsStatus::BadFile) {
    fprintf(stderr, "Unsupported DDS file!\n");
    return false;
  }
  if (st == DdsStatus::BadFormat || !format_supported(dds.format)) {
    fprintf(stderr, "Unsupported DDS format!\n");
    return false;
  }
  if (res == ReplaceResult::UnsupportedFile) {
    fprintf(stderr, "An unsupported DDS file was "
                    "detected during replacement!\n");
    return false;
  }
  if (res == ReplaceResult::UnsupportedFormat) {
    fprintf(stderr, "An unsupported DDS format was "
                    "detected during replacement!\n");
    return false;
  }
  return true;
}

bool Bntx::Impl::save(std::string &out) {
  out.clear();
  if (strings.count != strings.entries.size()) return false;
  if (name_idx < 0 || static_cast<size_t>(name_idx) >= strings.entries.size())
    return false;
  if (dict.entries.size() != static_cast<size_t>(dict.count) + 1) return false;

  version = 0x40000;
  alignment_shift = target == "NX  " ? 12 : 3;
  target_addr_size = 0x40;
  flag = 0;

  std::vector<RelocEntry> entries;
  std::vector<RelocBlock> blocks(2);
  blocks[0].pos = 0;
  blocks[0].entry_idx = 0;

  // Fixed header reloc entries and texture pointer table.
  push_reloc(entries, 0x28, {{0x28}, {0x38}}, 1);
  push_reloc(entries, 0x40, {{0x40}});
  uint64_t run = 0x198;
  add_reloc_run(entries, run, static_cast<int>(tex_count));

  // String table.
  strings.pos = 0x198ull + 8ull * tex_count + 16ull;
  if (strings.pos < 16 || strings.pos - 16 > 0xffffull) {
    fprintf(stderr, "BNTX string table is past the 16-bit block offset.\n");
    return false;
  }
  std::string str_bytes = write_string_table_body(strings, little);
  file_name_addr = static_cast<uint32_t>(strings.pos_from_index(name_idx) + 2);
  first_blk_addr = static_cast<uint16_t>(strings.pos - 16);

  // Dictionary (8-byte aligned after string table).
  dict.pos = strings.pos + str_bytes.size();
  std::string dict_bytes = write_dict_bytes(dict, strings, little);
  if (dict_bytes.empty() && !dict.entries.empty()) return false;
  run = dict.pos + 16;
  add_reloc_run(entries, run, static_cast<int>(dict.count) + 1);

  uint32_t str_block_size = static_cast<uint32_t>(str_bytes.size() +
                                                  dict_bytes.size() + 16);
  std::string str_header = write_block_header(str_magic, str_block_size,
                                              str_block_size, little);

  // Layout: info blocks, then pixel data.
  uint64_t info_pos = strings.pos - 16 + str_block_size;
  uint64_t data_pos = info_pos + 16;
  for (const Texture &tex : textures) {
    data_pos += 0x2A0ull + 8ull * tex.num_mips;
  }
  blocks[0].size = static_cast<uint32_t>(data_pos - 16);

  const uint32_t data_alignment = 1u << alignment_shift;
  const uint64_t data_aligned = round_up_bits(data_pos, data_alignment);
  const std::string data_blk_align(static_cast<size_t>(data_aligned - data_pos),
                                   '\0');
  data_pos = data_aligned;
  const uint64_t data_blk_addr = data_pos - 16;

  std::string info_blks;
  std::string data_blk_body;
  std::vector<uint64_t> tex_pos(textures.size());
  for (size_t i = 0; i < textures.size(); ++i) {
    if (!append_texture_block(info_blks, data_blk_body, entries, textures[i],
                              info_pos, data_pos, i, textures.size(),
                              data_blk_align, strings, little, tex_pos[i])) {
      return false;
    }
  }

  // Pad data block so the reloc table starts on the data alignment.
  uint64_t reloc_aligned =
      round_up_bits(data_pos + data_blk_body.size(), data_alignment);
  data_blk_body.append(static_cast<size_t>(reloc_aligned -
                       (data_pos + data_blk_body.size())), '\0');
  reloc_addr = static_cast<uint32_t>(reloc_aligned);

  const uint32_t data_block_size =
                 static_cast<uint32_t>(data_blk_body.size() + 16);
  std::string data_header =
              write_block_header("BRTD", 0, data_block_size, little);
  blocks[1].size = data_block_size;
  std::string data_blk = data_blk_align + data_header + data_blk_body;

  // Remaining reloc entries (file size field + per-texture mip pointer tables).
  blocks[0].entry_count = static_cast<int32_t>(entries.size());
  blocks[1].pos = static_cast<uint32_t>(data_blk_addr);
  blocks[1].entry_idx = blocks[0].entry_count;
  push_reloc(entries, 0x30, {{0x30}});
  for (size_t i = 0; i < textures.size(); ++i) {
    uint64_t mp = tex_pos[i] + 0x290;
    add_reloc_run(entries, mp, textures[i].num_mips);
  }
  blocks[1].entry_count = static_cast<int32_t>(entries.size()) -
                          blocks[1].entry_idx;

  std::string reloc = write_reloc_table(reloc_addr, blocks, entries, little);

  // Container body (everything after the 32-byte file header).
  std::string file_data;
  {
    Writer w{file_data, little};
    w.raw(target);
    w.u32(tex_count);
    w.i64(0x198);
    w.i64(static_cast<int64_t>(data_blk_addr));
    w.i64(static_cast<int64_t>(dict.pos));
    w.i64(0x58);
    w.i64(0);
    w.u32(0);
    w.z(4);
    w.z(0x140);
    for (uint64_t p : tex_pos) w.i64(static_cast<int64_t>(p - 16));
  }
  file_data += str_header;
  file_data += str_bytes;
  file_data += dict_bytes;
  file_data += info_blks;
  file_data += data_blk;
  file_data += reloc;

  if (file_data.size() + 32 > 0xffffffffull) return false;
  file_size = static_cast<uint32_t>(file_data.size() + 32);

  out = write_file_header(version, alignment_shift, target_addr_size,
                          file_name_addr, flag, first_blk_addr, reloc_addr,
                          file_size, little) + file_data;
  return true;
}

Bntx::Bntx() : _impl(new Impl) {}
Bntx::~Bntx() { delete _impl; }
Bntx::Bntx(Bntx &&other) noexcept : _impl(other._impl) {
  other._impl = nullptr;
}
Bntx &Bntx::operator=(Bntx &&other) noexcept {
  if (this != &other) {
    delete _impl;
    _impl = other._impl;
    other._impl = nullptr;
  }
  return *this;
}

int Bntx::load(std::string_view data) {
  delete _impl;
  _impl = new Impl;
  return _impl->load(data);
}

bool Bntx::save(std::string &out) { return _impl->save(out); }

const std::string &Bntx::name() const { return _impl->name; }

size_t Bntx::texture_count() const { return _impl->textures.size(); }

const std::string &Bntx::texture_name(size_t index) const {
  return _impl->textures.at(index).name;
}

std::string Bntx::sanitized_texture_filename(std::size_t index) const {
    return sanitize_filename(_impl->textures.at(index).name);
}

bool Bntx::texture_is_astc(size_t index) const {
  return is_astc(_impl->textures.at(index).format);
}

bool Bntx::extract(size_t index, std::string &out) const {
  return _impl->extract(index, out);
}

bool Bntx::replace_named(const std::string &texture_name,
                         std::string_view dds_bytes, bool srgb) {
  return _impl->replace_named(texture_name, dds_bytes, srgb);
}

} // namespace mg::data

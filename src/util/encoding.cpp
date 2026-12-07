#include <mg/util/encoding.hpp>

#include <cstdio>

#ifdef _WIN32
#include <windows.h>
#include <limits>
#else
#include <iconv.h>
#include <cerrno>
#include <cstring>
#endif

namespace mg {

// ---------------------------------------------------------------------------
// is_valid_utf8
// ---------------------------------------------------------------------------

bool is_valid_utf8(std::string_view s) {
  size_t i = 0;
  while (i < s.size()) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    size_t extra;
    if      ((c & 0x80) == 0x00) extra = 0;
    else if ((c & 0xE0) == 0xC0) extra = 1;
    else if ((c & 0xF0) == 0xE0) extra = 2;
    else if ((c & 0xF8) == 0xF0) extra = 3;
    else return false;
    if (i + extra >= s.size()) return false;
    for (size_t k = 1; k <= extra; k++) {
      if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
    }
    i += extra + 1;
  }
  return true;
}

// ---------------------------------------------------------------------------
// Shift-JIS <-> UTF-8
// ---------------------------------------------------------------------------

// Shift-JIS -> UTF-8
std::string sjis_to_utf8(std::string_view sjis) {
  if (sjis.empty()) return {};

#ifdef _WIN32
  if (sjis.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
    fprintf(stderr, "sjis_to_utf8: input too long.\n");
    return {};
  }
  const int len = static_cast<int>(sjis.size());

  // Shift-JIS (CP932) -> UTF-16
  const int n = ::MultiByteToWideChar(932, MB_ERR_INVALID_CHARS,
                                      sjis.data(), len, nullptr, 0);
  if (n <= 0) {
    fprintf(stderr, "sjis_to_utf8: invalid Shift-JIS.\n");
    return {};
  }
  std::wstring w(static_cast<size_t>(n), L'\0');
  if (::MultiByteToWideChar(932, MB_ERR_INVALID_CHARS,
                            sjis.data(), len, w.data(), n) != n) {
    fprintf(stderr, "sjis_to_utf8: conversion failed.\n");
    return {};
  }

  // UTF-16 -> UTF-8
  auto u8 = wstring_to_u8(w);
  if (!u8) {
    fprintf(stderr, "sjis_to_utf8: UTF-16 -> UTF-8 failed.\n");
    return {};
  }
  return *u8;

#else // POSIX
  iconv_t cd = iconv_open("UTF-8", "SHIFT-JIS");
  if (cd == reinterpret_cast<iconv_t>(-1)) {
    fprintf(stderr, "sjis_to_utf8: iconv_open failed: %s\n", strerror(errno));
    return {};
  }

  std::string out(sjis.size() * 3 + 4, '\0');
  char *in = const_cast<char *>(sjis.data());
  size_t in_left = sjis.size();
  char *out_ptr = out.data();
  size_t out_left = out.size();

  const size_t r = iconv(cd, &in, &in_left, &out_ptr, &out_left);
  iconv_close(cd);

  if (r == static_cast<size_t>(-1) || in_left != 0) {
    fprintf(stderr, "sjis_to_utf8: iconv failed: %s\n", strerror(errno));
    return {};
  }

  out.resize(out.size() - out_left);
  if (!is_valid_utf8(out)) {
    fprintf(stderr, "sjis_to_utf8: result is not valid UTF-8.\n");
    return {};
  }
  return out;
#endif
}

// UTF-8 -> Shift-JIS
std::string utf8_to_sjis(std::string_view utf8) {
  if (utf8.empty()) return {};

#ifdef _WIN32
  if (utf8.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
    fprintf(stderr, "utf8_to_sjis: input too long.\n");
    return {};
  }
  const int len = static_cast<int>(utf8.size());

  const int n = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                      utf8.data(), len, nullptr, 0);
  if (n <= 0) {
    fprintf(stderr, "utf8_to_sjis: invalid UTF-8.\n");
    return {};
  }
  std::wstring w(static_cast<size_t>(n), L'\0');
  if (::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                            utf8.data(), len, w.data(), n) != n) {
    fprintf(stderr, "utf8_to_sjis: conversion failed.\n");
    return {};
  }

  const int m = ::WideCharToMultiByte(932, WC_ERR_INVALID_CHARS,
                                      w.data(), n, nullptr, 0,
                                      nullptr, nullptr);
  if (m <= 0) {
    fprintf(stderr, "utf8_to_sjis: UTF-16 -> Shift-JIS failed.\n");
    return {};
  }
  std::string sjis(static_cast<size_t>(m), '\0');
  if (::WideCharToMultiByte(932, WC_ERR_INVALID_CHARS,
                            w.data(), n, sjis.data(), m,
                            nullptr, nullptr) != m) {
    fprintf(stderr, "utf8_to_sjis: conversion failed.\n");
    return {};
  }
  return sjis;
#else
  iconv_t cd = iconv_open("SHIFT-JIS", "UTF-8");
  if (cd == reinterpret_cast<iconv_t>(-1)) {
    fprintf(stderr, "utf8_to_sjis: iconv_open failed: %s\n", strerror(errno));
    return {};
  }

  std::string out(utf8.size() * 3 + 4, '\0');
  char *in = const_cast<char *>(utf8.data());
  size_t in_left = utf8.size();
  char *out_ptr = out.data();
  size_t out_left = out.size();

  const size_t r = iconv(cd, &in, &in_left, &out_ptr, &out_left);
  iconv_close(cd);

  if (r == static_cast<size_t>(-1) || in_left != 0) {
    fprintf(stderr, "utf8_to_sjis: iconv failed: %s\n", strerror(errno));
    return {};
  }

  out.resize(out.size() - out_left);
  return out;
#endif
}

// ---------------------------------------------------------------------------
// UTF-8 <-> UTF-16 (Windows only)
// ---------------------------------------------------------------------------

#ifdef _WIN32

std::optional<std::wstring> u8_to_wstring(std::string_view s) {
  if (s.empty()) return std::wstring{};
  if (s.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
    return std::nullopt;

  const int len = static_cast<int>(s.size());
  const int n = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                      s.data(), len, nullptr, 0);
  if (n <= 0) return std::nullopt;

  std::wstring w(static_cast<size_t>(n), L'\0');
  const int written = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                            s.data(), len, w.data(), n);
  if (written != n) return std::nullopt;
  return w;
}

std::optional<std::string> wstring_to_u8(std::wstring_view w) {
  if (w.empty()) return std::string{};
  if (w.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
    return std::nullopt;

  const int len = static_cast<int>(w.size());
  const int n = ::WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                                      w.data(), len, nullptr, 0,
                                      nullptr, nullptr);
  if (n <= 0) return std::nullopt;

  std::string s(static_cast<size_t>(n), '\0');
  const int written = ::WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                                            w.data(), len, s.data(), n,
                                            nullptr, nullptr);
  if (written != n) return std::nullopt;
  return s;
}

#endif // _WIN32

// ---------------------------------------------------------------------------
// get_utf8_args
// ---------------------------------------------------------------------------

std::vector<std::string> get_utf8_args(int argc, char **argv) {
  std::vector<std::string> args;
#ifdef _WIN32
  (void)argc;
  (void)argv;

  int wargc = 0;
  LPWSTR *wargv = ::CommandLineToArgvW(::GetCommandLineW(), &wargc);
  if (wargv == nullptr) return args;

  args.reserve(static_cast<size_t>(wargc));
  for (int i = 0; i < wargc; ++i) {
    auto s = wstring_to_u8(wargv[i]);
    args.push_back(s ? std::move(*s) : std::string{});
  }
  ::LocalFree(wargv);
#else
  args.reserve(static_cast<size_t>(argc));
  for (int i = 0; i < argc; ++i) args.emplace_back(argv[i]);
#endif
  return args;
}

} // namespace mg

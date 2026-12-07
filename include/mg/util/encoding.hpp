#pragma once

#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include <optional>
#endif

namespace mg {

// ---------------------------------------------------------------------------
// UTF-8 validation
// ---------------------------------------------------------------------------

bool is_valid_utf8(std::string_view s);

// ---------------------------------------------------------------------------
// Shift-JIS <-> UTF-8
// ---------------------------------------------------------------------------

std::string sjis_to_utf8(std::string_view sjis);
std::string utf8_to_sjis(std::string_view utf8);

// ---------------------------------------------------------------------------
// UTF-8 <-> UTF-16 (Windows only)
// ---------------------------------------------------------------------------

#ifdef _WIN32
std::optional<std::wstring> u8_to_wstring(std::string_view s);
std::optional<std::string> wstring_to_u8(std::wstring_view w);
#endif

// ---------------------------------------------------------------------------
// Command-line arguments in UTF-8
// ---------------------------------------------------------------------------

std::vector<std::string> get_utf8_args(int argc, char **argv);

} // namespace mg

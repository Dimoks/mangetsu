#include <mg/data/nxx.hpp>
#include <mg/util/fs.hpp>
#include <mg/util/encoding.hpp>

#include <filesystem>
#include <stdio.h>

#ifdef _WIN32
#include <windows.h>
#endif

using mg::fs::path_from_u8;
using mg::fs::path_to_u8;

int main(int argc, char **argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  const auto args = mg::get_utf8_args(argc, argv);
  const char *prog = args.empty() ? "nxx_decompress" : args[0].c_str();

  if (args.size() != 3) {
    fprintf(stderr, "%s input output\n", prog);
    return -1;
  }

  // Name args
  std::filesystem::path input_file = path_from_u8(args[1]);
  std::filesystem::path output_file = path_from_u8(args[2]);

  // Read raw input data
  std::string raw;
  if (!mg::fs::read_file(input_file, raw)) {
    return -1;
  }

  // Decompress
  std::string decompressed;
  if (!mg::data::nxx_decompress(raw, decompressed)) {
    fprintf(stderr, "Failed to decompress\n");
    return -1;
  }

  std::filesystem::path output_dir = output_file.parent_path();

  if (!output_dir.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(output_dir, ec);
    if (ec) {
      fprintf(stderr, "Failed to create output directory: %s: %s\n",
                      path_to_u8(output_dir).c_str(), ec.message().c_str());
      return -1;
    }
  }

  // Write
  if (!mg::fs::write_file(output_file, decompressed)) {
    return -1;
  }

  return 0;
}

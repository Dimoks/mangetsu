#include <cstdio>
#include <string>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#endif

#include <mg/data/lenzu.hpp>
#include <mg/util/fs.hpp>
#include <mg/util/encoding.hpp>

using mg::fs::path_from_u8;
using mg::fs::path_to_u8;

static void usage(const char* program_name) {
  fprintf(stderr, "%s [-n, --no-invert] infile outfile\n", program_name);
}

int main(int argc, char **argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  const auto args = mg::get_utf8_args(argc, argv);
  const char *prog = args.empty() ? "lenzu_decompress" : args[0].c_str();

  // Parse args
  bool invert = true;
  std::filesystem::path input_path;
  std::filesystem::path output_path;

  for (size_t i = 1; i < args.size(); i++) {
    if (args[i] == "-n" || args[i] == "--no-invert") {
      invert = false;
    } else if (args[i].empty() || args[i][0] == '-') {
      fprintf(stderr, "Unknown option or empty argument: %s\n",
                      args[i].c_str());
      usage(prog);
      return -1;
    } else if (input_path.empty()) {
      input_path = path_from_u8(args[i]);
    } else if (output_path.empty()) {
      output_path = path_from_u8(args[i]);
    } else {
      fprintf(stderr, "Too many arguments: %s\n", argv[i]);
      usage(prog);
      return -1;
    }
  }

  // Check args are OK
  if (input_path.empty() || output_path.empty()) {
    usage(prog);
    return -1;
  }

  // Read input file
  std::string compressed;
  if (!mg::fs::read_file(input_path, compressed)) {
    return -1;
  }

  // Decompress
  std::string decompressed;
  if (!mg::data::Lenzu::decompress(compressed, decompressed, invert)) {
    fprintf(stderr, "Decompression failed.\n");
    return -1;
  }

  // Prepare output path
  std::filesystem::path output_dir = output_path.parent_path();

  if (!output_dir.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(output_dir, ec);
    if (ec) {
      fprintf(stderr, "Failed to create output directory: %s: %s\n",
                      path_to_u8(output_dir).c_str(), ec.message().c_str());
      return -1;
    }
  }

  // Write output
  if (!mg::fs::write_file(output_path, decompressed)) {
    return -1;
  }

  printf("Decompressed %s to %s\n", path_to_u8(input_path).c_str(),
          path_to_u8(output_path).c_str());

  return 0;
}

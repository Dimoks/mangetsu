#include <mg/data/mzx.hpp>
#include <mg/util/fs.hpp>
#include <mg/util/encoding.hpp>

#include <stdio.h>
#include <string>
#include <exception>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#endif

using mg::fs::path_from_u8;
using mg::fs::path_to_u8;

static void usage(const char* program_name) {
  fprintf(stderr, "%s [-i, --invert] infile outfile [compression_level]\n",
          program_name);
  fprintf(stderr, "  compression_level: 0, 1, or 2 (default: 2)\n");
  fprintf(stderr, "    0: No compression.\n");
  fprintf(stderr, "    1: Weak compression.\n");
  fprintf(stderr, "    2: Standard compression.\n");
}

int main(int argc, char **argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  const auto args = mg::get_utf8_args(argc, argv);
  const char *prog = args.empty() ? "mzx_compress" : args[0].c_str();

  // Parse args
  bool invert = false;
  bool compression_level_set = false;
  int compression_level = 2;
  std::filesystem::path input_path;
  std::filesystem::path output_path;

  for (size_t i = 1; i < args.size(); i++) {
    if (args[i] == "-i" || args[i] == "--invert") {
      invert = true;
    } else if (args[i].empty() || args[i][0] == '-') {
      fprintf(stderr, "Unknown option or empty argument: %s\n",
                      args[i].c_str());
      usage(prog);
      return -1;
    } else if (input_path.empty()) {
      input_path = path_from_u8(args[i]);
    } else if (output_path.empty()) {
      output_path = path_from_u8(args[i]);
    } else if (!compression_level_set) {
      try {
        compression_level = std::stoi(args[i]);
      } catch (const std::exception&) {
        fprintf(stderr, "Invalid integer for compression level: %s\n",
                        args[i].c_str());
        usage(prog);
        return -1;
      }
      if (compression_level < 0 || compression_level > 2) {
        fprintf(stderr, "Invalid compression level: use 0, 1, or 2\n");
        usage(prog);
        return -1;
      }
      compression_level_set = true;
    } else {
      fprintf(stderr, "Too many arguments: %s\n", args[i].c_str());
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
  std::string raw;
  if (!mg::fs::read_file(input_path, raw)) {
    return -1;
  }

  // Compress
  std::string compressed;
  if (!mg::data::mzx_compress(raw, compressed, compression_level, invert)) {
    fprintf(stderr, "Compress failed\n");
    return -1;
  }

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

  // Emit
  if (!mg::fs::write_file(output_path, compressed)) {
    return -1;
  }

  return 0;
}

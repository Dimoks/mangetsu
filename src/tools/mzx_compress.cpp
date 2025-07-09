#include <mg/data/mzx.hpp>
#include <mg/util/fs.hpp>

#include <stdio.h>
#include <string>
#include <exception>
#include <filesystem>

static void usage(const char* program_name) {
  fprintf(stderr, "%s [-i, --invert] infile outfile [compression_level]\n",
          program_name);
  fprintf(stderr, "  compression_level: 0, 1, or 2 (default: 2)\n");
  fprintf(stderr, "    0: No compression.\n");
  fprintf(stderr, "    1: Weak compression.\n");
  fprintf(stderr, "    2: Standard compression.\n");
}

int main(int argc, char **argv) {
  // Parse args
  bool invert = false;
  bool compression_level_set = false;
  int compression_level = 2;
  const char *input_path = nullptr;
  const char *output_path = nullptr;

  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "-i") || !strcmp(argv[i], "--invert")) {
      invert = true;
    } else if (argv[i][0] == '\0' || argv[i][0] == '-') {
      fprintf(stderr, "Unknown option or empty argument: %s\n", argv[i]);
      usage(argv[0]);
      return -1;
    } else if (input_path == nullptr) {
      input_path = argv[i];
    } else if (output_path == nullptr) {
      output_path = argv[i];
    } else if (!compression_level_set) {
      try {
        compression_level = std::stoi(argv[i]);
      } catch (const std::exception&) {
        fprintf(stderr, "Invalid integer for compression level: %s\n", argv[i]);
        usage(argv[0]);
        return -1;
      }
      if (compression_level < 0 || compression_level > 2) {
        fprintf(stderr, "Invalid compression level: use 0, 1, or 2\n");
        usage(argv[0]);
        return -1;
      }
      compression_level_set = true;
    } else {
      fprintf(stderr, "Too many arguments: %s\n", argv[i]);
      usage(argv[0]);
      return -1;
    }
  }

  // Check args are OK
  if (input_path == nullptr || output_path == nullptr) {
    usage(argv[0]);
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

  std::filesystem::path output_dir =
       std::filesystem::path(output_path).parent_path();

  if (!output_dir.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(output_dir, ec);
    if (ec) {
      fprintf(stderr, "Failed to create output directory: %s: %s\n",
                      output_dir.string().c_str(), ec.message().c_str());
      return -1;
    }
  }

  // Emit
  if (!mg::fs::write_file(output_path, compressed)) {
    return -1;
  }

  return 0;
}

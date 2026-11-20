#include <cstdio>
#include <string>
#include <filesystem>

#include <mg/data/lenzu.hpp>
#include <mg/util/fs.hpp>
static void usage(const char* program_name) {
  fprintf(stderr, "%s [-n, --no-invert] infile outfile\n", program_name);
}

int main(int argc, char **argv) {

  // Parse args
  bool invert = true;
  const char *input_path = nullptr;
  const char *output_path = nullptr;

  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "-n") || !strcmp(argv[i], "--no-invert")) {
      invert = false;
    } else if (argv[i][0] == '\0' || argv[i][0] == '-') {
      fprintf(stderr, "Unknown option or empty argument: %s\n", argv[i]);
      usage(argv[0]);
      return -1;
    } else if (input_path == nullptr) {
      input_path = argv[i];
    } else if (output_path == nullptr) {
      output_path = argv[i];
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

  // Write output
  if (!mg::fs::write_file(output_path, decompressed)) {
    return -1;
  }

  printf("Decompressed %s to %s\n", input_path, output_path);

  return 0;
}

#include <cstdio>
#include <string>
#include <filesystem>

#include <mg/data/mzpimage.hpp>
#include <mg/util/fs.hpp>

static void usage(const char *prog) {
  fprintf(stderr, "Usage: %s [-o, --overlap] input.mzp output.png\n", prog);
}

int main(int argc, char **argv) {
  const char *input_path = nullptr;
  const char *output_path = nullptr;
  bool overlap = false;

  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "-o") || !strcmp(argv[i], "--overlap")) {
      overlap = true;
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

  if (input_path == nullptr || output_path == nullptr) {
    usage(argv[0]);
    return -1;
  }

  std::string mzp_data;
  if (!mg::fs::read_file(input_path, mzp_data)) {
    return -1;
  }

  mg::data::MzpImage image(mzp_data);
  if (!image.is_valid()) {
    fprintf(stderr, "Failed to parse MZP image.\n");
    return -1;
  }

  std::string png_data;
  if (!image.img_write(png_data, overlap)) {
    fprintf(stderr, "Failed to convert image to PNG.\n");
    return -1;
  }

  if (png_data.empty()) {
    fprintf(stderr, "PNG data is empty!\n");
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

  if (!mg::fs::write_file(output_path, png_data)) {
    return -1;
  }

  printf("Image written to: %s\n", output_path);
  return 0;
}

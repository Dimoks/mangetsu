#include <cstdio>
#include <string>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#endif

#include <mg/data/mzpimage.hpp>
#include <mg/util/fs.hpp>
#include <mg/util/encoding.hpp>

using mg::fs::path_from_u8;
using mg::fs::path_to_u8;

static void usage(const char *prog) {
  fprintf(stderr, "Usage: %s [-o, --overlap] input.mzp output.png\n", prog);
}

int main(int argc, char **argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  const auto args = mg::get_utf8_args(argc, argv);
  const char *prog = args.empty() ? "mzpimg_extract" : args[0].c_str();

  std::filesystem::path input_path;
  std::filesystem::path output_path;
  bool overlap = false;

  for (size_t i = 1; i < args.size(); i++) {
    if (args[i] == "-o" || args[i] == "--overlap") {
      overlap = true;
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
      fprintf(stderr, "Too many arguments: %s\n", args[i].c_str());
      usage(prog);
      return -1;
    }
  }

  if (input_path.empty() || output_path.empty()) {
    usage(prog);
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

  if (!mg::fs::write_file(output_path, png_data)) {
    return -1;
  }

  printf("Image written to: %s\n", path_to_u8(output_path).c_str());
  return 0;
}

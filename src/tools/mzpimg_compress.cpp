#include <cstdio>
#include <string>
#include <exception>
#include <filesystem>

#include <mg/data/mzpimage.hpp>
#include <mg/util/fs.hpp>

static void usage(const char *prog) {
  fprintf(stderr, "Usage: %s [options] input.png [output.mzp]\n", prog);
  fprintf(stderr, "Options:\n");
  fprintf(stderr, "  -c, --compression-level <0|1|2>  "
                  "Set compression level (default 2):\n"
                  "                                     "
                  "0 (no compression),\n"
                  "                                     "
                  "1 (weak), 2 (standard).\n");
  fprintf(stderr, "  -t, --template <template.mzp>    "
                  "Set template mzp.\n");
  fprintf(stderr, "  -o, --overlap                    "
                  "Overlap tiles when slicing.\n");
}

int main(int argc, char **argv) {
  int compression_level = 2;
  const char *input_path = nullptr;
  const char *output_path = nullptr;
  const char *template_mzp_path = nullptr;
  bool overlap = false;

  for (int i = 1; i < argc; i++) {
    std::string arg = argv[i];

    if (arg == "-c" || arg == "--compression-level") {
      if (i + 1 >= argc || argv[i + 1][0] == '\0' || argv[i + 1][0] == '-') {
        fprintf(stderr, "Option --compression-level "
                        "requires an argument.\n");
        usage(argv[0]);
        return -1;
      }
      try {
        compression_level = std::stoi(argv[++i]);
      } catch (const std::exception&) {
        fprintf(stderr, "Invalid integer for compression level: %s\n",
                        argv[i]);
        usage(argv[0]);
        return -1;
      }
      if (compression_level < 0 || compression_level > 2) {
        fprintf(stderr, "Invalid compression level: %d. "
                        "Valid levels are 0, 1, or 2.\n", compression_level);
        usage(argv[0]);
        return -1;
      }
    } else if (arg == "-t" || arg == "--template") {
      if (i + 1 >= argc || argv[i + 1][0] == '\0' || argv[i + 1][0] == '-') {
        fprintf(stderr, "Option --template requires an argument.\n");
        usage(argv[0]);
        return -1;
      }
      template_mzp_path = argv[++i];
    } else if (arg == "-o" || arg == "--overlap") {
      overlap = true;
    } else if (arg[0] == '\0' || arg[0] == '-') {
      fprintf(stderr, "Unknown option or empty argument: %s\n", argv[i]);
      usage(argv[0]);
      return -1;
    } else if (input_path == nullptr) {
      input_path = arg.c_str();
    } else if (output_path == nullptr) {
      output_path = arg.c_str();
    } else {
      fprintf(stderr, "Too many arguments: %s\n", arg.c_str());
      usage(argv[0]);
      return -1;
    }
  }

  if (input_path == nullptr) {
    usage(argv[0]);
    return -1;
  }

  std::filesystem::path mzp_path = input_path;
  mzp_path.replace_extension(".mzp");

  if (input_path == nullptr) {
    output_path = mzp_path.string().c_str();
  }

  if (template_mzp_path == nullptr) {
    template_mzp_path = mzp_path.string().c_str();
  }

  std::string png_data;
  if (!mg::fs::read_file(input_path, png_data)) {
    return -1;
  }

  std::string mzp_data;
  if (std::filesystem::is_regular_file(template_mzp_path)) {
    if (!mg::fs::read_file(template_mzp_path, mzp_data)) {
      return -1;
    }
  } else {
    fprintf(stderr, "Template MZP file not found: %s\n", template_mzp_path);
    return -1;
  }

  mg::data::MzpImage mzpImg(mzp_data);
  if (!mzpImg.is_valid()) {
    fprintf(stderr, "Failed to parse template MZP file: %s\n",
                    template_mzp_path);
    return -1;
  }

  if (!mzpImg.img_read(png_data, compression_level, overlap)) {
    fprintf(stderr, "Failed to update MZP image with PNG data.\n");
    return -1;
  }

  std::string mzp_output_data;
  if (!mzpImg.write_mzp(mzp_output_data)) {
    fprintf(stderr, "Failed to write MZP archive.\n");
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

  if (!mg::fs::write_file(output_path, mzp_output_data)) {
    return -1;
  }

  printf("MzpImage written to %s\n", output_path);
  return 0;
}

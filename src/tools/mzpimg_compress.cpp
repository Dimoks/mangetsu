#include <cstdio>
#include <string>
#include <exception>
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
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  const auto args = mg::get_utf8_args(argc, argv);
  const char *prog = args.empty() ? "mzpimg_compress" : args[0].c_str();

  int compression_level = 2;
  std::filesystem::path input_path;
  std::filesystem::path output_path;
  std::filesystem::path template_mzp_path;
  bool overlap = false;

  for (size_t i = 1; i < args.size(); i++) {
    if (args[i] == "-c" || args[i] == "--compression-level") {
      if (i + 1 >= args.size() || args[i + 1].empty() ||
          args[i + 1][0] == '-') {
        fprintf(stderr, "Option --compression-level "
                        "requires an argument.\n");
        usage(prog);
        return -1;
      }
      try {
        compression_level = std::stoi(args[++i]);
      } catch (const std::exception&) {
        fprintf(stderr, "Invalid integer for compression level: %s\n",
                        args[i].c_str());
        usage(prog);
        return -1;
      }
      if (compression_level < 0 || compression_level > 2) {
        fprintf(stderr, "Invalid compression level: %d. "
                        "Valid levels are 0, 1, or 2.\n", compression_level);
        usage(prog);
        return -1;
      }
    } else if (args[i] == "-t" || args[i] == "--template") {
      if (i + 1 >= args.size() || args[i + 1].empty() ||
          args[i + 1][0] == '-') {
        fprintf(stderr, "Option --template requires an argument.\n");
        usage(prog);
        return -1;
      }
      template_mzp_path = path_from_u8(args[++i]);
    } else if (args[i] == "-o" || args[i] == "--overlap") {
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

  if (input_path.empty()) {
    usage(prog);
    return -1;
  }

  std::filesystem::path mzp_path = input_path;
  mzp_path.replace_extension(".mzp");

  if (output_path.empty()) output_path = mzp_path;

  if (template_mzp_path.empty()) template_mzp_path = mzp_path;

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
    fprintf(stderr, "Template MZP file not found: %s\n",
                    path_to_u8(template_mzp_path).c_str());
    return -1;
  }

  mg::data::MzpImage mzpImg(mzp_data);
  if (!mzpImg.is_valid()) {
    fprintf(stderr, "Failed to parse template MZP file: %s\n",
                    path_to_u8(template_mzp_path).c_str());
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

  if (!mg::fs::write_file(output_path, mzp_output_data)) {
    return -1;
  }

  printf("MzpImage written to %s\n", path_to_u8(output_path).c_str());
  return 0;
}

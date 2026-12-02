#include <string>
#include <cstdio>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#endif

#include <mg/data/cbg.hpp>
#include <mg/util/fs.hpp>
#include <mg/util/string.hpp>
#include <mg/util/encoding.hpp>

namespace fs = std::filesystem;
using mg::fs::path_from_u8;
using mg::fs::path_to_u8;
using mg::string::toLower;

static void usage(const char* prog) {
  fprintf(stderr, "Usage:\n");
  fprintf(stderr, "  CBG to PNG: %s input_cbg output_png\n", prog);
  fprintf(stderr, "  PNG to CBG: %s [-v, --verify] input_cbg input_png "
                  "output_cbg\n", prog);
  fprintf(stderr, "  -v, --verify convert output_cbg to PNG "
                  "for verification.\n");
}

int main(int argc, char** argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  const auto args = mg::get_utf8_args(argc, argv);
  const char *prog = args.empty() ? "cbg_convert" : args[0].c_str();

  // Check arguments
  bool verify = false;
  size_t arg_offset = 1;

  // Parse --verify or -v option
  if (args.size() > 1 && (args[1] == "-v" || args[1] == "--verify")) {
    verify = true;
    arg_offset++;
  }

  if (args.size() > arg_offset && args[arg_offset][0] == '-') {
    fprintf(stderr, "Unknown option: %s\n", args[arg_offset].c_str());
    usage(prog);
    return -1;
  }

  if (args.size() != arg_offset + 2 && args.size() != arg_offset + 3) {
    usage(prog);
    return -1;
  }

  // Read CBG file
  std::string cbg_data;
  if (!mg::fs::read_file(path_from_u8(args[arg_offset]), cbg_data)) {
    return -1;
  }

  // Initialize CompressedBG
  mg::data::CompressedBG cbg(cbg_data);
  if (!cbg.is_valid()) {
    fprintf(stderr, "Failed to initialize CBG object from %s\n",
                    args[arg_offset].c_str());
    return -1;
  }

  // Determine conversion direction based on number of arguments
  if ((args.size() - arg_offset) == size_t(2)) {
    // CBG -> PNG conversion
    fs::path output_path = path_from_u8(args[arg_offset + 1]);
    std::string output_ext = toLower(path_to_u8(output_path.extension()));

    if (output_ext != ".png") {
      fprintf(stderr, "Output file must have .png extension "
                      "for CBG->PNG conversion.\n");
      return -1;
    }

    // Log conversion direction
    printf("Converting CBG to PNG: %s -> %s\n", args[arg_offset].c_str(),
            args[arg_offset + 1].c_str());

    // Convert CBG to PNG
    std::string png_output;
    if (!cbg.img_write(png_output)) {
      fprintf(stderr, "Failed to convert CBG to PNG.\n");
      return -1;
    }

    // Ensure output directory exists
    fs::path output_dir = output_path.parent_path();
    if (!output_dir.empty()) {
      std::error_code ec;
      fs::create_directories(output_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory: %s: %s\n",
                        path_to_u8(output_dir).c_str(), ec.message().c_str());
        return -1;
      }
    }

    // Write output PNG
    if (!mg::fs::write_file(output_path, png_output)) {
      return -1;
    }
    printf("Wrote %s\n", args[arg_offset + 1].c_str());
  } else {
    // PNG -> CBG conversion
    fs::path output_path = path_from_u8(args[arg_offset + 2]);
    std::string output_ext = toLower(path_to_u8(output_path.extension()));

    if (output_ext != ".cbg") {
      fprintf(stderr, "Output file must have .cbg extension "
                      "for PNG->CBG conversion.\n");
      return -1;
    }

    // Read PNG file
    std::string png_data;
    if (!mg::fs::read_file(path_from_u8(args[arg_offset + 1]), png_data)) {
      return -1;
    }

    // Log conversion direction
    printf("Converting PNG to CBG: %s -> %s\n", args[arg_offset + 1].c_str(),
            args[arg_offset + 2].c_str());

    // Convert PNG to CBG
    if (!cbg.img_read(png_data)) {
      fprintf(stderr, "Failed to convert PNG to CBG.\n");
      return -1;
    }

    // Write output CBG
    std::string output_data;
    if (!cbg.cbg_write(output_data)) {
      fprintf(stderr, "Failed to write CBG data.\n");
      return -1;
    }

    // Ensure output directory exists
    fs::path output_dir = output_path.parent_path();
    if (!output_dir.empty()) {
      std::error_code ec;
      fs::create_directories(output_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory: %s: %s\n",
                        path_to_u8(output_dir).c_str(), ec.message().c_str());
        return -1;
      }
    }

    // Write to file
    if (!mg::fs::write_file(output_path, output_data)) {
      return -1;
    }
    printf("Wrote %s\n", args[arg_offset + 2].c_str());

    // Convert back to PNG for verification if requested
    if (verify) {
      std::string png_output;
      if (!cbg.img_write(png_output)) {
        fprintf(stderr, "Failed to convert CBG to PNG for verification.\n");
        return -1;
      }

      output_path.replace_filename(path_from_u8(
             path_to_u8(output_path.stem()) + "_verify.png"));

      // Write verification PNG
      if (!mg::fs::write_file(output_path, png_output)) {
        return -1;
      }
      printf("Wrote verification PNG: %s\n", path_to_u8(output_path).c_str());
    }
  }

  return 0;
}

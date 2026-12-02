#include <mg/data/mzp.hpp>
#include <mg/util/fs.hpp>
#include <mg/util/string.hpp>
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
  const char *prog = args.empty() ? "mzp_extract" : args[0].c_str();

  if (args.size() != 2 && args.size() != 3) {
    fprintf(stderr, "%s infile [out_dir]\n", prog);
    return -1;
  }

  std::filesystem::path input_file_path = path_from_u8(args[1]);

  // Read input file
  std::string archive_data;
  if (!mg::fs::read_file(input_file_path, archive_data)) {
    return -1;
  }
  // Extract header
  mg::data::Mzp mzp;
  if (!mg::data::mzp_read(archive_data, mzp)) {
    fprintf(stderr, "Failed to parse archive\n");
    return -1;
  }

  // If we are putting output in a specific folder, check that it exists
  std::filesystem::path output_dir = args.size() == 3 ? path_from_u8(args[2]) :
                                     input_file_path.parent_path();
  if (!output_dir.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(output_dir, ec);
    if (ec) {
      fprintf(stderr, "Failed to create output directory: %s: %s\n",
                      path_to_u8(output_dir).c_str(), ec.message().c_str());
      return -1;
    }
  }

  std::string input_file_name = path_to_u8(input_file_path.filename());

  // Helper to get output file path for entries
  auto output_path = [&](unsigned entry) {
    std::string file_name = mg::string::format("%s_%04u.bin",
                            input_file_name.c_str(), entry);
    return output_dir / path_from_u8(file_name);
  };

  // Split MZP into constituent files
  for (unsigned i = 0; i < mzp.entry_headers.size(); i++) {
    std::filesystem::path path = output_path(i);
    auto &data = mzp.entry_data[i];
    if (!mg::fs::write_file(path, data)) {
      fprintf(stderr, "Writing files failed!\n");
      return -1;
    }
    printf("Wrote %s\n", path_to_u8(path).c_str());
  }

  return 0;
}

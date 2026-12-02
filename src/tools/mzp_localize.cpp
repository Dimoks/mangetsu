#include <cstdio>
#include <ctime>
#include <string>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#endif

#include <mg/util/fs.hpp>
#include <mg/util/string.hpp>
#include <mg/util/encoding.hpp>
#include <mg/data/mzp.hpp>
#include <mg/data/offsets_table.hpp>

using mg::fs::path_from_u8;
using mg::fs::path_to_u8;

// Print usage information
static void usage(const char *prog) {
  fprintf(stderr, "Usage: %s [-i, --input <dir>] [-o, --output <dir>]\n", prog);
  fprintf(stderr, "  -i, --input     Folder with input localization files.\n");
  fprintf(stderr, "  -o, --output    Directory for output archive.\n");
}

int main(int argc, char **argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  const auto args = mg::get_utf8_args(argc, argv);
  const char *prog = args.empty() ? "mzp_localize" : args[0].c_str();

  // Determine input and output directories
  std::filesystem::path cwd = std::filesystem::current_path();
  std::filesystem::path input_dir = cwd / "script_text";
  std::filesystem::path output_dir = cwd;

  // Manual argument parsing
  for (size_t i = 1; i < args.size(); ++i) {
    if (args[i] == "-i" || args[i] == "--input") {
      if (i + 1 >= args.size() || args[i + 1].empty() ||
          args[i + 1][0] == '-') {
        fprintf(stderr, "Error: --input requires an argument.\n");
        usage(prog);
        return -1;
      }
      input_dir = path_from_u8(args[++i]);
    } else if (args[i] == "-o" || args[i] == "--output") {
      if (i + 1 >= args.size() || args[i + 1].empty() ||
          args[i + 1][0] == '-') {
        fprintf(stderr, "Error: --output requires an argument.\n");
        usage(prog);
        return -1;
      }
      output_dir = path_from_u8(args[++i]);
    } else {
      fprintf(stderr, "Error: Unknown argument '%s'\n", args[i].c_str());
      usage(prog);
      return -1;
    }
  }

  if (!std::filesystem::is_directory(input_dir)) {
    fprintf(stderr, "Input directory %s does not exist.\n",
                    path_to_u8(input_dir).c_str());
    usage(prog);
    return -1;
  }

  // Initialize Mzp archive
  mg::data::Mzp mzp;

  // Process all .txt files in input folder
  try {
    for (const auto &entry : std::filesystem::directory_iterator(input_dir)) {
      if (entry.path().extension() != ".txt") continue;

      std::filesystem::path file_path = entry.path();
      printf("Processing: %s\n", path_to_u8(file_path).c_str());

      // Read file content
      std::string content;
      if (!mg::fs::read_file(file_path, content)) {
        fprintf(stderr, "Skipping empty or invalid file: %s\n",
                        path_to_u8(file_path).c_str());
        continue;
      }

      // Process text file to get offset and string tables
      auto [offset_table, string_table] = mg::data::make_table(content);
      if (offset_table.empty() || string_table.empty()) {
        fprintf(stderr, "Skipping empty or invalid file: %s\n",
                        path_to_u8(file_path).c_str());
        continue;
      }

      // Add tables to Mzp archive
      mzp.add_entry(offset_table);
      mzp.add_entry(string_table);
    }
  } catch (const std::filesystem::filesystem_error &e) {
    fprintf(stderr, "Filesystem error: %s\n", e.what());
    return -1;
  }

  // Generate output filename with timestamp
  auto t = std::time(nullptr);
  auto tm = *std::localtime(&t);
  std::filesystem::path output_file = output_dir /
      path_from_u8(mg::string::format(
                   "script_text_%04d%02d%02d-%02d%02d%02d.mrg",
                   tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                   tm.tm_hour, tm.tm_min, tm.tm_sec));

  // Write Mzp archive to string
  std::string mzp_data;
  mg::data::mzp_write(mzp, mzp_data);

  if (!output_dir.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(output_dir, ec);
    if (ec) {
      fprintf(stderr, "Failed to create output directory: %s: %s\n",
                      path_to_u8(output_dir).c_str(), ec.message().c_str());
      return -1;
    }
  }

  // Save to file
  if (!mg::fs::write_file(output_file, mzp_data)) {
    return -1;
  }

  printf("Created %s\n", path_to_u8(output_file).c_str());
  return 0;
}

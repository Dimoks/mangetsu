#include <string>
#include <cstring>
#include <cstdio>
#include <filesystem>

#include <mg/data/ccit.hpp>
#include <mg/util/fs.hpp>

static void usage(const char *program_name) {
  fprintf(stderr, "Usage: %s [-h] [-c] [-p PATH] file\n", program_name);
  fprintf(stderr, "Make a txt table from ccit or vice versa.\n\n");
  fprintf(stderr, "Positional arguments:\n");
  fprintf(stderr, "  file               File for convert.\n\n");
  fprintf(stderr, "Options:\n");
  fprintf(stderr, "  -h, --help         Show this help message and exit.\n");
  fprintf(stderr, "  -c, --ccit         Convert txt table to ccit.\n");
  fprintf(stderr, "  -p, --path <PATH>  Path to out file.\n");
}

static void short_usage(const char *program_name) {
  fprintf(stderr, "Usage: %s [options] file\n", program_name);
  fprintf(stderr, "Options: -h, --help; -c, --ccit; -p, --path PATH\n");
}

int main(int argc, char **argv) {
  // Parse arguments
  bool to_ccit = false;
  std::filesystem::path input_file, output_path;

  for (int i = 1; i < argc; ++i) {
    if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
      usage(argv[0]);
      return 0;
    }
    if (!strcmp(argv[i], "-c") || !strcmp(argv[i], "--ccit")) {
      to_ccit = true;
    } else if (!strcmp(argv[i], "-p") || !strcmp(argv[i], "--path")) {
      if (i + 1 >= argc || argv[i + 1][0] == '\0' || argv[i + 1][0] == '-') {
        fprintf(stderr, "Error: --path requires an argument.\n");
        short_usage(argv[0]);
        return -1;
      }
      output_path = argv[++i];
    } else if (argv[i][0] == '\0' || argv[i][0] == '-') {
      fprintf(stderr, "Unknown option or empty argument: %s\n", argv[i]);
      short_usage(argv[0]);
      return -1;
    } else if (input_file.empty()) {
      input_file = argv[i];
    } else {
      fprintf(stderr, "Error: Multiple input files: %s\n", argv[i]);
      short_usage(argv[0]);
      return -1;
    }
  }

  if (input_file.empty()) {
    fprintf(stderr, "Error: No input file specified.\n");
    short_usage(argv[0]);
    return -1;
  }

  // Determine output path
  if (output_path.empty()) {
    output_path = input_file;
    output_path.replace_extension(to_ccit ? ".ccit" : ".txt");
  }

  printf("Converting %s to %s\n", input_file.string().c_str(),
          output_path.string().c_str());

  // Read input file
  std::string input_data;
  if (!mg::fs::read_file(input_file.string().c_str(), input_data)) {
    return -1;
  }

  // Convert data
  std::string output_data;
  if (to_ccit) {
    if (!mg::data::txt_to_ccit(input_data, output_data)) {
      fprintf(stderr, "Fail to convert txt to ccit.\n");
      return -1;
    }
  } else {
    if (!mg::data::ccit_to_txt(input_data, output_data)) {
      fprintf(stderr, "Fail to convert ccit to txt.\n");
      return -1;
    }
  }

  std::filesystem::path output_dir = output_path.parent_path();

  if (!output_dir.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(output_dir, ec);
    if (ec) {
      fprintf(stderr, "Failed to create output directory: %s: %s\n",
                      output_dir.string().c_str(), ec.message().c_str());
      return -1;
    }
  }

  // Write output file
  if (!mg::fs::write_file(output_path.string().c_str(), output_data)) {
    return -1;
  }

  return 0;
}

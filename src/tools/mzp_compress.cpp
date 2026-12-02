#include <mg/data/mzp.hpp>
#include <mg/util/fs.hpp>
#include <mg/util/encoding.hpp>

#include <stdio.h>
#include <regex>
#include <fstream>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;
using mg::fs::path_from_u8;
using mg::fs::path_to_u8;

// Convert glob pattern to regex pattern.
static std::string glob_to_regex(const std::string &glob_pattern) {
  std::string regex_pattern;

  for (char ch : glob_pattern) {
    switch (ch) {
      case '*':
        regex_pattern += "[^/\\\\]*";
        break;
      case '?':
        regex_pattern += '.';
        break;
      case '.':
        regex_pattern += "\\.";
        break;
      case '+':
      case '(':
      case ')':
      case '[':
      case ']':
      case '{':
      case '}':
        regex_pattern += '\\';
        regex_pattern += ch;
        break;
      default:
        regex_pattern += ch;
        break;
    }
  }
  return regex_pattern;
}

// Check if pattern contains glob characters (* or ?).
static bool is_glob_pattern(const std::string &pattern) {
  return pattern.find('*') != std::string::npos ||
         pattern.find('?') != std::string::npos;
}

// Expand a glob pattern to matching files in a single directory.
static std::vector<fs::path> expand_glob_pattern(const std::string &pattern)
{
  std::vector<fs::path> matches;

  // If not a glob pattern and exists, add directly.
  if (!is_glob_pattern(pattern)) {
    if (fs::exists(path_from_u8(pattern))) {
      matches.push_back(path_from_u8(pattern));
    } else {
      fprintf(stderr, "Path %s does not exist.\n", pattern.c_str());
    }
    return matches;
  }

  // Extract directory and filename pattern.
  fs::path glob_path = path_from_u8(pattern);
  fs::path dir = glob_path.has_parent_path() ? glob_path.parent_path() : ".";
  std::string filename_pattern = path_to_u8(glob_path.filename());
  std::string regex_pattern = glob_to_regex(filename_pattern);
  std::regex regex_pattern_compiled(regex_pattern, std::regex_constants::icase);
  // Check if directory exists.
  if (!fs::is_directory(dir)) {
    fprintf(stderr, "Directory %s does not exist.\n", path_to_u8(dir).c_str());
    return matches;
  }

  // Collect matching files in the directory.
  try {
    for (const auto &entry : fs::directory_iterator(dir)) {
      if (entry.is_regular_file() &&
          std::regex_match(path_to_u8(entry.path().filename()),
                           regex_pattern_compiled)) {
        matches.push_back(entry.path());
      }
    }
  } catch (const fs::filesystem_error &e) {
    fprintf(stderr, "Error accessing directory %s: %s\n",
                    path_to_u8(dir).c_str(), e.what());
  }

  if (matches.empty()) {
    fprintf(stderr, "No files matched pattern: %s\n", pattern.c_str());
  }

  return matches;
}

int main(int argc, char **argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  const auto args = mg::get_utf8_args(argc, argv);
  const char *prog = args.empty() ? "mzp_compress" : args[0].c_str();

  if (args.size() < 3) {
    fprintf(stderr, "Usage: %s output input [input...]\n"
                    "  or: %s output @filelist.txt "
                    "(to read files from a list)\n"
                    "  or: %s output '*.txt' (to use a glob pattern)\n",
                    prog, prog, prog);
    return -1;
  }

  std::vector<fs::path> input_files;

  if (args.size() == 3) {
    std::string arg = args[2];

    if (arg.size() > 1 && arg[0] == '@') {
      std::filesystem::path filelist_path = path_from_u8(arg.substr(1));
      std::ifstream filelist(filelist_path);
      if (!filelist) {
        fprintf(stderr, "Failed to open file list: %s\n",
                        path_to_u8(filelist_path).c_str());
        return -1;
      }

      std::string line;
      while (std::getline(filelist, line)) {
        input_files.push_back(line);
      }
    } else if (is_glob_pattern(arg)) {
      input_files = expand_glob_pattern(arg);
    } else {
      if (!fs::is_regular_file(path_from_u8(arg))) {
        fprintf(stderr, "File '%s' does not exist.\n", arg.c_str());
        return -1;
      }
      input_files.push_back(path_from_u8(arg));
    }
  } else {
    for (size_t i = 2; i < args.size(); i++) {
      if (!fs::is_regular_file(path_from_u8(args[i]))) {
        fprintf(stderr, "File '%s' does not exist.\n", args[i].c_str());
        continue;
      }
      input_files.push_back(path_from_u8(args[i]));
    }
  }

  fs::path output_path = path_from_u8(args[1]);

  // Construct new MZP
  mg::data::Mzp mzp;

  // Read each input file as a new MZP record
  for (const auto &input_file : input_files) {
    std::string entry_data;
    if (!mg::fs::read_file(input_file, entry_data)) {
      return -1;
    }

    printf("Adding file %s\n", path_to_u8(input_file).c_str());
    mzp.entry_headers.emplace_back();
    mzp.entry_data.emplace_back(entry_data);
  }

  // Write out the archive
  std::string mzp_out;
  mg::data::mzp_write(mzp, mzp_out);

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

  if (!mg::fs::write_file(output_path, mzp_out)) {
    return -1;
  }

  printf("Wrote %zu bytes to %s\n", mzp_out.size(), args[1].c_str());

  return 0;
}

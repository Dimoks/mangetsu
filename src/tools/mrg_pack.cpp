#include <mg/data/mrg.hpp>
#include <mg/data/nam.hpp>
#include <mg/data/nxx.hpp>
#include <mg/util/fs.hpp>
#include <mg/util/string.hpp>
#include <mg/util/encoding.hpp>

#include <filesystem>
#include <sstream>
#include <string>
#include <stdio.h>

#ifdef _WIN32
#include <windows.h>
#endif

using mg::fs::path_from_u8;
using mg::fs::path_to_u8;

static void usage(const char *prog) {
  fprintf(stderr, "%s output_basename [--names name_list] inputs...\n", prog);
}

int main(int argc, char **argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  const auto args = mg::get_utf8_args(argc, argv);
  const char *prog = args.empty() ? "mrg_pack" : args[0].c_str();

  if (args.size() < 3) {
    usage(prog);
    return -1;
  }

  // Parse args
  std::filesystem::path output_basepath = path_from_u8(args[1]);
  std::filesystem::path names_file;
  std::vector<std::filesystem::path> inputs;
  for (size_t i = 2; i < args.size(); i++) {
    // Is this a names flag?
    if (args[i] == "--names") {
      // Do we have the next arg?
      if (i + 1 >= args.size() || args[i + 1].empty()) {
        fprintf(stderr, "Missing argument for --names\n");
        usage(prog);
        return -1;
      }
      names_file = path_from_u8(args[i + 1]);
      // Advance arg pointer past filename
      i++;
      continue;
    }

    // If it's not a flag, add it to the list of input files
    inputs.emplace_back(path_from_u8(args[i]));
  }

  // Read in each source file to a MRG entry
  mg::data::Mrg mrg;
  for (const auto &input : inputs) {
    std::string data;
    if (!mg::fs::read_file(input, data)) {
      return -1;
    }

    // Attempt to detect certain compressed formats, so that we can put the
    // correct decompressed size in the hed
    bool compressed = false;
    uint64_t decompressed_size = -1;

    // Nxx?
    {
      mg::data::Nxx nxx_header;
      if (extract_nxx_header(data, nxx_header)) {
        compressed = true;
        decompressed_size = nxx_header.size;
      }
    }

    mrg.entries.emplace_back(data, compressed, decompressed_size);
  }

  // If we were given a name file, create a NAM file as well
  mg::data::Nam nam;
  if (!names_file.empty()) {
    std::string name_data;
    if (!mg::fs::read_file(names_file, name_data)) {
      return -1;
    }

    // Split the name input file on newline to get a list of names
    std::stringstream ss(name_data);
    std::string line;
    while (std::getline(ss, line, '\n')) {
      nam.names.emplace_back(line);
    }
  }

  // Serialize mrg/hed
  std::string mrg_out, hed_out;
  if (!mg::data::mrg_write(mrg, hed_out, mrg_out)) {
    fprintf(stderr, "Failed to pack MRG\n");
    return -1;
  }

  // Write outputs
  std::filesystem::path hed_path = output_basepath;
  std::filesystem::path mrg_path = output_basepath;
  hed_path.replace_extension(".hed");
  mrg_path.replace_extension(".mrg");
  std::filesystem::path output_dir = output_basepath.parent_path();

  if (!output_dir.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(output_dir, ec);
    if (ec) {
      fprintf(stderr, "Failed to create output directory: %s: %s\n",
                      path_to_u8(output_dir).c_str(), ec.message().c_str());
      return -1;
    }
  }

  if (!mg::fs::write_file(hed_path, hed_out)) {
    return -1;
  }
  if (!mg::fs::write_file(mrg_path, mrg_out)) {
    return -1;
  }

  // Serialize nam if given
  std::string nam_out;
  if (nam.names.size() != 0) {
    if (!mg::data::nam_write(nam, nam_out)) {
      fprintf(stderr, "Failed to serialize NAM\n");
      return -1;
    }

    std::filesystem::path nam_path = output_basepath;
    nam_path.replace_extension(".nam");
    if (!mg::fs::write_file(nam_path, nam_out)) {
      return -1;
    }
  }

  return 0;
}

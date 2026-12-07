#include <mg/data/mrg.hpp>
#include <mg/data/nam.hpp>
#include <mg/util/fs.hpp>
#include <mg/util/string.hpp>
#include <mg/util/encoding.hpp>

#include <filesystem>
#include <stdio.h>

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;
using mg::fs::path_from_u8;
using mg::fs::path_to_u8;

static void usage(const char *program_name) {
  fprintf(stderr, "%s [--csv] input_basename\n", program_name);
}

int main(int argc, char **argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  // Parse args
  bool csv = false;
  std::filesystem::path input_basepath;

  const auto args = mg::get_utf8_args(argc, argv);
  const char *prog = args.empty() ? "mrg_info" : args[0].c_str();

  for (size_t i = 1; i < args.size(); i++) {
    if (args[i] == "--csv") {
      csv = true;
      continue;
    }
    if (input_basepath.empty()) {
      input_basepath = path_from_u8(args[i]);
      continue;
    }
    usage(prog);
    return -1;
  }

  if (input_basepath.empty()) {
    usage(prog);
    return -1;
  }

  // Test for input files
  std::filesystem::path hed_path = input_basepath;
  std::filesystem::path mrg_path = input_basepath;
  hed_path.replace_extension(".hed");
  mrg_path.replace_extension(".mrg");

  if (!std::filesystem::is_regular_file(hed_path) ||
      !std::filesystem::is_regular_file(mrg_path)) {
    fprintf(stderr, "Archive %s does not exist.\n",
            path_to_u8(input_basepath).c_str());
    return -1;
  }

  // Read raw data for hed files
  std::string hed_raw;
  if (!mg::fs::read_file(hed_path, hed_raw)) return -1;

  // Try and map the mrg data
  std::vector<mg::data::Mrg::PackedEntryHeader> entries;
  if (!mg::data::mrg_read_headers(hed_raw, entries)) return -1;

  // Try and read the NAM table as well. If we can't that's OK
  std::filesystem::path nam_path = input_basepath;
  nam_path.replace_extension(".nam");
  std::string nam_raw;
  mg::data::Nam nam;
  const bool has_nam = mg::fs::read_file(nam_path, nam_raw) &&
                       nam_read(nam_raw, nam);

  // If we have a NAM and MRG, assert that the filename count matches the entry
  // count
  if (has_nam && entries.size() != nam.names.size()) {
    fprintf(stderr,
            "MRG entry count (%zu) does not match NAM entry count (%zu)\n",
            entries.size(), nam.names.size());
    return -1;
  }

  // Print some info
  for (unsigned i = 0; i < entries.size(); i++) {
    const std::string name_info =
        !has_nam ? ""
                 : mg::string::format(", Name: '%s'", nam.names[i].c_str());
    const bool is_compressed = entries[i].size_sectors !=
                               entries[i].size_uncompressed_sectors;
    const std::string compress_info =
        !is_compressed
            ? ""
            : mg::string::format(", Uncompressed size 0x%08x sectors",
                                 entries[i].size_uncompressed_sectors);
    if (csv) {
      printf("%u,0x%08x,0x%08x,0x%08x,%s\n", i, entries[i].offset,
             entries[i].size_sectors,
             entries[i].size_uncompressed_sectors,
             has_nam ? nam.names[i].c_str() : "");
    } else {
      printf("Entry %8u: Offset 0x%08x, Size 0x%08x sectors%s%s\n", i,
             entries[i].offset, entries[i].size_sectors,
             compress_info.c_str(), name_info.c_str());
    }
  }

  return 0;
}

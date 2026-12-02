#include <filesystem>
#include <set>
#include <stdio.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include <mg/data/mrg.hpp>
#include <mg/data/nam.hpp>
#include <mg/util/fs.hpp>
#include <mg/util/string.hpp>
#include <mg/util/encoding.hpp>

using mg::fs::path_from_u8;
using mg::fs::path_to_u8;

static void usage(const char *program_name) {
  fprintf(stderr, "%s [-i index...] input_basename [output_dir]\n",
          program_name);
}

int main(int argc, char **argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  // Parse args
  bool targeted_extract = false;
  std::set<long> extract_indices;

  const auto args = mg::get_utf8_args(argc, argv);
  const char *prog = args.empty() ? "mrg_extract" : args[0].c_str();

  std::filesystem::path input_basepath;
  std::filesystem::path output_path;
  for (size_t i = 1; i < args.size(); i++) {
    if (args[i] == "-i") {
      // Check it is followed by an index
      if (i + 1 >= args.size() || args[i + 1].empty() ||
          args[i + 1][0] == '-') {
        fprintf(stderr, "Missing argument for -i\n");
        return -1;
      }

      // Entry specifier
      targeted_extract = true;
      char *endptr;
      long extract_idx = strtol(args[i + 1].c_str(), &endptr, 0);
      if (endptr == args[i + 1].c_str() || *endptr != '\0') {
        fprintf(stderr, "Failed to parse index '%s'\n", args[i + 1].c_str());
        usage(prog);
        return -1;
      }

      // Add to extract set
      extract_indices.emplace(extract_idx);

      // Skip arg and loop
      i++;
      continue;
    }

    // Basename?
    if (input_basepath.empty()) {
      input_basepath = path_from_u8(args[i]);
      continue;
    }

    // Output dir?
    if (output_path.empty()) {
      output_path = path_from_u8(args[i]);
      continue;
    }

    // Invalid state
    usage(prog);
    return -1;
  }

  // Check args are OK
  if (input_basepath.empty()) {
    usage(prog);
    return -1;
  }

  // Test for input files
  std::filesystem::path hed_path = input_basepath;
  std::filesystem::path mrg_path = input_basepath;
  hed_path.replace_extension(".hed");
  mrg_path.replace_extension(".mrg");

  // Read raw data for hed file
  std::string hed_raw;
  if (!mg::fs::read_file(hed_path, hed_raw)) {
    return -1;
  }

  // Try and map the mrg data
  std::shared_ptr<mg::fs::MappedFile> mrg_data =
      mg::fs::MappedFile::open(mrg_path);
  if (mrg_data == nullptr) {
    return -1;
  }

  // Try and read the NAM table as well. If we can't that's OK
  std::filesystem::path nam_path = input_basepath;
  nam_path.replace_extension(".nam");
  std::string nam_raw;
  mg::data::Nam nam;
  const bool has_nam = mg::fs::read_file(nam_path, nam_raw) &&
                       nam_read(nam_raw, nam);

  // Parse the MRG data
  auto mrg = mg::data::MappedMrg::parse(hed_raw, mrg_data);
  if (mrg == nullptr) {
    return -1;
  }

  // If we have a NAM and MRG, assert that the filename count matches the entry
  // count
  if (has_nam && mrg->entries().size() != nam.names.size()) {
    fprintf(stderr,
            "MRG entry count (%zu) does not match NAM entry count (%zu)\n",
            mrg->entries().size(), nam.names.size());
    return -1;
  }

  // Ensure output dir exists
  std::filesystem::path output_dir = !output_path.empty() ? output_path : ".";
  if (!output_dir.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(output_dir, ec);
    if (ec) {
      fprintf(stderr, "Failed to create output directory: %s: %s\n",
                      path_to_u8(output_dir).c_str(), ec.message().c_str());
      return -1;
    }
  }

  // Utility method to write an index to an output file
  std::string output_basename = path_to_u8(input_basepath.stem());
  auto write_entry = [&](unsigned index) -> int {
    std::string output_filename =
        mg::string::format("%s.%08lu.dat", output_basename.c_str(), index);

    // If we have a name table, use that name as well
    if (has_nam) {
      output_filename =
          mg::string::format("%s.%08lu.%s.dat", output_basename.c_str(), index,
                             nam.names[index].c_str());
    }

    auto entry_data = mrg->entry_data(index);
    output_path = output_dir / path_from_u8(output_filename);
    if (!mg::fs::write_file(output_path, entry_data)) {
      return -1;
    }
    printf("Wrote %zu bytes to %s\n", entry_data.size(),
            path_to_u8(output_path).c_str());

    return 0;
  };

  // Iterate the mrg entries and emit
  if (!targeted_extract) {
    for (std::vector<std::string>::size_type i = 0; i < mrg->entries().size();
         i++) {
      write_entry(i);
    }
  } else {
    for (long i : extract_indices) {
      write_entry(i);
    }
  }

  return 0;
}

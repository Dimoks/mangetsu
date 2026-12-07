#include <mg/data/mzp.hpp>
#include <mg/util/fs.hpp>
#include <mg/util/encoding.hpp>

#include <stdio.h>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#endif

using mg::fs::path_from_u8;

int main(int argc, char **argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  const auto args = mg::get_utf8_args(argc, argv);
  const char *prog = args.empty() ? "mzp_info" : args[0].c_str();

  if (args.size() != 2) {
    fprintf(stderr, "%s infile\n", prog);
    return -1;
  }

  // Read input file
  std::string archive_data;
  if (!mg::fs::read_file(path_from_u8(args[1]), archive_data)) {
    return -1;
  }

  // Extract header
  mg::data::Mzp mzp;
  if (!mg::data::mzp_read(archive_data, mzp)) {
    fprintf(stderr, "Failed to parse archive\n");
    return -1;
  }

  fprintf(stderr, "MZP archive of %zu elements:\n", mzp.entry_headers.size());
  for (size_t i = 0; i < mzp.entry_headers.size(); ++i) {
    fprintf(stderr, "MzpArchiveEntry %zu:\n", i);
    mzp.entry_headers[i].print();
  }

  for (unsigned i = 0; i < mzp.entry_headers.size(); i++) {
    for (unsigned j = i + 1; j < mzp.entry_headers.size(); j++) {
      // Do these ranges overlap
      auto &entry_i = mzp.entry_headers[i];
      auto &entry_j = mzp.entry_headers[j];
      const uint32_t entry_i_start = entry_i.data_offset_relative();
      const uint32_t entry_i_end = entry_i_start + entry_i.entry_data_size();
      const uint32_t entry_j_start = entry_j.data_offset_relative();
      if (entry_j_start >= entry_i_start && entry_j_start <= entry_i_end) {
        fprintf(stderr, "Entry %u begins inside of entry %u\n", j, i);
      }
    }
  }

  return 0;
}

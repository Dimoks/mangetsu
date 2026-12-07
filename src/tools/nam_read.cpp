#include <mg/data/nam.hpp>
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
  const char *prog = args.empty() ? "nam_read" : args[0].c_str();

  if (args.size() != 2) {
    fprintf(stderr, "%s infile\n", prog);
    return -1;
  }

  // Read input file
  std::string archive_data;
  if (!mg::fs::read_file(path_from_u8(args[1]), archive_data)) {
    return -1;
  }

  // Parse nam
  mg::data::Nam nam;
  if (!mg::data::nam_read(archive_data, nam)) {
    fprintf(stderr, "Failed to parse file\n");
    return -1;
  }

  for (auto &name : nam.names) {
    printf("%s\n", name.c_str());
  }

  return 0;
}

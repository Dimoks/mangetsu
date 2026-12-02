#include <filesystem>
#include <stdio.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include <mg/data/hfa.hpp>
#include <mg/util/fs.hpp>
#include <mg/util/encoding.hpp>

using mg::fs::path_from_u8;
using mg::fs::path_to_u8;

static void usage(const char *program_name) {
  fprintf(stderr, "%s input_file [output_dir]\n", program_name);
}

int main(int argc, char **argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  const auto args = mg::get_utf8_args(argc, argv);
  const char *prog = args.empty() ? "hfa_extract" : args[0].c_str();

  // Parse args
  std::filesystem::path input_basename;
  std::filesystem::path output_path;
  for (size_t i = 1; i < args.size(); i++) {
    // Basename?
    if (input_basename.empty()) {
      input_basename = path_from_u8(args[i]);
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
  if (input_basename.empty()) {
    usage(prog);
    return -1;
  }

  // Map the file
  std::shared_ptr<mg::fs::MappedFile> hfa_data =
      mg::fs::MappedFile::open(input_basename);
  if (hfa_data == nullptr) {
    return -1;
  }

  // Parse the data
  auto hfa = mg::data::MappedHfa::parse(hfa_data);
  if (hfa == nullptr) {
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
  auto write_entry = [&](unsigned index) -> int {
    auto entry_data = hfa->entry_data(index);
    std::filesystem::path output_path = output_dir;
    output_path /= path_from_u8(hfa->entries().at(index).filename);
    if (!mg::fs::write_file(output_path, entry_data)) {
      return -1;
    }
    printf("Wrote %zu bytes to %s\n", entry_data.size(),
            path_to_u8(output_path).c_str());

    return 0;
  };

  // Iterate the mrg entries and emit
  for (std::vector<std::string>::size_type i = 0; i < hfa->entries().size();
       i++) {
    write_entry(i);
  }

  return 0;
}

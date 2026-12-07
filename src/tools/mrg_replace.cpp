#include <filesystem>
#include <map>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include <mg.hpp>
#include <mg/data/mrg.hpp>
#include <mg/data/nam.hpp>
#include <mg/data/nxx.hpp>
#include <mg/util/fs.hpp>
#include <mg/util/string.hpp>
#include <mg/util/encoding.hpp>

using mg::fs::path_from_u8;
using mg::fs::path_to_u8;

static void usage(const char *program_name) {
  fprintf(
      stderr,
      "%s -iINDEX1 file1 [-iINDEX2 file2...] input_basename output_basename\n",
      program_name);
}

int main(int argc, char **argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  const auto args = mg::get_utf8_args(argc, argv);
  const char *prog = args.empty() ? "mrg_replace" : args[0].c_str();

  // Parse args
  std::map<long, std::filesystem::path> replace_indices;
  std::filesystem::path input_basepath;
  std::filesystem::path output_basepath;

  for (size_t i = 1; i < args.size(); i++) {
    if (args[i].compare(0, 2, "-i") == 0 && args[i].size() > 2) {
      // Check that the rest of the string is a valid number
      const char* start = args[i].c_str() + 2;
      char *endptr;
      long replace_idx = strtol(start, &endptr, 0);
      if (endptr == start) {
        fprintf(stderr, "Failed to parse index '%s'\n", args[i].c_str() + 2);
        usage(prog);
        return -1;
      }

      // Do we have a filename to go in this slot
      if (i + 1 >= args.size() || !args[i + 1].empty() ||
          args[i + 1][0] == '-') {
        fprintf(stderr, "No file provided for replacement at index %ld\n",
                replace_idx);
        usage(prog);
        return -1;
      }

      // Add to extract set
      replace_indices[replace_idx] = path_from_u8(args[i + 1]);

      // Skip arg and loop
      i++;
      continue;
    }

    // Basenames?
    if (input_basepath.empty()) {
      input_basepath = path_from_u8(args[i]);
      continue;
    }
    if (output_basepath.empty()) {
      output_basepath = path_from_u8(args[i]);
      continue;
    }

    // Invalid state
    usage(prog);
    return -1;
  }

  // Check args are OK
  if (input_basepath.empty() || output_basepath.empty()) {
    usage(prog);
    return -1;
  }

  if (output_basepath == input_basepath) {
    fprintf(stderr, "Specify a path for 'output_basename' that differs from "
            "'input_basename' for the new HED+MRG[+NAM] archive.\n");
    usage(prog);
    return -1;
  }

  if (replace_indices.size() == 0) {
    fprintf(stderr, "No files to replace - exiting\n");
    usage(prog);
    return -1;
  }

  // Load each of the replace files
  std::map<long, std::unique_ptr<mg::fs::MappedFile>> replacement_files;
  for (auto &[index, filename] : replace_indices) {
    auto mapped = mg::fs::MappedFile::open(filename);
    if (mapped == nullptr) {
      return -1;
    }
    replacement_files[index] = std::move(mapped);
  }

  // Check for the original mrg/hed files
  std::filesystem::path input_hed_path = input_basepath;
  std::filesystem::path input_mrg_path = input_basepath;
  input_hed_path.replace_extension(".hed");
  input_mrg_path.replace_extension(".mrg");

  if (!std::filesystem::is_regular_file(input_hed_path) ||
      !std::filesystem::is_regular_file(input_mrg_path)) {
    fprintf(stderr, "The source HED+MRG[+NAM] archive %s does not exist.\n",
                    path_to_u8(input_basepath).c_str());
    return -1;
  }

  // Read raw data for hed file
  std::string hed_raw;
  if (!mg::fs::read_file(input_hed_path, hed_raw)) {
    return -1;
  }

  // Try and map the mrg data
  std::shared_ptr<mg::fs::MappedFile> mrg_data =
      mg::fs::MappedFile::open(input_mrg_path);
  if (mrg_data == nullptr) {
    return -1;
  }

  // Parse the MRG data
  auto mrg = mg::data::MappedMrg::parse(hed_raw, mrg_data);
  if (mrg == nullptr) {
    return -1;
  }

  std::filesystem::path output_dir = output_basepath.parent_path();

  if (!output_dir.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(output_dir, ec);
    if (ec) {
      fprintf(stderr, "Failed to create output directory %s: %s\n",
                      path_to_u8(output_dir).c_str(), ec.message().c_str());
      return -1;
    }
  }

  // Make output paths
  std::filesystem::path output_hed_path = output_basepath;
  std::filesystem::path output_mrg_path = output_basepath;
  output_hed_path.replace_extension(".hed");
  output_mrg_path.replace_extension(".mrg");

  mg::fs::OutputsGuard out_guard({output_mrg_path, output_hed_path});

  // Open hed output
  const int hed_fd = mg::fs::open_for_write(output_hed_path);
  if (hed_fd == -1) {
    fprintf(stderr, "Failed to open '%s' - %s\n",
                    path_to_u8(output_hed_path).c_str(), strerror(errno));
    return -1;
  }
  std::shared_ptr<void> _defer_close_hed_fd(nullptr, [hed_fd](void *) {
                                              mg::fs::close_fd(hed_fd); });

  // Open mrg output
  const int mrg_fd = mg::fs::open_for_write(output_mrg_path);
  if (mrg_fd == -1) {
    fprintf(stderr, "Failed to open '%s' - %s\n",
                    path_to_u8(output_mrg_path).c_str(), strerror(errno));
    return -1;
  }
  std::shared_ptr<void> _defer_close_mrg_fd(nullptr, [mrg_fd](void *) {
                                              mg::fs::close_fd(mrg_fd); });

  // Padding buffer for rounding to the nearest segment
  char padding[mg::data::Mrg::SECTOR_SIZE];
  memset(padding, 0x0, sizeof(padding));

  // Generate our new hed/mrg files
  ssize_t mrg_write_offset = 0;

  printf("Replace %zu files in %s\n", replacement_files.size(),
          path_to_u8(output_mrg_path).c_str());

  for (unsigned i = 0; i < mrg->entries().size(); i++) {

    // Create the header for this next entry. Offset must always be the new
    // current mrg offset.
    mg::data::Mrg::PackedEntryHeader header;
    header.offset = mrg_write_offset / mg::data::Mrg::SECTOR_SIZE;

    // Do we want to replace this index?
    const bool replace_index = replace_indices.find(i) != replace_indices.end();

    // Calculate the file size in header
    if (replace_index) {
      // Use size / data from the replacement table
      const auto &replacement_data = replacement_files.at(i);
      header.size_sectors =
          mg::data::Mrg::size_in_sectors(replacement_data->size());
      header.size_uncompressed_sectors = header.size_sectors;

      // If this is a known compress format, update the decompressed sector size
      {
        mg::data::Nxx nxx_header;
        if (extract_nxx_header(replacement_data->string_view(), nxx_header)) {
          header.size_uncompressed_sectors =
              mg::data::Mrg::size_in_sectors(nxx_header.size);
        }
      }
    } else {
      // Use the sizes / data from the old header
      const auto &old_header = mrg->entries()[i];
      header.size_sectors = old_header.size_sectors;
      header.size_uncompressed_sectors = old_header.size_uncompressed_sectors;
    }

    // Write the data segment
    if (replace_index) {
      // Write the new data
      const auto &replacement_data = replacement_files.at(i);
      if(!mg::fs::write_exact(mrg_fd, replacement_data->data(),
                              replacement_data->size(), "mrg data")) {
        return -1;
      }
      mrg_write_offset += replacement_data->size();

      // Pad to the nearest sector
      const ssize_t bytes_to_pad =
          (header.size_sectors * mg::data::Mrg::SECTOR_SIZE) -
          replacement_data->size();
      MG_CHECK_INT(bytes_to_pad >= 0);
      if(!mg::fs::write_exact(mrg_fd, padding, bytes_to_pad, "mrg padding")) {
        return -1;
      }
      mrg_write_offset += bytes_to_pad;
    } else {
      const auto old_data = mrg->entry_data(i);
      if(!mg::fs::write_exact(mrg_fd, old_data.data(), old_data.size(),
                              "mrg old")) {
        return -1;
      }
      mrg_write_offset += old_data.size();
    }

    // Write the hew HED entry
    header.to_file_order();
    if(!mg::fs::write_exact(hed_fd, &header, sizeof(header), "hed entry")) {
      return -1;
    }
  }

  // Write two all-F HED entries to indicate EOF
  char eof[sizeof(mg::data::Mrg::PackedEntryHeader) * 2];
  memset(eof, 0xFF, sizeof(eof));
  if(!mg::fs::write_exact(hed_fd, eof, sizeof(eof), "hed eof")) {
    return -1;
  }

  out_guard.commit();

  printf("Wrote %s .hed and .mrg", path_to_u8(output_basepath).c_str());

  return 0;
}

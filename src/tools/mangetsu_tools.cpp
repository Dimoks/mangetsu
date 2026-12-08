#include <map>
#include <set>
#include <string>
#include <cstring>
#include <cstdio>
#include <cctype>
#include <vector>
#include <regex>
#include <charconv>
#include <optional>
#include <unordered_set>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#endif

#include <mg.hpp>
#include <mg/data/hfa.hpp>
#include <mg/data/ccit.hpp>
#include <mg/data/lenzu.hpp>
#include <mg/data/cbg.hpp>
#include <mg/data/mzp.hpp>
#include <mg/data/mzpimage.hpp>
#include <mg/data/offsets_table.hpp>
#include <mg/data/mzx.hpp>
#include <mg/data/mrg.hpp>
#include <mg/data/nam.hpp>
#include <mg/data/nxx.hpp>
#include <mg/data/bntx.hpp>
#include <mg/util/fs.hpp>
#include <mg/util/string.hpp>
#include <mg/util/encoding.hpp>

namespace fs = std::filesystem;
using mg::string::toLower;
using mg::fs::path_from_u8;
using mg::fs::path_to_u8;

static const std::vector<std::string> KNOWN_EXTENSIONS =
      {".cbg", ".mzp", ".ccit", ".chs", ".ctd", ".mp4", ".hw"};

static bool as_is = false;
static bool mzx_invert = false;
static bool mrg_csv = false;
static std::set<long> indexes;

// srgb=true  — force sRGB type when replacing textures in BNTX (default).
// srgb=false — keep format as-is (--keep-format).
static bool srgb = true;

// Check if string ends with suffix
static bool ends_with(const std::string &str, const std::string &suffix) {

  return str.size() >= suffix.size() && toLower(str).compare(str.size() -
                       suffix.size(), suffix.size(), suffix) == 0;
}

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

// Check if path is a directory or potential directory.
static bool isPotentialDirectory(const std::string &path) {

  if (is_glob_pattern(path)) return false;

  if (fs::is_directory(path_from_u8(path))) return true;

  size_t dotIndex = path.rfind('.');
  if (dotIndex == std::string::npos) return true;

  if (dotIndex + 1 < path.length()) {
    for (size_t i = dotIndex + 1; i < path.length(); ++i) {
      if (path[i] == fs::path::preferred_separator) return true;
    }
    return false;
  }
  return false;
}

// Expand a glob pattern to matching files in a single directory.
static std::vector<std::string> expand_glob_pattern(const std::string &pattern)
{
  std::vector<std::string> matches;

  // If not a glob pattern and exists, add directly.
  if (!is_glob_pattern(pattern)) {
    if (fs::exists(path_from_u8(pattern))) {
      matches.push_back(pattern);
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
        matches.push_back(path_to_u8(entry.path()));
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

// Collect all files in a directory.
static std::vector<std::string> walk_directory(const fs::path &dir) {

  std::vector<std::string> files;

  try {
    for (const auto &entry : fs::directory_iterator(dir)) {
      if (entry.is_regular_file()) files.push_back(path_to_u8(entry.path()));
    }
  } catch (const fs::filesystem_error &e) {
    fprintf(stderr, "Error accessing directory %s: %s\n",
                    path_to_u8(dir).c_str(), e.what());
  }

  if (files.empty()) {
    fprintf(stderr, "No files found in directory %s\n",
                    path_to_u8(dir).c_str());
  }

  return files;
}

// Group files by their parent directory for injection.
static std::map<std::string, std::vector<fs::path>>
group_files_by_subdir(const fs::path &root_dir) {

  std::map<std::string, std::vector<fs::path>> subdir_files;

  for (const auto &dir_entry : fs::directory_iterator(root_dir)) {
    if (!dir_entry.is_directory()) continue;

    const fs::path &subdir_path = dir_entry.path();
    const std::string subdir = path_to_u8(subdir_path.filename());

    for (const auto &file_entry : fs::directory_iterator(subdir_path)) {
      if (file_entry.is_regular_file()) {
        subdir_files[subdir].push_back(file_entry.path());
      }
    }
  }
  return subdir_files;
}

// Get output path with appropriate extension based on entry name.
static fs::path get_output_path(const std::string &name,
                                const fs::path &output_dir) {

  size_t ext_pos = name.rfind('.');

  if (ext_pos == std::string::npos) {
    fprintf(stderr, "No extension found in filename: %s\n", name.c_str());
    return output_dir / path_from_u8(name);
  }

  std::string extension = toLower(name.substr(ext_pos + 1));
  std::string base_name = name.substr(0, ext_pos);
  std::string new_extension = extension;

  if (!as_is) {
    if (extension == "cbg" || extension == "mzp") {
      new_extension = "png";
    } else if (extension == "ctd") {
      new_extension = "txt";
    } else if (extension == "mp4" || extension == "chs" ||
               extension == "ccit" || extension == "hw") {
      new_extension = extension;
    }
  }

  fs::path output_path = output_dir;
  output_path /= path_from_u8(base_name + "." + new_extension);
  return output_path;
}

static std::string get_extension(const std::string &name) {

  size_t pos = name.rfind('.');
  return pos != std::string::npos ? toLower(name.substr(pos)) : "";
}

static std::string get_base_name(const std::string &name) {

  size_t pos = name.rfind('.');
  return pos != std::string::npos ? name.substr(0, pos) : name;
}

static bool is_space(char c) {
  return std::isspace(static_cast<unsigned char>(c)) != 0;
}

static bool paths_from_file(const std::string &paths_file,
                            std::vector<std::string> &paths) {
  std::string content;
  if (!mg::fs::read_file(path_from_u8(paths_file), content)) return false;

  size_t start = 0;
  for (size_t i = 0; i <= content.size(); ++i) {
    if (i == content.size() || content[i] == '\n') {
      size_t end = i;
      if (end > start && content[end - 1] == '\r') --end; // strip CR from CRLF

      while (start < end && is_space(content[start])) ++start;
      while (end > start && is_space(content[end - 1])) --end;

      if (end > start) paths.emplace_back(content.substr(start, end - start));
      start = i + 1;
    }
  }
  return true;
}

// Helper function to open HFA archive.
static std::unique_ptr<mg::data::HfaArchive>
open_hfa_archive(const fs::path &path) {

  auto unique_file = mg::fs::MappedFile::open(path);

  if (!unique_file) return nullptr;

  auto file = std::shared_ptr<mg::fs::MappedFile>(std::move(unique_file));
  auto hfa = std::make_unique<mg::data::HfaArchive>(path_to_u8(path));
  hfa->open(file);
  return hfa;
}

static int listing_hfa(std::vector<std::string> &archives,
                       std::vector<std::string> &paths) {
  // Handle listing files in HFA archives.
  if (archives.empty()) {
    fprintf(stderr, "HFA archives or directory with them not "
                    "specified for listing files in them.\n");
    return -1;
  }

  // Expand archive if it's a glob pattern or directory.
  std::vector<std::string> arc_candidates;
  if (archives.size() == 1 && is_glob_pattern(archives[0])) {
    arc_candidates = expand_glob_pattern(archives[0]);
  } else if (archives.size() == 1 &&
             fs::is_directory(path_from_u8(archives[0]))) {
    // Apply *.hfa pattern for directory.
    arc_candidates = expand_glob_pattern(archives[0] + "/*.hfa");
  } else {
    arc_candidates = archives;
  }

  if (arc_candidates.empty()) {
    fprintf(stderr, "No HFA archives found for listing files in them.\n");
    return -1;
  }

  if (!paths.empty() && (paths.size() > 1 || !isPotentialDirectory(paths[0]))) {
    fprintf(stderr, "Specify in --paths a directory for "
                    "listing files in HFA archives.\n");
    return -1;
  }

  std::vector<fs::path> archive_files;
  archive_files.reserve(arc_candidates.size());
  for (const auto &s : arc_candidates) archive_files.push_back(path_from_u8(s));

  fs::path output_dir, output_path;

  for (const auto &archive : archive_files) {

    if (!fs::is_regular_file(archive)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(archive).c_str());
      continue;
    }

    auto hfa = open_hfa_archive(archive);

    if (!hfa) {
      fprintf(stderr, "Failed to open HFA archive: %s\n",
                      path_to_u8(archive).c_str());
      continue;
    }

    if (paths.empty()) {
      output_dir = archive.parent_path() / "lists";
    } else {
      output_dir = path_from_u8(paths[0]);
    }

    output_path = output_dir / archive.stem();
    output_path.replace_extension(".txt");

    std::string output;

    for (const auto &entry : *hfa) {
      output += entry.filename() + "\n";
    }

    if (!output_dir.empty()) {
      std::error_code ec;
      fs::create_directories(output_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory: %s: %s\n",
                        path_to_u8(output_dir).c_str(), ec.message().c_str());
        return -1;
      }
    }

    if (!mg::fs::write_file(output_path, output)) continue;

    printf("Wrote list to %s\n", path_to_u8(output_path).c_str());
  }

  return 0;
}

static int hfa_extract(std::vector<std::string> &archives,
                       std::vector<std::string> &paths,
                       std::vector<std::string> &names) {
  // Handle extracting files from HFA archives.
  if (archives.empty()) {
    fprintf(stderr, "HFA archives or directory with them "
                    "not specified for extract.\n");
    return -1;
  }

  // Expand archive if it's a glob pattern or directory.
  std::vector<std::string> arc_candidates;
  if (archives.size() == 1 && is_glob_pattern(archives[0])) {
    arc_candidates = expand_glob_pattern(archives[0]);
  } else if (archives.size() == 1 &&
             fs::is_directory(path_from_u8(archives[0]))) {
    // Apply *.hfa pattern for directory.
    arc_candidates = expand_glob_pattern(archives[0] + "/*.hfa");
  } else {
    arc_candidates = archives;
  }

  if (arc_candidates.empty()) {
    fprintf(stderr, "No HFA archives found to extract.\n");
    return -1;
  }

  if ((!names.empty() || !indexes.empty()) && arc_candidates.size() > 1) {
    fprintf(stderr, "Specify only one HFA archive when "
                    "specifying names or indexes of files to extract.\n");
    return -1;
  }

  std::vector<fs::path> archive_files;
  archive_files.reserve(arc_candidates.size());
  for (const auto &s : arc_candidates) archive_files.push_back(path_from_u8(s));

  auto extract_entry = [](auto &entry, const auto &path, int flags) -> bool {

    std::string entry_data;
    if (!entry.to_data(entry_data)) {
      fprintf(stderr, "Failed to read entry data.\n");
      return false;
    }

    std::string output_data;

    if (flags == 0) {
      output_data = entry_data;
    } else if (flags == 1) {
      mg::data::CompressedBG cbg(entry_data);
      if (!cbg.is_valid()) {
        fprintf(stderr, "Invalid CBG data in entry.\n");
        return false;
      }
      if (!cbg.img_write(output_data)) return false;
    } else if (flags == 2) {
      mg::data::MzpImage mzp(entry_data);
      if (!mzp.is_valid()) {
        fprintf(stderr, "Invalid MZP data in entry.\n");
        return false;
      }
      if (!mzp.img_write(output_data)) return false;
    } else if (flags == 3) {
      if (entry_data.compare(0, sizeof(mg::data::Lenzu::Lenzu_magic) - 1,
                             mg::data::Lenzu::Lenzu_magic) == 0) {
        if (!mg::data::Lenzu::decompress(entry_data, output_data, true)) {
          return false;
        }
      } else output_data = entry_data;
    }

    if (!mg::fs::write_file(path, output_data)) return false;

    return true;
  };

  if (paths.empty() || (paths.size() == 1 && isPotentialDirectory(paths[0]))) {

    fs::path out_dir;

    for (const auto &archive : archive_files) {

      if (!fs::is_regular_file(archive)) {
        fprintf(stderr, "%s does not exist.\n", path_to_u8(archive).c_str());
        continue;
      }

      auto hfa = open_hfa_archive(archive);
      if (!hfa) {
        fprintf(stderr, "Failed to open HFA archive: %s\n",
                        path_to_u8(archive).c_str());
        continue;
      }

      if (!paths.empty()) {
        out_dir = path_from_u8(paths[0]);
      } else {
        out_dir = archive.parent_path();
      }

      out_dir /= archive.stem();

      if (!out_dir.empty()) {
        std::error_code ec;
        fs::create_directories(out_dir, ec);
        if (ec) {
          fprintf(stderr, "Failed to create output directory: %s: %s\n",
                          path_to_u8(out_dir).c_str(), ec.message().c_str());
          continue;
        }
      }

      // Emit one resolved entry to disk. `overwrite` controls whether an
      // existing output file is replaced (explicit selections) or skipped
      // (bulk extraction).

      auto emit_entry = [&](mg::data::HfaEntry &entry, bool overwrite) -> void {
        const fs::path output_path = get_output_path(entry.key(), out_dir);

        if (!overwrite && fs::is_regular_file(output_path)) {
          fprintf(stderr, "File No. %zu: %s already exists, skipping.\n",
                          entry.index(), path_to_u8(output_path).c_str());
          return;
        }

        int flags = as_is ? 0 : (ends_with(entry.key(), ".cbg") ? 1 :
                                 ends_with(entry.key(), ".mzp") ? 2 :
                                 ends_with(entry.key(), ".ctd") ? 3 : 0);

        if (!extract_entry(entry, output_path, flags)) {
          fprintf(stderr, "Failed to extract file No. %zu: %s from %s\n",
                          entry.index(), entry.key().c_str(),
                          path_to_u8(archive).c_str());
          return;
        }

        printf("File No. %zu: %s extracted to %s\n", entry.index(),
                entry.key().c_str(), path_to_u8(output_path).c_str());
      };

      // Build the set of entry indices to emit. Explicit indexes (global
      // `indexes` is a set<long>) and names (with glob expansion against
      // the archive keys) are unioned and de-duplicated; if neither is
      // given, all entries are selected.
      const bool want_subset = !names.empty() || !indexes.empty();
      std::set<size_t> selected;

      if (want_subset) {
        for (const auto &name : names) {
          if (is_glob_pattern(name)) {
            bool found = false;
            const std::string regex_pattern = "^" + glob_to_regex(name) + "$";
            const std::regex name_regex(regex_pattern,
                                        std::regex_constants::icase);
            for (const auto &entry : *hfa) {
              if (std::regex_match(entry.key(), name_regex)) {
                selected.insert(entry.index());
                found = true;
              }
            }
            if (!found) {
              fprintf(stderr, "No files matching '%s' found in '%s'\n",
                              name.c_str(), path_to_u8(archive).c_str());
            }
          } else if (hfa->contains(name)) {
            selected.insert((*hfa)[name].index());
          } else {
            fprintf(stderr, "File %s not found in %s\n",
                            name.c_str(), path_to_u8(archive).c_str());
          }
        }

        // Union with explicit indexes.
        for (long i : indexes) {
          if (!hfa->contains(i)) {
            fprintf(stderr, "File %ld not contains in %s\n",
                            i, path_to_u8(archive).c_str());
            continue;
          }
          selected.insert((*hfa)[i].index());
        }

        // Explicit selection: overwrite existing files.
        for (size_t idx : selected) {
          emit_entry((*hfa)[idx], true);
        }
      } else {
        // Bulk extraction: skip files already on disk.
        for (const auto &entry : *hfa) {
          emit_entry(const_cast<mg::data::HfaEntry &>(entry), false);
        }
      }
    }
  } else if (!paths.empty()) {

    fs::path output_dir;

    // Single archive with list of files.
    if (archive_files.size() != 1) {
      fprintf(stderr, "Specify only one HFA archive when "
                      "specifying files to extract.\n");
      return -1;
    }

    fs::path archive = archive_files[0];

    if (!fs::is_regular_file(archive)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(archive).c_str());
      return -1;
    }

    auto hfa = open_hfa_archive(archive);
    if (!hfa) {
      fprintf(stderr, "Failed to open HFA archive: %s\n",
                      path_to_u8(archive).c_str());
      return -1;
    }

    for (const auto &file : paths) {
      const fs::path file_path = path_from_u8(file);
      output_dir = file_path.parent_path();
      std::string filename = path_to_u8(file_path.filename());
      std::string base_name = path_to_u8(file_path.stem());
      std::string fileExt = toLower(path_to_u8(file_path.extension()));
      std::string candidate_name;

      bool found = false;

      for (const auto &ext : KNOWN_EXTENSIONS) {

        candidate_name = base_name + ext;

        if (hfa->contains(candidate_name)) {
          found = true;
          mg::data::HfaEntry &entry = (*hfa)[candidate_name];
          std::string itExt = get_extension(entry.key());

          int flags = (fileExt != ".cbg" && itExt == ".cbg") ? 1 :
                      (fileExt != ".mzp" && itExt == ".mzp") ? 2 :
                      (fileExt != ".ctd" && itExt == ".ctd") ? 3 : 0;

          if (!output_dir.empty()) {
            std::error_code ec;
            fs::create_directories(output_dir, ec);
            if (ec) {
              fprintf(stderr, "Failed to create output directory: %s: %s\n",
                              path_to_u8(output_dir).c_str(),
                              ec.message().c_str());
              break;
            }
          }

          fs::path out = output_dir / path_from_u8(entry.key());
          out.replace_extension(fileExt);

          if (!extract_entry(entry, out, flags)) {
            fprintf(stderr, "Failed to extract file No. %zu: %s from %s\n",
                            entry.index(), entry.key().c_str(),
                            path_to_u8(archive).c_str());
            break;
          }

          printf("File No. %zu: %s extracted to %s\n", entry.index(),
                  entry.key().c_str(), path_to_u8(out).c_str());
          break;
        }
      }

      if (!found) {
        fprintf(stderr, "File %s not found in %s\n",
                        filename.c_str(), path_to_u8(archive).c_str());
        continue;
      }
    }
  }

  return 0;
}

static int hfa_inject(std::vector<std::string> &archives,
                      std::vector<std::string> &paths,
                      std::string &template_arc) {
  // Handle injecting files into HFA archives.
  if (archives.size() != 1) {
    fprintf(stderr, "Specify only one HFA archive or directory "
                    "for archives when inserting files.\n");
    return -1;
  }

  if (paths.empty()) {
    fprintf(stderr, "Files or directory with them not specified "
                    "for injecting into HFA archives.\n");
    return -1;
  }

  if (template_arc.empty()) {
    template_arc = archives[0];
  } else {
    if (fs::is_directory(path_from_u8(template_arc)) &&
        !isPotentialDirectory(archives[0])) {
      fprintf(stderr, "Specify a directory in --archives when "
                      "specifying the directory in --template.\n");
      return -1;
    }
  }

  if (!fs::exists(path_from_u8(template_arc))) {
    fprintf(stderr, "Template path %s does not exist.\n", template_arc.c_str());
    return -1;
  }

  // Expand paths if necessary.
  std::vector<std::string> input_candidates;
  if (!paths.empty()) {
    if (paths.size() == 1 && is_glob_pattern(paths[0])) {
      input_candidates = expand_glob_pattern(paths[0]);
    } else if (paths.size() == 1 &&
               !fs::is_directory(path_from_u8(template_arc)) &&
               fs::is_directory(path_from_u8(paths[0]))) {
      input_candidates = walk_directory(path_from_u8(paths[0]));
    } else {
      input_candidates = paths;
    }
  }

  if (input_candidates.empty()) {
    fprintf(stderr, "No files found for injecting into HFA archives.\n");
    return -1;
  }

  std::vector<fs::path> input_paths;
  input_paths.reserve(input_candidates.size());
  for (const auto &s : input_candidates) input_paths.push_back(path_from_u8(s));

  fs::path template_archive = path_from_u8(template_arc);

  auto inject_entry = [](auto &entry, const auto &file) -> bool {

    std::string file_data;
    if (!mg::fs::read_file(file, file_data)) return false;

    size_t ext_pos = entry.filename().rfind('.');
    if (ext_pos == std::string::npos) {
      fprintf(stderr, "No extension found in filename: %s\n",
                      entry.key().c_str());
      return false;
    }

    std::string extension = toLower(entry.filename().substr(ext_pos + 1));
    std::string filename = toLower(path_to_u8(file.filename()));

    if (filename.size() >= extension.size() &&
        filename.compare(filename.size() - extension.size(),
                         extension.size(), extension) == 0) {
      return entry.from_data(file_data);
    }

    std::string entry_data;
    if (!entry.to_data(entry_data)) {
      fprintf(stderr, "Failed to read entry data.\n");
      return false;
    }

    std::string input_data;

    if (extension == "cbg") {
      mg::data::CompressedBG cbg(entry_data);
      if (!cbg.is_valid()) {
        fprintf(stderr, "Invalid CBG data in entry.\n");
        return false;
      }
      if (!cbg.img_read(file_data)) {
        fprintf(stderr, "Failed to convert image to CBG.\n");
        return false;
      }
      if (!cbg.cbg_write(input_data)) {
        fprintf(stderr, "Failed to write CBG data.\n");
        return false;
      }
      return entry.from_data(input_data);
    } else if (extension == "mzp") {
      mg::data::MzpImage mzp(entry_data);
      if (!mzp.is_valid()) {
        fprintf(stderr, "Invalid MZP data in entry.\n");
        return false;
      }
      if (!mzp.img_read(file_data, 2)) {
        fprintf(stderr, "Failed to convert image to MZP.\n");
        return false;
      }
      if (!mzp.write_mzp(input_data)) {
        fprintf(stderr, "Failed to write MZP data.\n");
        return false;
      }
      return entry.from_data(input_data);
    } else if (extension == "ctd" || extension == "ccit" ||
               extension == "chs" || extension == "mp4" ||
               extension == "hw") {
      return entry.from_data(file_data);
    }

    fprintf(stderr, "Unsupported extension for inject: %s\n",
                    extension.c_str());
    return false;
  };

  fs::path archive_path, archive_dir;

  // Check if archives and paths are directories.
  if (!input_paths.empty() && fs::is_directory(template_archive) &&
      fs::is_directory(input_paths[0])) {
    // Group files by parent directory.
    auto subdir_files = group_files_by_subdir(input_paths[0]);

    for (const auto &[subdir, files] : subdir_files) {
      // Construct archive path: archives/subdir.hfa.
      fs::path arc = template_archive / path_from_u8(subdir + ".hfa");

      if (!fs::is_regular_file(arc)) {
        fprintf(stderr, "Archive %s does not exist.\n",
                        path_to_u8(arc).c_str());
        continue;
      }

      if (isPotentialDirectory(archives[0])) {
        archive_path = path_from_u8(archives[0]) /
                       path_from_u8(subdir + ".hfa");
        archive_dir = path_from_u8(archives[0]);
      }

      // Open archive.
      auto hfa = open_hfa_archive(arc);
      if (!hfa) {
        fprintf(stderr, "Failed to open HFA archive: %s\n",
                        path_to_u8(arc).c_str());
        continue;
      }

      bool success = true;

      std::unordered_map<std::string, std::string> names_map;

      for (const auto &entry : *hfa) {
        const std::string &full_name = entry.key();
        std::string base_name = get_base_name(full_name);
        names_map[base_name] = full_name;
      }

      for (const auto &file : files) {

        if (!fs::is_regular_file(file)) {
          fprintf(stderr, "%s does not exist.\n", path_to_u8(file).c_str());
          continue;
        }

        std::string filename = path_to_u8(file.filename());
        std::string base_name = path_to_u8(file.stem());
        auto it = names_map.find(base_name);
        if (it == names_map.end()) {
          fprintf(stderr, "File %s not found in %s\n", filename.c_str(),
                          path_to_u8(arc).c_str());
          continue;
        }

        const std::string &archive_filename = it->second;
        mg::data::HfaEntry &entry = (*hfa)[archive_filename];

        if (!inject_entry(entry, file)) {
          fprintf(stderr, "Failed to inject %s to pos. %zu into %s\n",
                          path_to_u8(file).c_str(), entry.index(),
                          path_to_u8(archive_path).c_str());
          success = false;
          break;
        }

        printf("Injected %s to pos. %zu into %s\n", path_to_u8(file).c_str(),
                entry.index(), path_to_u8(archive_path).c_str());
      }
      // Write archive if all injections succeeded.
      if (success) {
        printf("Write archive %s\n", path_to_u8(archive_path).c_str());
        if (!archive_dir.empty()) {
          std::error_code ec;
          fs::create_directories(archive_dir, ec);
          if (ec) {
            fprintf(stderr, "Failed to create directory for %s: %s\n",
                            path_to_u8(archive_path).c_str(),
                            ec.message().c_str());
            continue;
          }
        }

        std::string output_data;
        if (!hfa->hfa_write(output_data)) {
          fprintf(stderr, "Failed to generate archive data for %s\n",
                          path_to_u8(archive_path).c_str());
          continue;
        }

        if (!mg::fs::write_file(archive_path, output_data)) {
          continue;
        }

        printf("Wrote archive %s\n", path_to_u8(archive_path).c_str());
      } else {
        fprintf(stderr, "Injection failed for %s, skipping write.\n",
                        path_to_u8(archive_path).c_str());
        continue;
      }
    }
  } else if (!input_paths.empty()) {
    // Single archive mode with path to directory or individual files.
    if (!fs::is_regular_file(template_archive)) {
      fprintf(stderr, "Template archive %s does not exists.\n",
                      template_arc.c_str());
      return -1;
    }

    if (isPotentialDirectory(archives[0])) {
      archive_path = path_from_u8(archives[0]) / template_archive.filename();
    } else {
      archive_path = path_from_u8(archives[0]);
    }

    archive_dir = archive_path.parent_path();

    auto hfa = open_hfa_archive(template_archive);
    if (!hfa) {
      fprintf(stderr, "Failed to open HFA archive: %s\n", template_arc.c_str());
      return -1;
    }

    bool success = true;

    std::unordered_map<std::string, std::string> names_map;

    for (const auto &entry : *hfa) {
      const std::string &full_name = entry.key();
      std::string base_name = get_base_name(full_name);
      names_map[base_name] = full_name;
    }

    for (const auto &file : input_paths) {

      if (!fs::is_regular_file(file)) {
        fprintf(stderr, "%s does not exist.\n", path_to_u8(file).c_str());
        continue;
      }

      std::string filename = path_to_u8(file.filename());
      std::string base_name = path_to_u8(file.stem());
      auto it = names_map.find(base_name);
      if (it == names_map.end()) {
        fprintf(stderr, "File %s not found in %s\n",
                        filename.c_str(), template_arc.c_str());
        continue;
      }

      const std::string &archive_filename = it->second;
      mg::data::HfaEntry &entry = (*hfa)[archive_filename];

      if (!inject_entry(entry, file)) {
        fprintf(stderr, "Failed to inject %s to pos. %zu into %s\n",
                        path_to_u8(file).c_str(), entry.index(),
                        path_to_u8(archive_path).c_str());
        success = false;
        break;
      }

      printf("Injected %s to pos. %zu into %s\n", path_to_u8(file).c_str(),
              entry.index(), path_to_u8(archive_path).c_str());
    }

    if (success) {
      printf("Write archive %s\n", path_to_u8(archive_path).c_str());
      if (!archive_dir.empty()) {
        std::error_code ec;
        fs::create_directories(archive_dir, ec);
        if (ec) {
          fprintf(stderr, "Failed to create directory for %s: %s\n",
                          path_to_u8(archive_path).c_str(),
                          ec.message().c_str());
          return -1;
        }
      }

      std::string output_data;
      if (!hfa->hfa_write(output_data)) {
        fprintf(stderr, "Failed to generate archive data for %s\n",
                        path_to_u8(archive_path).c_str());
        return -1;
      }

      if (!mg::fs::write_file(archive_path, output_data)) {
        return -1;
      }

      printf("Wrote archive %s\n", path_to_u8(archive_path).c_str());

    } else {
      fprintf(stderr, "Injection failed for %s, skipping write.\n",
                      path_to_u8(archive_path).c_str());
      return -1;
    }
  }

  return 0;
}

static int hfa_add_files(std::vector<std::string> &archives,
                         std::vector<std::string> &paths,
                         std::string &template_arc) {
  // Handle adding files into HFA archives.
  if (archives.size() != 1) {
    fprintf(stderr, "Specify only one HFA archive or output directory "
                    "for archive when adding files.\n");
    return -1;
  }

  if (paths.empty()) {
    fprintf(stderr, "Files or directory with them not specified "
                    "for adding files into HFA archives.\n");
    return -1;
  }

  if (template_arc.empty()) template_arc = archives[0];

  if (isPotentialDirectory(template_arc)) {
    fprintf(stderr, "Specify the existing archive in --template "
                    "or path to new archive in --archives.\n");
    return -1;
  }

  // Expand paths if necessary.
  std::vector<std::string> input_candidates;
  if (!paths.empty()) {
    if (paths.size() == 1 && is_glob_pattern(paths[0])) {
      input_candidates = expand_glob_pattern(paths[0]);
    } else if (paths.size() == 1 &&
               !fs::is_directory(path_from_u8(template_arc)) &&
               fs::is_directory(path_from_u8(paths[0]))) {
      input_candidates = walk_directory(path_from_u8(paths[0]));
    } else {
      input_candidates = paths;
    }
  }

  if (input_candidates.empty()) {
    fprintf(stderr, "No files found for adding into HFA archive.\n");
    return -1;
  }

  // Check if indexes size matches input_paths size when indexes is not empty.
  if (!indexes.empty() && indexes.size() != input_candidates.size()) {
    fprintf(stderr, "Mismatch between paths (%zu) and indexes (%zu) sizes\n",
                    input_candidates.size(), indexes.size());
    return -1;
  }

  std::vector<fs::path> input_paths;
  input_paths.reserve(input_candidates.size());
  for (const auto &s : input_candidates) input_paths.push_back(path_from_u8(s));

  fs::path archive_path, archive_dir;

  if (isPotentialDirectory(archives[0])) {
    archive_path = path_from_u8(archives[0]) /
                   path_from_u8(template_arc).filename();
  } else {
    archive_path = path_from_u8(archives[0]);
  }

  archive_dir = archive_path.parent_path();

  std::unique_ptr<mg::data::HfaArchive> hfa;

  // Create or open archive.
  if (!fs::is_regular_file(path_from_u8(template_arc))) {
    printf("Create new archive %s\n", template_arc.c_str());
    hfa = std::make_unique<mg::data::HfaArchive>(template_arc);
    if (!hfa) {
      fprintf(stderr, "Failed to create HFA archive: %s\n",
                      template_arc.c_str());
      return -1;
    }
  } else {
    hfa = open_hfa_archive(path_from_u8(template_arc));
    if (!hfa) {
      fprintf(stderr, "Failed to open HFA archive: %s\n",
                      template_arc.c_str());
      return -1;
    }
  }

  auto index_it = indexes.begin();

  size_t added_count = 0;

  for (const auto &file : input_paths) {

    if (!fs::is_regular_file(file)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(file).c_str());
      if (!indexes.empty()) ++index_it;
      continue;
    }

    std::string filename = path_to_u8(file.filename());
    if (hfa->contains(filename)) {
      fprintf(stderr, "File %s already exist in %s\n",
                      filename.c_str(), template_arc.c_str());
      if (!indexes.empty()) ++index_it;
      continue;
    }

    std::string file_data;
    if (!mg::fs::read_file(file, file_data)) {
      if (!indexes.empty()) ++index_it;
      continue;
    }

    // Use index from set if available, otherwise use -1.
    ssize_t index = indexes.empty() ? -1 : *index_it;
    ssize_t added_index = hfa->add_entry(filename, file_data, index);
    if (added_index == -1) {
      fprintf(stderr, "Failed update %s error adding %s to pos. %zd\n",
                      path_to_u8(archive_path).c_str(),
                      path_to_u8(file).c_str(), added_index);
      return -1;
    }

    printf("Added %s to pos. %zd into %s\n", path_to_u8(file).c_str(),
            added_index, path_to_u8(archive_path).c_str());

    ++added_count;
    if (!indexes.empty()) ++index_it;
  }

  if (!added_count) {
    fprintf(stderr, "No files added, archive update canceled.\n");
    return -1;
  } else {
    printf("Added %zu entries from %zu files.\n",
            added_count, input_paths.size());
  }

  printf("Write archive %s\n", path_to_u8(archive_path).c_str());

  if (!archive_dir.empty()) {
    std::error_code ec;
    fs::create_directories(archive_dir, ec);
    if (ec) {
      fprintf(stderr, "Failed to create directory for %s: %s\n",
                      path_to_u8(archive_path).c_str(), ec.message().c_str());
      return -1;
    }
  }

  std::string output_data;
  if (!hfa->hfa_write(output_data)) {
    fprintf(stderr, "Failed to generate archive data for %s\n",
                    path_to_u8(archive_path).c_str());
    return -1;
  }

  if (!mg::fs::write_file(archive_path, output_data)) {
    return -1;
  }

  printf("Wrote archive %s\n", path_to_u8(archive_path).c_str());

  return 0;
}

static int lenzu_decompress(std::vector<std::string> &archives,
                            std::vector<std::string> &paths) {
  // Handle decompress lenzu files.

  if (archives.empty()) {
    fprintf(stderr, "Lenzu files are not specified for decompressing.\n");
    return -1;
  }

  // Expand archive if it's a glob pattern or directory.
  std::vector<std::string> arc_candidates;
  if (archives.size() == 1 && is_glob_pattern(archives[0])) {
    arc_candidates = expand_glob_pattern(archives[0]);
  } else {
    arc_candidates = archives;
  }

  if (arc_candidates.empty()) {
    fprintf(stderr, "No lenzu files found for decompression.\n");
    return -1;
  }

  fs::path output_dir;

  if (!paths.empty()) {
    if (paths.size() > 1) {
      fprintf(stderr, "Specify only one output file "
                      "or directory for them.\n");
      return -1;
    }
    if (!isPotentialDirectory(paths[0]) && arc_candidates.size() > 1){
      fprintf(stderr, "Specify only one lenzu file when "
                      "specifying output file.\n");
      return -1;
    }

    if (isPotentialDirectory(paths[0])) {
      output_dir = path_from_u8(paths[0]);
    } else {
      output_dir = path_from_u8(paths[0]).parent_path();
    }

    if (!output_dir.empty()) {
      std::error_code ec;
      fs::create_directories(output_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory %s: %s\n",
                        path_to_u8(output_dir).c_str(), ec.message().c_str());
        return -1;
      }
    }
  }

  std::vector<fs::path> archive_files;
  archive_files.reserve(arc_candidates.size());
  for (const auto &s : arc_candidates) archive_files.push_back(path_from_u8(s));

  fs::path output_path;

  for (const auto &archive : archive_files) {

    if (!fs::is_regular_file(archive)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(archive).c_str());
      continue;
    }

    if (!paths.empty()) {
      if (isPotentialDirectory(paths[0])) {
        output_path = output_dir / archive.filename();
        output_path.replace_extension(".txt");
      } else {
        output_path = path_from_u8(paths[0]);
      }
    } else {
      output_path = archive;
      output_path.replace_extension(".txt");
    }

    std::string src;
    if (!mg::fs::read_file(archive, src)) continue;

    std::string dest;
    if (!mg::data::Lenzu::decompress(src, dest, true)) {
      fprintf(stderr, "Failed to decompress %s\n", path_to_u8(archive).c_str());
      continue;
    }

    if (!mg::fs::write_file(output_path, dest)) continue;

    printf("Decompressed %s to %s\n", path_to_u8(archive).c_str(),
            path_to_u8(output_path).c_str());
  }

  return 0;
}

static int ccit_to_txt(std::vector<std::string> &archives,
                       std::vector<std::string> &paths) {
  // Handle conversion CCIT to TXT table.

  if (archives.empty()) {
    fprintf(stderr, "CCIT files not specified for "
                    "converting to a text table.\n");
    return -1;
  }

  // Expand archive if it's a glob pattern or directory.
  std::vector<std::string> arc_candidates;
  if (archives.size() == 1 && is_glob_pattern(archives[0])) {
    arc_candidates = expand_glob_pattern(archives[0]);
  } else {
    arc_candidates = archives;
  }

  if (arc_candidates.empty()) {
    fprintf(stderr, "No CCIT files found for converting to a text table.\n");
    return -1;
  }

  fs::path output_dir;

  if (!paths.empty()) {
    if (paths.size() > 1) {
      fprintf(stderr, "Specify only one output file "
                      "or directory for them.\n");
      return -1;
    }
    if (!isPotentialDirectory(paths[0]) && arc_candidates.size() > 1) {
      fprintf(stderr, "Specify only one CCIT file when "
                      "specifying output file.\n");
      return -1;
    }

    if (isPotentialDirectory(paths[0])) {
      output_dir = path_from_u8(paths[0]);
    } else {
      output_dir = path_from_u8(paths[0]).parent_path();
    }

    if (!output_dir.empty()) {
      std::error_code ec;
      fs::create_directories(output_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory %s: %s\n",
                        path_to_u8(output_dir).c_str(), ec.message().c_str());
        return -1;
      }
    }
  }

  std::vector<fs::path> archive_files;
  archive_files.reserve(arc_candidates.size());
  for (const auto &s : arc_candidates) archive_files.push_back(path_from_u8(s));

  fs::path output_path;

  for (const auto &archive : archive_files) {

    if (!fs::is_regular_file(archive)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(archive).c_str());
      continue;
    }

    if (!paths.empty()) {
      if (isPotentialDirectory(paths[0])) {
        output_path = output_dir / archive.filename();
        output_path.replace_extension(".txt");
      } else {
        output_path = path_from_u8(paths[0]);
      }
    } else {
      output_path = archive;
      output_path.replace_extension(".txt");
    }

    std::string src;
    if (!mg::fs::read_file(archive, src)) continue;

    std::string dest;
    if (!mg::data::ccit_to_txt(src, dest)) {
      fprintf(stderr, "Failed to convert %s to TXT.\n",
                      path_to_u8(archive).c_str());
      continue;
    }

    if (!mg::fs::write_file(output_path, dest)) continue;

    printf("Converted %s to %s\n", path_to_u8(archive).c_str(),
            path_to_u8(output_path).c_str());
  }

  return 0;
}

static int txt_to_ccit(std::vector<std::string> &paths,
                       std::vector<std::string> &archives) {
  // Handle conversion TXT table to CCIT.
  if (paths.empty()) {
    fprintf(stderr, "No TXT files specified for converting to CCIT.\n");
    return -1;
  }

  // Expand paths if necessary.
  std::vector<std::string> input_candidates;
  if (!paths.empty()) {
    if (paths.size() == 1 && is_glob_pattern(paths[0])) {
      input_candidates = expand_glob_pattern(paths[0]);
    } else {
      input_candidates = paths;
    }
  }

  if (input_candidates.empty()) {
    fprintf(stderr, "No files found for converting to CCIT.\n");
    return -1;
  }

  fs::path archives_dir;

  if (!archives.empty()) {
    if (archives.size() > 1) {
      fprintf(stderr, "Specify in --archives only one "
                      "CCIT file or directory for them.\n");
      return -1;
    }
    if (input_candidates.size() > 1 && !isPotentialDirectory(archives[0])) {
      fprintf(stderr, "Specify only one input file when "
                      "specifying a CCIT file.\n");
      return -1;
    }

    if (isPotentialDirectory(archives[0])) {
      archives_dir = path_from_u8(archives[0]);
    } else {
      archives_dir = path_from_u8(archives[0]).parent_path();
    }

    if (!archives_dir.empty()) {
      std::error_code ec;
      fs::create_directories(archives_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory %s: %s\n",
                        path_to_u8(archives_dir).c_str(), ec.message().c_str());
        return -1;
      }
    }
  }

  std::vector<fs::path> input_paths;
  input_paths.reserve(input_candidates.size());
  for (const auto &s : input_candidates) input_paths.push_back(path_from_u8(s));

  fs::path archive_path;

  for (const auto &path : input_paths) {

    if (!fs::is_regular_file(path)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(path).c_str());
      continue;
    }

    if (archives.empty()) {
      archive_path = path;
      archive_path.replace_extension(".ccit");
    } else if (isPotentialDirectory(archives[0])) {
      archive_path = archives_dir / path.filename();
      archive_path.replace_extension(".ccit");
    } else {
      archive_path = path_from_u8(archives[0]);
    }

    std::string src;
    if (!mg::fs::read_file(path, src)) continue;

    std::string dest;
    if (!mg::data::txt_to_ccit(src, dest)) {
      fprintf(stderr, "Failed to convert %s to CCIT.\n",
                      path_to_u8(path).c_str());
      continue;
    }

    if (!mg::fs::write_file(archive_path, dest)) continue;

    printf("Converted %s to %s\n", path_to_u8(path).c_str(),
            path_to_u8(archive_path).c_str());
  }

  return 0;
}

static int cbg_to_png(std::vector<std::string> &archives,
                      std::vector<std::string> &paths) {
  // Handle conversion CGB to PNG.
  if (archives.empty()) {
    fprintf(stderr, "CBG files not specified for converting to PNG.\n");
    return -1;
  }

  // Expand archive if it's a glob pattern or directory.
  std::vector<std::string> arc_candidates;
  if (archives.size() == 1 && is_glob_pattern(archives[0])) {
    arc_candidates = expand_glob_pattern(archives[0]);
  } else if (archives.size() == 1 &&
             fs::is_directory(path_from_u8(archives[0]))) {
    // Apply *.cgb pattern for directory.
    arc_candidates = expand_glob_pattern(archives[0] + "/*.cbg");
  } else {
    arc_candidates = archives;
  }

  if (arc_candidates.empty()) {
    fprintf(stderr, "No CBG files found for converting to PNG.\n");
    return -1;
  }

  fs::path output_dir;

  if (!paths.empty()) {
    if (paths.size() > 1) {
      fprintf(stderr, "Specify only one output file "
                      "or directory for them.\n");
      return -1;
    }
    if (!isPotentialDirectory(paths[0]) && arc_candidates.size() > 1) {
      fprintf(stderr, "Specify only one .cbg file when "
                      "specifying output file.\n");
      return -1;
    }
    if (fs::is_directory(path_from_u8(archives[0])) &&
        !isPotentialDirectory(paths[0])) {
      fprintf(stderr, "Specify a directory for output .png files when "
                      "specifying the directory with .cbg files.\n");
      return -1;
    }

    if (isPotentialDirectory(paths[0])) {
      output_dir = path_from_u8(paths[0]);
    } else {
      output_dir = path_from_u8(paths[0]).parent_path();
    }

    if (!output_dir.empty()) {
      std::error_code ec;
      fs::create_directories(output_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory %s: %s\n",
                        path_to_u8(output_dir).c_str(), ec.message().c_str());
        return -1;
      }
    }
  }

  std::vector<fs::path> archive_files;
  archive_files.reserve(arc_candidates.size());
  for (const auto &s : arc_candidates) archive_files.push_back(path_from_u8(s));

  fs::path output_path;

  for (const auto &archive : archive_files) {

    if (!fs::is_regular_file(archive)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(archive).c_str());
      continue;
    }

    if (!paths.empty()) {
      if (isPotentialDirectory(paths[0])) {
        output_path = output_dir / archive.filename();
        output_path.replace_extension(".png");
      } else {
        output_path = path_from_u8(paths[0]);
      }
    } else {
      output_path = archive;
      output_path.replace_extension(".png");
    }

    std::string cbg_data;
    if (!mg::fs::read_file(archive, cbg_data)) continue;

    mg::data::CompressedBG cbg(cbg_data);
    if (!cbg.is_valid()) {
      fprintf(stderr, "Invalid CBG data in %s\n", path_to_u8(archive).c_str());
      continue;
    }

    std::string output;
    if (!cbg.img_write(output)) {
      fprintf(stderr, "Failed to convert %s to PNG.\n",
                      path_to_u8(archive).c_str());
      continue;
    }

    if (!mg::fs::write_file(output_path, output)) continue;

    printf("Converted CBG %s to %s\n", path_to_u8(archive).c_str(),
            path_to_u8(output_path).c_str());
  }

  return 0;
}

static int png_to_cbg(std::vector<std::string> &paths,
                      std::vector<std::string> &archives,
                      std::string &template_arc) {
  // Handle conversion PNG to CBG.
  if (paths.empty()) {
    fprintf(stderr, "PNG files not specified for converting to CBG.\n");
    return -1;
  }

  // Expand paths if necessary.
  std::vector<std::string> input_candidates;
  if (!paths.empty()) {
    if (paths.size() == 1 && is_glob_pattern(paths[0])) {
      input_candidates = expand_glob_pattern(paths[0]);
    } else if (paths.size() == 1 && fs::is_directory(path_from_u8(paths[0]))) {
      // Apply *.png pattern for directory.
      input_candidates = expand_glob_pattern(paths[0] + "/*.png");
    } else {
      input_candidates = paths;
    }
  }

  if (input_candidates.empty()) {
    fprintf(stderr, "No PNG files found for converting to CBG.\n");
    return -1;
  }

  if (!template_arc.empty()) {
    if (fs::is_directory(path_from_u8(template_arc)) &&
        !isPotentialDirectory(archives[0])) {
      fprintf(stderr, "Specify a directory in --archives when "
                      "specifying the directory in --template.\n");
      return -1;
    }
  }

  fs::path archives_dir;

  if (!archives.empty()) {
    if (archives.size() > 1) {
      fprintf(stderr, "Specify in --archives only one "
                      ".cbg file or directory for them.\n");
      return -1;
    }
    if (input_candidates.size() > 1 && !isPotentialDirectory(archives[0])) {
      fprintf(stderr, "Specify only one .png when "
                      "specifying the .cbg file.\n");
      return -1;
    }
    if (fs::is_directory(path_from_u8(paths[0])) &&
        !isPotentialDirectory(archives[0])) {
      fprintf(stderr, "Specify a directory for .cbg files when "
                      "specifying the directory with .png files.\n");
      return -1;
    }

    if (isPotentialDirectory(archives[0])) {
      archives_dir = path_from_u8(archives[0]);
    } else {
      archives_dir = path_from_u8(archives[0]).parent_path();
    }

    if (!archives_dir.empty()) {
      std::error_code ec;
      fs::create_directories(archives_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory %s: %s\n",
                        path_to_u8(archives_dir).c_str(), ec.message().c_str());
        return -1;
      }
    }
  }

  std::vector<fs::path> input_paths;
  input_paths.reserve(input_candidates.size());
  for (const auto &s : input_candidates) input_paths.push_back(path_from_u8(s));

  fs::path archive_path, archive;

  for (const auto &path : input_paths) {

    if (!fs::is_regular_file(path)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(path).c_str());
      continue;
    }

    if (template_arc.empty()) {
      archive = path;
      archive.replace_extension(".cbg");
    } else if (fs::is_directory(path_from_u8(template_arc))) {
      archive = path_from_u8(template_arc) / path.filename();
      archive.replace_extension(".cbg");
    } else {
      archive = path_from_u8(template_arc);
    }

    if (!fs::is_regular_file(archive)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(archive).c_str());
      continue;
    }

    if (archives.empty()) {
      archive_path = archive;
    } else if (isPotentialDirectory(archives[0])) {
      archive_path = archives_dir / path.filename();
      archive_path.replace_extension(".cbg");
    } else {
      archive_path = path_from_u8(archives[0]);
    }

    std::string cbg_data;
    if (!mg::fs::read_file(archive, cbg_data)) continue;

    mg::data::CompressedBG cbg(cbg_data);
    if (!cbg.is_valid()) {
      fprintf(stderr, "Invalid CBG data in %s\n", path_to_u8(archive).c_str());
      continue;
    }

    std::string png_data;
    if (!mg::fs::read_file(path, png_data)) continue;

    if (!cbg.img_read(png_data)) {
      fprintf(stderr, "Failed to convert %s to CBG.\n",
                      path_to_u8(path).c_str());
      continue;
    }

    std::string output;
    if (!cbg.cbg_write(output)) {
      fprintf(stderr, "Failed to write CBG data for %s\n",
                      path_to_u8(archive_path).c_str());
      continue;
    }

    if (!mg::fs::write_file(archive_path, output)) continue;

    printf("Converted %s to %s\n", path_to_u8(path).c_str(),
            path_to_u8(archive_path).c_str());
  }

  return 0;
}

static int mzp_to_png(std::vector<std::string> &archives,
                      std::vector<std::string> &paths) {
  // Handle conversion MZP to PNG.

  if (archives.empty()) {
    fprintf(stderr, "MZP archives not specified for converting to PNG.\n");
    return -1;
  }

  // Expand archive if it's a glob pattern or directory.
  std::vector<std::string> arc_candidates;
  if (archives.size() == 1 && is_glob_pattern(archives[0])) {
    arc_candidates = expand_glob_pattern(archives[0]);
  } else if (archives.size() == 1 &&
             fs::is_directory(path_from_u8(archives[0]))) {
    // Apply *.mzp pattern for directories.
    arc_candidates = expand_glob_pattern(archives[0] + "/*.mzp");
  } else {
    arc_candidates = archives;
  }

  if (arc_candidates.empty()) {
    fprintf(stderr, "No MZP files found for converting to PNG.\n");
    return -1;
  }

  fs::path output_dir;

  if (!paths.empty()) {
    if (paths.size() > 1) {
      fprintf(stderr, "Specify only one output file "
                      "or directory for them.\n");
      return -1;
    }
    if (!isPotentialDirectory(paths[0]) && arc_candidates.size() > 1) {
      fprintf(stderr, "Specify only one .mzp file when "
                      "specifying output file.\n");
      return -1;
    }
    if (fs::is_directory(path_from_u8(archives[0])) &&
        !isPotentialDirectory(paths[0])) {
      fprintf(stderr, "Specify a directory for output .png files when "
                      "specifying the directory with .mzp files.\n");
      return -1;
    }

    if (isPotentialDirectory(paths[0])) {
      output_dir = path_from_u8(paths[0]);
    } else {
      output_dir = path_from_u8(paths[0]).parent_path();
    }

    if (!output_dir.empty()) {
      std::error_code ec;
      fs::create_directories(output_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory %s: %s\n",
                        path_to_u8(output_dir).c_str(), ec.message().c_str());
        return -1;
      }
    }
  }

  std::vector<fs::path> archive_files;
  archive_files.reserve(arc_candidates.size());
  for (const auto &s : arc_candidates) archive_files.push_back(path_from_u8(s));

  fs::path output_path;

  for (const auto &archive : archive_files) {

    if (!fs::is_regular_file(archive)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(archive).c_str());
      continue;
    }

    if (!paths.empty()) {
      if (isPotentialDirectory(paths[0])) {
        output_path = output_dir / archive.filename();
        output_path.replace_extension(".png");
      } else {
        output_path = path_from_u8(paths[0]);
      }
    } else {
      output_path = archive;
      output_path.replace_extension(".png");
    }

    std::string mzp_data;
    if (!mg::fs::read_file(archive, mzp_data)) continue;

    mg::data::MzpImage mzp(mzp_data);
    if (!mzp.is_valid()) {
      fprintf(stderr, "Invalid MZP data in %s\n", path_to_u8(archive).c_str());
      continue;
    }

    std::string output;
    if (!mzp.img_write(output)) {
      fprintf(stderr, "Failed to convert %s to PNG.\n",
                      path_to_u8(archive).c_str());
      continue;
    }

    if (!mg::fs::write_file(output_path, output)) continue;

    printf("Converted MZP %s to %s\n", path_to_u8(archive).c_str(),
            path_to_u8(output_path).c_str());
  }

  return 0;
}

static int png_to_mzp(std::vector<std::string> &paths,
                      std::vector<std::string> &archives,
                      std::string &template_arc) {
  // Handle conversion PNG to MZP.
  if (paths.empty()) {
    fprintf(stderr, "PNG files not specified for converting to MZP.\n");
    return -1;
  }

  // Expand paths if necessary.
  std::vector<std::string> input_candidates;
  if (!paths.empty()) {
    if (paths.size() == 1 && is_glob_pattern(paths[0])) {
      input_candidates = expand_glob_pattern(paths[0]);
    } else if (paths.size() == 1 && fs::is_directory(path_from_u8(paths[0]))) {
      // Apply *.png pattern for directory.
      input_candidates = expand_glob_pattern(paths[0] + "/*.png");
    } else {
      input_candidates = paths;
    }
  }

  if (input_candidates.empty()) {
    fprintf(stderr, "No PNG files found for converting to MZP.\n");
    return -1;
  }

  if (!template_arc.empty()) {
    if (fs::is_directory(path_from_u8(template_arc)) &&
        !isPotentialDirectory(archives[0])) {
      fprintf(stderr, "Specify a directory in --archives when "
                      "specifying the directory in --template.\n");
      return -1;
    }
  }

  fs::path archives_dir;

  if (!archives.empty()) {
    if (archives.size() > 1) {
      fprintf(stderr, "Specify in --archives only one "
                      ".mzp file or directory for them.\n");
      return -1;
    }
    if (input_candidates.size() > 1 && !isPotentialDirectory(archives[0])) {
      fprintf(stderr, "Specify only one .png file when "
                      "specifying an .mzp file.\n");
      return -1;
    }
    if (fs::is_directory(path_from_u8(paths[0])) &&
        !isPotentialDirectory(archives[0])) {
      fprintf(stderr, "Specify a directory for .mzp files when "
                      "specifying the directory with .png files.\n");
      return -1;
    }

    if (isPotentialDirectory(archives[0])) {
      archives_dir = path_from_u8(archives[0]);
    } else {
      archives_dir = path_from_u8(archives[0]).parent_path();
    }

    if (!archives_dir.empty()) {
      std::error_code ec;
      fs::create_directories(archives_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory %s: %s\n",
                        path_to_u8(archives_dir).c_str(), ec.message().c_str());
        return -1;
      }
    }
  }

  std::vector<fs::path> input_paths;
  input_paths.reserve(input_candidates.size());
  for (const auto &s : input_candidates) input_paths.push_back(path_from_u8(s));

  fs::path archive_path, archive;

  for (const auto &path : input_paths) {

    if (!fs::is_regular_file(path)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(path).c_str());
      continue;
    }

    if (template_arc.empty()) {
      archive = path;
      archive.replace_extension(".mzp");
    } else if (fs::is_directory(path_from_u8(template_arc))) {
      archive = path_from_u8(template_arc) / path.filename();
      archive.replace_extension(".mzp");
    } else {
      archive = path_from_u8(template_arc);
    }

    if (!fs::is_regular_file(archive)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(archive).c_str());
      continue;
    }

    if (archives.empty()) {
      archive_path = archive;
    } else if (isPotentialDirectory(archives[0])) {
      archive_path = archives_dir / path.filename();
      archive_path.replace_extension(".mzp");
    } else {
      archive_path = path_from_u8(archives[0]);
    }

    std::string mzp_data;
    if (!mg::fs::read_file(archive, mzp_data)) continue;

    mg::data::MzpImage mzp(mzp_data);
    if (!mzp.is_valid()) {
      fprintf(stderr, "Invalid MZP data in %s\n", path_to_u8(archive).c_str());
      continue;
    }

    std::string png_data;
    if (!mg::fs::read_file(path, png_data)) continue;

    if (!mzp.img_read(png_data, 2)) {
      fprintf(stderr, "Failed to convert %s to MZP.\n",
                      path_to_u8(path).c_str());
      continue;
    }

    std::string output;
    if (!mzp.write_mzp(output)) {
      fprintf(stderr, "Failed to write MZP data for %s\n",
                      path_to_u8(archive_path).c_str());
      continue;
    }
    if (!mg::fs::write_file(archive_path, output)) continue;

    printf("Converted %s to %s\n", path_to_u8(path).c_str(),
            path_to_u8(archive_path).c_str());
  }

  return 0;
}

static int mzp_info(std::vector<std::string> &archives) {
  // Handle information for MZP archive.
  if (archives.size() != 1) {
    fprintf(stderr, "Specify only one MZP archive to "
                    "get information about it.\n");
    return -1;
  }

  if (!fs::is_regular_file(path_from_u8(archives[0]))) {
    fprintf(stderr, "%s does not exist.\n", archives[0].c_str());
    return -1;
  }

  std::string data;
  if (!mg::fs::read_file(path_from_u8(archives[0]), data)) return -1;

  mg::data::Mzp mzp;
  if (!mzp_read(data, mzp)) {
    fprintf(stderr, "Invalid MZP archive %s\n", archives[0].c_str());
    return -1;
  }

  fprintf(stderr, "MZP archive of %zu elements:\n", mzp.entry_headers.size());

  for (size_t i = 0; i < mzp.entry_headers.size(); ++i) {
    fprintf(stderr, "MzpArchiveEntry %zu:\n", i);
    mzp.entry_headers[i].print();
  }

  for (unsigned i = 0; i < mzp.entry_headers.size(); i++) {
    for (unsigned j = i + 1; j < mzp.entry_headers.size(); j++) {
      // Do these ranges overlap.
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

static int mzp_extract(std::vector<std::string> & archives,
                       std::vector<std::string> & paths) {
  // Handle extracting files from MZP archives.
  if (archives.empty()) {
    fprintf(stderr, "MZP archives not specified for extracting entries.\n");
    return -1;
  }

  if (!paths.empty() && !isPotentialDirectory(paths[0])) {
    fprintf(stderr, "Specify in --paths directory for extract MZP archives.\n");
    return -1;
  }

  // Expand archive if it's a glob pattern or directory.
  std::vector<std::string> arc_candidates;
  if (archives.size() == 1 && is_glob_pattern(archives[0])) {
    arc_candidates = expand_glob_pattern(archives[0]);
  } else if (archives.size() == 1 &&
             fs::is_directory(path_from_u8(archives[0]))) {
    // Apply *.mzp pattern for directory.
    arc_candidates = expand_glob_pattern(archives[0] + "/*.mzp");
  } else {
    arc_candidates = archives;
  }

  if (arc_candidates.empty()) {
    fprintf(stderr, "No MZP archives found to extract entries.\n");
    return -1;
  }

  if (!indexes.empty() && arc_candidates.size() > 1) {
    fprintf(stderr, "Specify only one MZP archive when specifying "
                    "the indexes of files to extract.\n");
    return -1;
  }

  std::vector<fs::path> archive_files;
  archive_files.reserve(arc_candidates.size());
  for (const auto &s : arc_candidates) archive_files.push_back(path_from_u8(s));

  fs::path output_dir, output_path;

  for (const auto &archive : archive_files) {

    if (!fs::is_regular_file(archive)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(archive).c_str());
      continue;
    }

    output_dir = (paths.empty() ? archive.parent_path() :
                  path_from_u8(paths[0])) / archive.stem();

    if (!output_dir.empty()) {
      std::error_code ec;
      fs::create_directories(output_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory %s: %s\n",
                        path_to_u8(output_dir).c_str(), ec.message().c_str());
        continue;
      }
    }

    std::string data;
    if (!mg::fs::read_file(archive, data)) continue;

    mg::data::Mzp mzp;
    if (!mzp_read(data, mzp)) {
      fprintf(stderr, "Invalid MZP archive %s\n", path_to_u8(archive).c_str());
      continue;
    }

    auto extract_entry = [&](size_t index) -> void {
      output_path = output_dir / path_from_u8(
                      mg::string::format("%s_%04zu.bin",
                          path_to_u8(archive.filename()).c_str(), index));

      if (!mg::fs::write_file(output_path, mzp.entry_data[index])) {
        fprintf(stderr, "Failed to extract file with index %zu\n", index);
        return;
      }

      printf("Extracted %zu bytes to %s\n", mzp.entry_data[index].size(),
                path_to_u8(output_path).c_str());
    };

    if (!indexes.empty()) {
      for (auto index : indexes) {
        if (index >= 0) {
          size_t i = static_cast<size_t>(index);
          if (i < mzp.entry_headers.size()) extract_entry(i);
        }
      }
    } else {
      for (size_t i = 0; i < mzp.entry_headers.size(); ++i) extract_entry(i);
    }
  }

  return 0;
}

static int mzp_pack(std::vector<std::string> &paths,
                    std::vector<std::string> &archives) {
  // Handle creating MZP archive.
  if (archives.size() != 1) {
    fprintf(stderr, "Specify only one MZP archive for injecting files.\n");
    return -1;
  }

  // Expand paths if necessary.
  fs::path input_dir;
  std::vector<std::string> input_candidates;
  if (!paths.empty()) {
    if (paths.size() == 1 && is_glob_pattern(paths[0])) {
      input_candidates = expand_glob_pattern(paths[0]);
    } else if (paths.size() == 1 && fs::is_directory(path_from_u8(paths[0]))) {
      input_dir = path_from_u8(paths[0]);
    } else {
      input_candidates = paths;
    }
  } else {
    input_dir = path_from_u8(archives[0]);
    input_dir.replace_extension();
  }

  if (!input_dir.empty()) {
    // Apply *.bin pattern for directory.
    input_candidates = expand_glob_pattern(path_to_u8(input_dir) + "/*.bin");
  }

  if (input_candidates.empty()) {
    fprintf(stderr, "No files found for injecting into MZP archive.\n");
    return -1;
  }

  std::vector<fs::path> input_files;
  input_files.reserve(input_candidates.size());
  for (const auto &s : input_candidates) input_files.push_back(path_from_u8(s));

  fs::path output_dir = path_from_u8(archives[0]).parent_path();

  // Construct new MZP.
  mg::data::Mzp mzp;

  int count = 0;
  // Read each input file as a new MZP record.
  for (const auto &input_file : input_files) {

    if (!fs::is_regular_file(input_file)) {
      fprintf(stderr, "File: %s does not exists.\n",
                      path_to_u8(input_file).c_str());
      continue;
    }

    std::string entry_data;
    if (!mg::fs::read_file(input_file, entry_data)) continue;

    count++;

    printf("Adding file No. %d: %s\n", count, path_to_u8(input_file).c_str());
    mzp.entry_headers.emplace_back();
    mzp.entry_data.emplace_back(entry_data);
  }

  // Write out the archive.
  std::string mzp_out;
  mzp_write(mzp, mzp_out);

  if (!output_dir.empty()) {
    std::error_code ec;
    fs::create_directories(output_dir, ec);
    if (ec) {
      fprintf(stderr, "Failed to create output directory %s: %s\n",
                      path_to_u8(output_dir).c_str(), ec.message().c_str());
      return -1;
    }
  }

  if (!mg::fs::write_file(path_from_u8(archives[0]), mzp_out)) return -1;

  printf("Wrote %zu bytes from %d files to %s\n", mzp_out.size(),
          count, archives[0].c_str());

  return 0;
}

static int mzp_localize(std::vector<std::string> &paths,
                        std::vector<std::string> &archives) {
  // Handle creating script_text.mrg.
  if (archives.size() > 1) {
    fprintf(stderr, "Specify only one [script_text.mrg].\n");
    return -1;
  }

  // Expand paths if necessary.
  fs::path input_dir;
  std::vector<std::string> input_candidates;
  if (!paths.empty()) {
    if (paths.size() == 1 && is_glob_pattern(paths[0])) {
      input_candidates = expand_glob_pattern(paths[0]);
    } else if (paths.size() == 1 && fs::is_directory(path_from_u8(paths[0]))) {
      input_dir = path_from_u8(paths[0]);
    } else {
      input_candidates = paths;
    }
  } else {
    input_dir = fs::current_path() / "script_text";
    if (!fs::is_directory(input_dir)) {
      fprintf(stderr, "Input directory %s does not exist.\n",
                      path_to_u8(input_dir).c_str());
      return -1;
    }
  }

  if (!input_dir.empty()) {
    // Apply *.txt pattern for directory.

    input_candidates = expand_glob_pattern(path_to_u8(input_dir) + "/*.txt");
  }

  if (input_candidates.empty()) {
    fprintf(stderr, "No files found for creating script_text.mrg.\n");
    return -1;
  }

  std::vector<fs::path> input_files;
  input_files.reserve(input_candidates.size());
  for (const auto &s : input_candidates) input_files.push_back(path_from_u8(s));

  fs::path archive_path;
  if (archives.empty()) {
      archive_path = fs::current_path() / "script_text.mrg";
  } else if (isPotentialDirectory(archives[0])) {
    archive_path = path_from_u8(archives[0]) / "script_text.mrg";
  } else {
    archive_path = path_from_u8(archives[0]);
  }

  fs::path output_dir = archive_path.parent_path();

  // Initialize Mzp archive
  mg::data::Mzp mzp;

  // Process all .txt files in input folder
  for (const auto &input_file : input_files) {

    if (!fs::is_regular_file(input_file)) {
      fprintf(stderr, "File: %s does not exists.\n",
                      path_to_u8(input_file).c_str());
      continue;
    }

    printf("Processing: %s\n", path_to_u8(input_file).c_str());

    // Read file content
    std::string content;
    if (!mg::fs::read_file(input_file, content)) {
      fprintf(stderr, "Skipping empty or invalid file: %s\n",
                      path_to_u8(input_file).c_str());
      continue;
    }

    // Process text file to get offset and string tables
    auto [offset_table, string_table] = mg::data::make_table(content);
    if (offset_table.empty() || string_table.empty()) {
      fprintf(stderr, "Skipping empty or invalid file: %s\n",
                      path_to_u8(input_file).c_str());
      continue;
    }

    // Add tables to Mzp archive
    mzp.add_entry(offset_table);
    mzp.add_entry(string_table);
  }

  // Write Mzp archive to string
  std::string mzp_data;
  mzp_write(mzp, mzp_data);

  if (!output_dir.empty()) {
    std::error_code ec;
    fs::create_directories(output_dir, ec);
    if (ec) {
      fprintf(stderr, "Failed to create output directory %s: %s\n",
                      path_to_u8(output_dir).c_str(), ec.message().c_str());
      return -1;
    }
  }

  // Save to file
  if (!mg::fs::write_file(archive_path, mzp_data)) return -1;

  printf("Created %s\n", path_to_u8(archive_path).c_str());
  return 0;
}

static int mzx_decompress(std::vector<std::string> &archives,
                          std::vector<std::string> &paths) {
  // Handle decompression MZX files.

  if (archives.empty()) {
    fprintf(stderr, "MZX files not specified for decompress.\n");
    return -1;
  }

  // Expand archive if it's a glob pattern or directory.
  std::vector<std::string> arc_candidates;
  if (archives.size() == 1 && is_glob_pattern(archives[0])) {
    arc_candidates = expand_glob_pattern(archives[0]);
  } else {
    arc_candidates = archives;
  }

  if (arc_candidates.empty()) {
    fprintf(stderr, "No MZX files found for decompression.\n");
    return -1;
  }

  fs::path output_dir;

  if (!paths.empty()) {
    if (paths.size() > 1) {
      fprintf(stderr, "Specify only one output file "
                      "or directory for them.\n");
      return -1;
    }
    if (!isPotentialDirectory(paths[0]) && arc_candidates.size() > 1) {
      fprintf(stderr, "Specify only one MZX file when "
                      "specifying output file.\n");
      return -1;
    }

    if (isPotentialDirectory(paths[0])) {
      output_dir = path_from_u8(paths[0]);
    } else {
      output_dir = path_from_u8(paths[0]).parent_path();
    }

    if (!output_dir.empty()) {
      std::error_code ec;
      fs::create_directories(output_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory %s: %s\n",
                        path_to_u8(output_dir).c_str(), ec.message().c_str());
        return -1;
      }
    }
  }

  std::vector<fs::path> archive_files;
  archive_files.reserve(arc_candidates.size());
  for (const auto &s : arc_candidates) archive_files.push_back(path_from_u8(s));

  fs::path output_path;

  for (const auto &archive : archive_files) {

    if (!fs::is_regular_file(archive)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(archive).c_str());
      continue;
    }

    if (!paths.empty()) {
      if (isPotentialDirectory(paths[0])) {
        output_path = output_dir / archive.filename();
        output_path.replace_extension(".raw");
      } else {
        output_path = path_from_u8(paths[0]);
      }
    } else {
      output_path = archive;
      output_path.replace_extension(".raw");
    }

    std::string src;
    if (!mg::fs::read_file(archive, src)) continue;

    std::string dest;
    if (!mg::data::mzx_decompress(src, dest, mzx_invert)) {
      fprintf(stderr, "Failed to decompress %s\n", path_to_u8(archive).c_str());
      continue;
    }

    if (!mg::fs::write_file(output_path, dest)) continue;

    printf("Decompressed %s to %s\n", path_to_u8(archive).c_str(),
            path_to_u8(output_path).c_str());
  }

  return 0;
}

static int mzx_compress(std::vector<std::string> &paths,
                        std::vector<std::string> &archives) {
  // Handle MZX compression.
  if (paths.empty()) {
    fprintf(stderr, "No files specified for compressing to MZX.\n");
    return -1;
  }

  // Expand paths if necessary.
  std::vector<std::string> input_candidates;
  if (!paths.empty()) {
    if (paths.size() == 1 && is_glob_pattern(paths[0])) {
      input_candidates = expand_glob_pattern(paths[0]);
    } else {
      input_candidates = paths;
    }
  }

  if (input_candidates.empty()) {
    fprintf(stderr, "No files found to compress to MZX.\n");
    return -1;
  }

  fs::path archives_dir;

  if (!archives.empty()) {
    if (archives.size() > 1) {
      fprintf(stderr, "Specify in --archives only one "
                      "MZX file or directory for them.\n");
      return -1;
    }
    if (input_candidates.size() > 1 && !isPotentialDirectory(archives[0])) {
      fprintf(stderr, "Specify only one input file when "
                      "specifying a MZX file.\n");
      return -1;
    }

    if (isPotentialDirectory(archives[0])) {
      archives_dir = path_from_u8(archives[0]);
    } else {
      archives_dir = path_from_u8(archives[0]).parent_path();
    }

    if (!archives_dir.empty()) {
      std::error_code ec;
      fs::create_directories(archives_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory %s: %s\n",
                        path_to_u8(archives_dir).c_str(), ec.message().c_str());
        return -1;
      }
    }
  }

  std::vector<fs::path> input_paths;
  input_paths.reserve(input_candidates.size());
  for (const auto &s : input_candidates) input_paths.push_back(path_from_u8(s));

  fs::path archive_path;

  for (const auto &path : input_paths) {

    if (!fs::is_regular_file(path)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(path).c_str());
      continue;
    }

    if (archives.empty()) {
      archive_path = path;
      archive_path.replace_extension(".bin");
    } else if (isPotentialDirectory(archives[0])) {
      archive_path = archives_dir / path.filename();
      archive_path.replace_extension(".bin");
    } else {
      archive_path = path_from_u8(archives[0]);
    }

    std::string src;
    if (!mg::fs::read_file(path, src)) continue;

    std::string dest;
    if (!mg::data::mzx_compress(src, dest, 2, mzx_invert)) {
      fprintf(stderr, "Failed to compress %s\n", path_to_u8(path).c_str());
      continue;
    }

    if (!mg::fs::write_file(archive_path, dest)) continue;

    printf("Compressed %s to %s\n", path_to_u8(path).c_str(),
            path_to_u8(archive_path).c_str());
  }

  return 0;
}

static int mrg_info(std::vector<std::string> &archives) {
  // Handle information for MRG archive.
  if (archives.size() != 1) {
    fprintf(stderr, "Specify only one HED+MRG[+NAM] archive "
                    "to get information about it.\n");
    return -1;
  }

  fs::path input_basepath = path_from_u8(archives[0]);
  input_basepath.replace_extension();

  // Test for input files
  fs::path hed_path = input_basepath;
  fs::path mrg_path = input_basepath;
  hed_path.replace_extension(".hed");
  mrg_path.replace_extension(".mrg");

  if (!fs::is_regular_file(hed_path) || !fs::is_regular_file(mrg_path)) {
    fprintf(stderr, "Archive %s does not exist.\n",
            path_to_u8(input_basepath).c_str());
    return -1;
  }

  // Read raw data for hed files.
  std::string hed_raw;
  if (!mg::fs::read_file(hed_path, hed_raw)) return -1;

  // Try and map the mrg data.
  std::vector<mg::data::Mrg::PackedEntryHeader> entries;
  if (!mrg_read_headers(hed_raw, entries)) return -1;

  // Try and read the NAM table as well. If we can't that's OK.
  fs::path nam_path = input_basepath;
  nam_path.replace_extension(".nam");
  std::string nam_raw;
  mg::data::Nam nam;
  const bool has_nam = mg::fs::read_file(nam_path, nam_raw) &&
                       nam_read(nam_raw, nam);

  // If we have a NAM and MRG, assert that
  // the filename count matches the entry count.
  if (has_nam && entries.size() != nam.names.size()) {
    fprintf(stderr, "MRG entry count (%zu) does not match "
                    "NAM entry count (%zu).\n",
                    entries.size(), nam.names.size());
    return -1;
  }

  // Print some info.
  for (unsigned i = 0; i < entries.size(); i++) {
    const std::string name_info = !has_nam ? "" :
          mg::string::format(", Name: '%s'", nam.names[i].c_str());
    const bool is_compressed = entries[i].size_sectors !=
                               entries[i].size_uncompressed_sectors;
    const std::string compress_info = !is_compressed ? "" :
          mg::string::format(", Uncompressed size %u sectors (< %u bytes)",
                              entries[i].size_uncompressed_sectors,
                              entries[i].size_uncompressed_sectors *
                              mg::data::Mrg::SECTOR_SIZE);
    if (mrg_csv) {
      printf("%u,0x%08x,0x%08x,0x%08x,%s\n", i, entries[i].offset,
              entries[i].size_sectors,
              entries[i].size_uncompressed_sectors,
              has_nam ? nam.names[i].c_str() : "");
    } else {
      printf("Entry %8u: Offset 0x%08x, Size %u sectors "
             "(%u bytes)%s%s\n", i, entries[i].offset,
              entries[i].size_sectors, entries[i].size_sectors *
              mg::data::Mrg::SECTOR_SIZE, compress_info.c_str(),
              name_info.c_str());
    }
  }

  return 0;
}

static int mrg_extract(std::vector<std::string> &archives,
                       std::vector<std::string> &paths,
                       std::vector<std::string> &names) {
  // Handle extracting files from MRG archives.

  if (archives.empty()) {
    fprintf(stderr, "HED+MRG[+NAM] archives not specified for extracting.\n");
    return -1;
  }

  if (!paths.empty() && !isPotentialDirectory(paths[0])) {
    fprintf(stderr, "Specify a directory for extract "
                    "HED+MRG[+NAM] archives.\n");
    return -1;
  }

  // Expand archive if it's a glob pattern or directory.
  std::vector<std::string> arc_candidates;
  if (archives.size() == 1 && is_glob_pattern(archives[0])) {
    arc_candidates = expand_glob_pattern(archives[0]);
  } else if (archives.size() == 1 &&
             fs::is_directory(path_from_u8(archives[0]))) {
    // Apply *.hed pattern for directory.
    arc_candidates = expand_glob_pattern(archives[0] + "/*.hed");
  } else {
    arc_candidates = archives;
  }

  if (arc_candidates.empty()) {
    fprintf(stderr, "No .hed files found to extract HED+MRG[+NAM] archives.\n");
    return -1;
  }

  if ((!names.empty() || !indexes.empty()) && arc_candidates.size() > 1) {
    fprintf(stderr, "Specify only one HED+MRG[+NAM] archive when "
                    "specifying names or indexes of files to extract.\n");
    return -1;
  }

  std::vector<fs::path> archive_files;
  archive_files.reserve(arc_candidates.size());
  for (const auto &s : arc_candidates) archive_files.push_back(path_from_u8(s));

  fs::path output_dir, output_path;

  for (const auto &archive : archive_files) {

    // Test for input files.
    fs::path hed_path = archive;
    fs::path mrg_path = archive;
    hed_path.replace_extension(".hed");
    mrg_path.replace_extension(".mrg");

    if (!fs::is_regular_file(hed_path) || !fs::is_regular_file(mrg_path)) {
      fprintf(stderr, "Archive %s (+ .mrg) does not exist.\n",
                      path_to_u8(hed_path).c_str());
      continue;
    }

    // Read raw data for hed files.
    std::string hed_raw;
    if (!mg::fs::read_file(hed_path, hed_raw)) continue;

    // Try and map the mrg data.
    std::shared_ptr<mg::fs::MappedFile> mrg_data =
         mg::fs::MappedFile::open((mrg_path));
    if (mrg_data == nullptr) continue;

    // Try and read the NAM table as well. If we can't that's OK.
    fs::path nam_path = archive;
    nam_path.replace_extension(".nam");
    std::string nam_raw;
    mg::data::Nam nam;
    const bool has_nam = mg::fs::read_file(nam_path, nam_raw) &&
                         nam_read(nam_raw, nam);

    // Parse the MRG data.
    auto mrg = mg::data::MappedMrg::parse(hed_raw, mrg_data);
    if (mrg == nullptr) continue;

    // If we have a NAM and MRG, assert that
    // the filename count matches the entry count.
    if (has_nam && mrg->entries().size() != nam.names.size()) {
      fprintf(stderr, "MRG entry count (%zu) does not match "
                      "NAM entry count (%zu).\n",
                      mrg->entries().size(), nam.names.size());
      continue;
    }

    output_dir = paths.empty() ? archive.parent_path() : path_from_u8(paths[0]);

    // Ensure output dir exists.
    if (!output_dir.empty()) {
      std::error_code ec;
      fs::create_directories(output_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory %s: %s\n",
                        path_to_u8(output_dir).c_str(), ec.message().c_str());
        continue;
      }
    }

    // Utility method to write an index to an output file.
    // The entry index is always part of the filename, so entries with
    // duplicate names (possible when the NAM table has collisions) are
    // still written to unique paths and never overwrite each other.
    std::string output_basename = path_to_u8(archive.stem());

    auto write_entry = [&](unsigned index) -> void {
      std::string output_filename =
           mg::string::format("%s.%08lu.dat", output_basename.c_str(), index);

      // If we have a name table, use that name as well.
      if (has_nam) {
        output_filename =
            mg::string::format("%s.%08lu.%s.dat", output_basename.c_str(),
                                index, nam.names[index].c_str());
      }

      auto entry_data = mrg->entry_data(index);
      output_path = output_dir / path_from_u8(output_filename);
      if (!mg::fs::write_file(output_path, entry_data)) {
        return;
      }
      printf("Wrote %zu bytes to %s\n", entry_data.size(),
              path_to_u8(output_path).c_str());
    };

    // Build the set of entry indices to emit. Explicit indexes (global
    // `indexes` is a set<long>) and names (with glob expansion against the
    // NAM table) are unioned and de-duplicated; if neither is given, all
    // entries are selected.
    const bool want_subset = !indexes.empty() || !names.empty();
    std::set<size_t> selected;

    if (want_subset) {
      if (!names.empty()) {
        if (!has_nam) {
          fprintf(stderr, "%s has no NAM table; cannot resolve names.\n",
                          path_to_u8(archive).c_str());
        } else {
          // Build name -> indices once; duplicate names map to multiple
          // entries and all of them are selected on match.
          std::unordered_map<std::string, std::vector<size_t>> name_to_idx;
          for (size_t i = 0; i < nam.names.size(); ++i) {
            name_to_idx[toLower(nam.names[i])].push_back(i);
          }

          for (const auto &name : names) {

            if (is_glob_pattern(name)) {
              bool found = false;
              const std::string regex_pattern = "^" + glob_to_regex(name) + "$";
              const std::regex name_regex(regex_pattern,
                                          std::regex_constants::icase);

              for (const auto &[entry_name, indices] : name_to_idx) {
                if (std::regex_match(entry_name, name_regex)) {
                  selected.insert(indices.begin(), indices.end());
                  found = true;
                }
              }

              if (!found) {
                fprintf(stderr, "No files matching '%s' found in '%s'\n",
                                name.c_str(), path_to_u8(archive).c_str());
              }
            } else {
              auto it = name_to_idx.find(toLower(name));
              if (it == name_to_idx.end()) {
                fprintf(stderr, "Name '%s' not found in %s\n",
                                name.c_str(), path_to_u8(archive).c_str());
              } else {
                selected.insert(it->second.begin(), it->second.end());
              }
            }
          }
        }
      }

      // Union with explicit indexes.
      for (long i : indexes) {
        if (i < 0 || static_cast<size_t>(i) >= mrg->entries().size()) {
          fprintf(stderr, "Index %ld out of range for %s (entries: %zu)\n",
                          i, path_to_u8(archive).c_str(),
                          mrg->entries().size());
          continue;
        }
        selected.insert(static_cast<size_t>(i));
      }
    } else {
      for (size_t i = 0; i < mrg->entries().size(); i++) {
        selected.insert(i);
      }
    }

    // Emit selected entries in ascending index order.
    for (size_t idx : selected) {
      write_entry(static_cast<unsigned>(idx));
    }
  }

  return 0;
}

static int mrg_pack(std::vector<std::string> &archives,
                    std::vector<std::string> &paths,
                    std::vector<std::string> &names) {
  // Handle packing MRG archive.

  if (archives.size() != 1) {
    fprintf(stderr, "Specify only one HED+MRG[+NAM] archive for packing.\n");
    return -1;
  }

  // Expand paths if necessary.
  fs::path input_dir;
  std::vector<std::string> input_candidates;
  if (!paths.empty()) {
    if (paths.size() == 1 && is_glob_pattern(paths[0])) {
      input_candidates = expand_glob_pattern(paths[0]);
    } else if (paths.size() == 1 && fs::is_directory(path_from_u8(paths[0]))) {
      input_dir = path_from_u8(paths[0]);
    } else {
      input_candidates = paths;
    }
  } else {
    input_dir = path_from_u8(archives[0]);
    input_dir.replace_extension();
  }

  if (!input_dir.empty()) {
    // Apply *.dat pattern for directory.
    input_candidates = expand_glob_pattern(path_to_u8(input_dir) + "/*.dat");
  }

  if (input_candidates.empty()) {
    fprintf(stderr, "No files found to pack in HED+MRG[+NAM] archive.\n");
    return -1;
  }

  fs::path output_dir = path_from_u8(archives[0]).parent_path();

  if (!output_dir.empty()) {
    std::error_code ec;
    fs::create_directories(output_dir, ec);
    if (ec) {
      fprintf(stderr, "Failed to create output directory %s: %s\n",
                      path_to_u8(output_dir).c_str(), ec.message().c_str());
      return -1;
    }
  }

  std::vector<fs::path> input_files;
  input_files.reserve(input_candidates.size());
  for (const auto &s : input_candidates) input_files.push_back(path_from_u8(s));

  fs::path output_basepath = path_from_u8(archives[0]);
  output_basepath.replace_extension();

  // Read in each source file to a MRG entry.
  mg::data::Mrg mrg;
  for (const auto &input : input_files) {

    std::string data;
    if (!mg::fs::read_file(input, data)) return -1;

    // Attempt to detect certain compressed formats, so that we can put the
    // correct decompressed size in the hed.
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

  // Names were resolved by the argument parser (literals and @file
  // contents); just copy them into the NAM table.
  mg::data::Nam nam;
  nam.names = names;

  // Serialize mrg/hed.
  std::string mrg_out, hed_out;
  if (!mrg_write(mrg, hed_out, mrg_out)) {
    fprintf(stderr, "Failed to pack HED+MRG[+NAM] to %s\n",
                    path_to_u8(output_basepath).c_str());
    return -1;
  }

  // Write outputs.
  fs::path hed_path = output_basepath;
  fs::path mrg_path = output_basepath;
  hed_path.replace_extension(".hed");
  mrg_path.replace_extension(".mrg");

  if (!mg::fs::write_file(hed_path, hed_out)) return -1;
  if (!mg::fs::write_file(mrg_path, mrg_out)) return -1;

  // Serialize nam if given.
  std::string nam_out;
  if (nam.names.size() != 0) {
    if (!nam_write(nam, nam_out)) {
      fprintf(stderr, "Failed to serialize NAM.\n");
      return -1;
    }

    fs::path nam_path = output_basepath;
    nam_path.replace_extension(".nam");
    if (!mg::fs::write_file(nam_path, nam_out)) return -1;
  }

  return 0;
}

// Prepares `files` for processing:
//   1. Drops duplicate full paths (same path listed more than once is OK).
//   2. Drops entries whose filename does not match
//      "<archive_stem>.<8 digits>.<ext>"; such entries are reported to
//      stderr but are not treated as fatal.
//   3. Treats two surviving entries with the same index as an error.
// Returns index -> path on success; std::nullopt on duplicate indices.
static std::optional<std::map<long, std::string>>
prepare_archive_files(const std::vector<std::string> &files,
                      std::string_view archive_stem) {
  std::unordered_set<std::string> seen_paths;
  seen_paths.reserve(files.size());

  // Splits "dir/<prefix>.<NNNNNNNN>.<ext>" -> (prefix, index).
  auto split = [](std::string_view p)
      -> std::pair<std::string_view, std::string_view> {
    std::string_view fn = p;
    if (size_t s = fn.find_last_of("/\\"); s != std::string_view::npos)
      fn.remove_prefix(s + 1);
    const size_t d1 = fn.find('.');
    if (d1 == std::string_view::npos)
      return {fn, {}};
    const size_t d2 = fn.find('.', d1 + 1);
    return {fn.substr(0, d1),
            fn.substr(d1 + 1, d2 == std::string_view::npos
                                    ? std::string_view::npos
                                    : d2 - d1 - 1)};
  };

  std::map<long, std::string> by_index;

  for (const auto &p : files) {
    // Deduplicate by full path (tolerated: same path listed more than once).
    if (!seen_paths.insert(p).second) continue;

    const auto [prefix, index_str] = split(p);

    bool well_formed = (prefix == archive_stem) && (index_str.size() == 8);
    if (well_formed) {
      for (char c : index_str) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
          well_formed = false;
          break;
        }
      }
    }

    if (!well_formed) {
      fprintf(stderr, "Skipping '%s': expected '<%s>.<8 digits>.<ext>'\n",
                      p.c_str(), std::string(archive_stem).c_str());
      continue;
    }

    // Parse the 8-digit index. Length 8 guarantees it fits in long
    // (max 99'999'999 < 2^31), so from_chars cannot fail here.
    long idx = 0;
    auto [ptr, ec] = std::from_chars(index_str.data(),
                                     index_str.data() + index_str.size(), idx);
    if (ec != std::errc{} || ptr != index_str.data() + index_str.size()) {
      // Should be unreachable given the digit/length check above.
      fprintf(stderr, "Skipping '%s': bad index '%s'\n",
                       p.c_str(), std::string(index_str).c_str());
      continue;
    }

    // Duplicate index among survivors is an error.
    if (!by_index.emplace(idx, p).second) {
      fprintf(stderr, "Duplicate index %ld in '%s'\n", idx, p.c_str());
      return std::nullopt;
    }
  }

  return by_index;
}

static int mrg_replace(std::vector<std::string> &archives,
                       std::vector<std::string> &paths,
                       std::string &template_arc) {
  // Handle replacement of entries in MRG archive.

  if (template_arc.empty()) {
    fprintf(stderr, "Specify in --template the source HED+MRG[+NAM] "
                    "archive for replacement files.\n");
    return -1;
  }

  if (archives.size() != 1) {
    fprintf(stderr, "Specify in --archives only one path to a new"
                    "HED+MRG[+NAM] archive with replaced entries.\n");
    return -1;
  }

  if (paths.empty()) {
    fprintf(stderr, "Specify in --paths the paths to the files "
                    "for replacement in the HED+MRG[+NAM] archive.\n");
    return -1;
  }

  fs::path input_basepath = path_from_u8(template_arc);
  input_basepath.replace_extension();

  fs::path output_basepath = path_from_u8(archives[0]);
  output_basepath.replace_extension();

  if (output_basepath == input_basepath) {
    fprintf(stderr, "Specify in --archives a different path "
                    "for a new HED+MRG[+NAM] archive.\n");
    return -1;
  }

  // Check for the original mrg/hed files
  fs::path input_hed_path = input_basepath;
  fs::path input_mrg_path = input_basepath;
  input_hed_path.replace_extension(".hed");
  input_mrg_path.replace_extension(".mrg");

  if (!fs::is_regular_file(input_hed_path) ||
      !fs::is_regular_file(input_mrg_path)) {
    fprintf(stderr, "The source HED+MRG[+NAM] archive %s does not exist.\n",
                    path_to_u8(input_basepath).c_str());
    return -1;
  }

  const std::string archive_stem = path_to_u8(input_basepath.stem());

  auto by_index = prepare_archive_files(paths, archive_stem);
  if (!by_index) return -1;
  if (by_index->empty()) {
    fprintf(stderr, "No suitable files for archive '%s'\n",
                    archive_stem.c_str());
    return -1;
  }

  // Open each replacement file; the map is already sorted by index.
  std::map<long, std::unique_ptr<mg::fs::MappedFile>> replacement_files;
  for (const auto &[index, path] : *by_index) {
    auto mapped = mg::fs::MappedFile::open(path_from_u8(path));
    if (mapped == nullptr) return -1;
    replacement_files[index] = std::move(mapped);
  }

  // Read raw data for hed file.
  std::string hed_raw;
  if (!mg::fs::read_file(input_hed_path, hed_raw)) return -1;

  // Try and map the mrg data.
  std::shared_ptr<mg::fs::MappedFile> mrg_data =
       mg::fs::MappedFile::open(input_mrg_path);
  if (mrg_data == nullptr) return -1;

  // Parse the MRG data.
  auto mrg = mg::data::MappedMrg::parse(hed_raw, mrg_data);
  if (mrg == nullptr) return -1;

  fs::path output_dir = output_basepath.parent_path();

  if (!output_dir.empty()) {
    std::error_code ec;
    fs::create_directories(output_dir, ec);
    if (ec) {
      fprintf(stderr, "Failed to create output directory %s: %s\n",
                      path_to_u8(output_dir).c_str(), ec.message().c_str());
      return -1;
    }
  }

  // Make output paths.
  fs::path output_hed_path = output_basepath;
  fs::path output_mrg_path = output_basepath;
  output_hed_path.replace_extension(".hed");
  output_mrg_path.replace_extension(".mrg");

  mg::fs::OutputsGuard out_guard({output_mrg_path, output_hed_path});

  // Open hed output.
  const int hed_fd = mg::fs::open_for_write(output_hed_path);
  if (hed_fd == -1) {
    fprintf(stderr, "Failed to open '%s' - %s\n",
                    path_to_u8(output_hed_path).c_str(), strerror(errno));
    return -1;
  }
  std::shared_ptr<void> _defer_close_hed_fd(nullptr, [hed_fd](void *) {
                                              mg::fs::close_fd(hed_fd); });

  // Open mrg output.
  const int mrg_fd = mg::fs::open_for_write(output_mrg_path);
  if (mrg_fd == -1) {
    fprintf(stderr, "Failed to open '%s' - %s\n",
                    path_to_u8(output_mrg_path).c_str(), strerror(errno));
    return -1;
  }
  std::shared_ptr<void> _defer_close_mrg_fd(nullptr, [mrg_fd](void *) {
                                              mg::fs::close_fd(mrg_fd); });

  // Padding buffer for rounding to the nearest segment.
  char padding[mg::data::Mrg::SECTOR_SIZE];
  memset(padding, 0x0, sizeof(padding));

  // Generate our new hed/mrg files.
  ssize_t mrg_write_offset = 0;

  printf("Replace %zu files in %s\n", replacement_files.size(),
          path_to_u8(output_mrg_path).c_str());

  for (unsigned i = 0; i < mrg->entries().size(); i++) {

    // Create the header for this next entry.
    // Offset must always be the new current mrg offset.
    mg::data::Mrg::PackedEntryHeader header;
    header.offset = mrg_write_offset / mg::data::Mrg::SECTOR_SIZE;

    // Do we want to replace this index?
    const bool replace_index =
               replacement_files.find(i) != replacement_files.end();

    // Calculate the file size in header.
    if (replace_index) {
      // Use size / data from the replacement table.
      const auto &replacement_data = replacement_files.at(i);
      header.size_sectors =
          mg::data::Mrg::size_in_sectors(replacement_data->size());
      header.size_uncompressed_sectors = header.size_sectors;

      // If this is a known compress format,
      // update the decompressed sector size.
      {
        mg::data::Nxx nxx_header;
        if (extract_nxx_header(replacement_data->string_view(), nxx_header)) {
          header.size_uncompressed_sectors =
              mg::data::Mrg::size_in_sectors(nxx_header.size);
        }
      }
    } else {
      // Use the sizes / data from the old header.
      const auto &old_header = mrg->entries()[i];
      header.size_sectors = old_header.size_sectors;
      header.size_uncompressed_sectors = old_header.size_uncompressed_sectors;
    }

    // Write the data segment.
    if (replace_index) {
      // Write the new data.
      const auto &replacement_data = replacement_files.at(i);
      if(!mg::fs::write_exact(mrg_fd, replacement_data->data(),
                              replacement_data->size(), "mrg data")) {
        return -1;
      }
      mrg_write_offset += replacement_data->size();

      // Pad to the nearest sector.
      const ssize_t bytes_to_pad = (header.size_sectors *
            mg::data::Mrg::SECTOR_SIZE) - replacement_data->size();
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

    // Write the hew HED entry.
    header.to_file_order();
    if(!mg::fs::write_exact(hed_fd, &header, sizeof(header), "hed entry")) {
      return -1;
    }
  }

  // Write two all-F HED entries to indicate EOF.
  char eof[sizeof(mg::data::Mrg::PackedEntryHeader) * 2];
  memset(eof, 0xFF, sizeof(eof));
  if(!mg::fs::write_exact(hed_fd, eof, sizeof(eof), "hed eof")) {
    return -1;
  }

  out_guard.commit();

  printf("Wrote %s .hed and .mrg", path_to_u8(output_basepath).c_str());

  return 0;
}

static int nxx_decompress(std::vector<std::string> &archives,
                          std::vector<std::string> &paths) {

  // Handle decompression NX files.

  if (archives.empty()) {
    fprintf(stderr, "NX files not specified for decompress.\n");
    return -1;
  }

  // Expand archive if it's a glob pattern or directory.
  std::vector<std::string> arc_candidates;
  if (archives.size() == 1 && is_glob_pattern(archives[0])) {
    arc_candidates = expand_glob_pattern(archives[0]);
  } else {
    arc_candidates = archives;
  }

  if (arc_candidates.empty()) {
    fprintf(stderr, "No NX files found for decompression.\n");
    return -1;
  }

  fs::path output_dir;

  if (!paths.empty()) {
    if (paths.size() > 1) {
      fprintf(stderr, "Specify only one output file "
                      "or directory for them.\n");
      return -1;
    }
    if (!isPotentialDirectory(paths[0]) && arc_candidates.size() > 1) {
      fprintf(stderr, "Specify only one NX file when "
                      "specifying output file.\n");
      return -1;
    }

    if (isPotentialDirectory(paths[0])) {
      output_dir = path_from_u8(paths[0]);
    } else {
      output_dir = path_from_u8(paths[0]).parent_path();
    }

    if (!output_dir.empty()) {
      std::error_code ec;
      fs::create_directories(output_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory %s: %s\n",
                        path_to_u8(output_dir).c_str(), ec.message().c_str());
        return -1;
      }
    }
  }

  std::vector<fs::path> archive_files;
  archive_files.reserve(arc_candidates.size());
  for (const auto &s : arc_candidates) archive_files.push_back(path_from_u8(s));

  fs::path output_path;

  for (const auto &archive : archive_files) {

    if (!fs::is_regular_file(archive)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(archive).c_str());
      continue;
    }

    if (!paths.empty()) {
      if (isPotentialDirectory(paths[0])) {
        output_path = output_dir / archive.filename();
        output_path.replace_extension(".bntx");
      } else {
        output_path = path_from_u8(paths[0]);
      }
    } else {
      output_path = archive;
      output_path.replace_extension(".bntx");
    }

    std::string src;
    if (!mg::fs::read_file(archive, src)) return -1;

    std::string dest;
    if (!mg::data::nxx_decompress(src, dest)) {
      fprintf(stderr, "Failed to decompress %s\n", path_to_u8(archive).c_str());
      return -1;
    }

    if (!mg::fs::write_file(output_path, dest)) return -1;

    printf("Decompressed %s to %s\n", path_to_u8(archive).c_str(),
            path_to_u8(output_path).c_str());
  }

  return 0;
}

static int nxgx_compress(std::vector<std::string> &paths,
                         std::vector<std::string> &archives) {
  // Handle NXGX (NXGZ) compression.
  if (paths.empty()) {
    fprintf(stderr, "No files specified for compressing to NXGX.\n");
    return -1;
  }

  // Expand paths if necessary.
  std::vector<std::string> input_candidates;
  if (!paths.empty()) {
    if (paths.size() == 1 && is_glob_pattern(paths[0])) {
      input_candidates = expand_glob_pattern(paths[0]);
    } else {
      input_candidates = paths;
    }
  }

  if (input_candidates.empty()) {
    fprintf(stderr, "No files found to compress to NXGX.\n");
    return -1;
  }

  fs::path archives_dir;

  if (!archives.empty()) {
    if (archives.size() > 1) {
      fprintf(stderr, "Specify in --archives only one "
                      "NXGX file or directory for them.\n");
      return -1;
    }
    if (input_candidates.size() > 1 && !isPotentialDirectory(archives[0])) {
      fprintf(stderr, "Specify only one input file when "
                      "specifying a NXGX file.\n");
      return -1;
    }

    if (isPotentialDirectory(archives[0])) {
      archives_dir = path_from_u8(archives[0]);
    } else {
      archives_dir = path_from_u8(archives[0]).parent_path();
    }

    if (!archives_dir.empty()) {
      std::error_code ec;
      fs::create_directories(archives_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory %s: %s\n",
                        path_to_u8(archives_dir).c_str(), ec.message().c_str());
        return -1;
      }
    }
  }

  std::vector<fs::path> input_paths;
  input_paths.reserve(input_candidates.size());
  for (const auto &s : input_candidates) input_paths.push_back(path_from_u8(s));

  fs::path archive_path;

  for (const auto &path : input_paths) {

    if (!fs::is_regular_file(path)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(path).c_str());
      continue;
    }

    if (archives.empty()) {
      archive_path = path;
      archive_path.replace_extension(".dat");
    } else if (isPotentialDirectory(archives[0])) {
      archive_path = archives_dir / path.filename();
      archive_path.replace_extension(".dat");
    } else {
      archive_path = path_from_u8(archives[0]);
    }

    std::string src;
    if (!mg::fs::read_file(path, src)) continue;

    std::string dest;
    if (!mg::data::nxgx_compress(src, dest)) {
      fprintf(stderr, "Failed to compress %s\n", path_to_u8(path).c_str());
      continue;
    }

    if (!mg::fs::write_file(archive_path, dest)) continue;

    printf("Compressed %s to %s\n", path_to_u8(path).c_str(),
            path_to_u8(archive_path).c_str());
  }

  return 0;
}

static int nxcx_compress(std::vector<std::string> &paths,
                         std::vector<std::string> &archives) {
  // Handle NXCX (NXZ) compression.
  if (paths.empty()) {
    fprintf(stderr, "No files specified for compressing to NXCX.\n");
    return -1;
  }

  // Expand paths if necessary.
  std::vector<std::string> input_candidates;
  if (!paths.empty()) {
    if (paths.size() == 1 && is_glob_pattern(paths[0])) {
      input_candidates = expand_glob_pattern(paths[0]);
    } else {
      input_candidates = paths;
    }
  }

  if (input_candidates.empty()) {
    fprintf(stderr, "No files found to compress to NXCX.\n");
    return -1;
  }

  fs::path archives_dir;

  if (!archives.empty()) {
    if (archives.size() > 1) {
      fprintf(stderr, "Specify in --archives only one "
                      "NXCX file or directory for them.\n");
      return -1;
    }
    if (input_candidates.size() > 1 && !isPotentialDirectory(archives[0])) {
      fprintf(stderr, "Specify only one input file when "
                      "specifying a NXCX file.\n");
      return -1;
    }

    if (isPotentialDirectory(archives[0])) {
      archives_dir = path_from_u8(archives[0]);
    } else {
      archives_dir = path_from_u8(archives[0]).parent_path();
    }

    if (!archives_dir.empty()) {
      std::error_code ec;
      fs::create_directories(archives_dir, ec);
      if (ec) {
        fprintf(stderr, "Failed to create output directory %s: %s\n",
                        path_to_u8(archives_dir).c_str(), ec.message().c_str());
        return -1;
      }
    }
  }

  std::vector<fs::path> input_paths;
  input_paths.reserve(input_candidates.size());
  for (const auto &s : input_candidates) input_paths.push_back(path_from_u8(s));

  fs::path archive_path;

  for (const auto &path : input_paths) {

    if (!fs::is_regular_file(path)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(path).c_str());
      continue;
    }

    if (archives.empty()) {
      archive_path = path;
      archive_path.replace_extension(".dat");
    } else if (isPotentialDirectory(archives[0])) {
      archive_path = archives_dir / path.filename();
      archive_path.replace_extension(".dat");
    } else {
      archive_path = path_from_u8(archives[0]);
    }

    std::string src;
    if (!mg::fs::read_file(path, src)) continue;

    std::string dest;
    if (!mg::data::nxcx_compress(src, dest)) {
      fprintf(stderr, "Failed to compress %s\n", path_to_u8(path).c_str());
      continue;
    }

    if (!mg::fs::write_file(archive_path, dest)) continue;

    printf("Compressed %s to %s\n", path_to_u8(path).c_str(),
            path_to_u8(archive_path).c_str());
  }

  return 0;
}

static int bntx_extract(std::vector<std::string> &archives,
                        std::vector<std::string> &paths,
                        std::vector<std::string> &names) {
  // Handle extracting files from BNTX container.
  if (archives.empty()) {
    fprintf(stderr, "BNTX archives not specified for extracting textures.\n");
    return -1;
  }

  if (!paths.empty() && !isPotentialDirectory(paths[0])) {
    fprintf(stderr, "Specify in --paths directory for extract BNTX.\n");
    return -1;
  }

  // Expand archive if it's a glob pattern or directory.
  std::vector<std::string> arc_candidates;
  if (archives.size() == 1 && is_glob_pattern(archives[0])) {
    arc_candidates = expand_glob_pattern(archives[0]);
  } else if (archives.size() == 1 &&
             fs::is_directory(path_from_u8(archives[0]))) {
    // Apply *.mzp pattern for directory.
    arc_candidates = expand_glob_pattern(archives[0] + "/*.bntx");
  } else {
    arc_candidates = archives;
  }

  if (arc_candidates.empty()) {
    fprintf(stderr, "No BNTX containers found to extract textures.\n");
    return -1;
  }

  if (!names.empty() && arc_candidates.size() > 1) {
    fprintf(stderr, "Specify only one BNTX container when "
                    "specifying names of textures to extract.\n");
    return -1;
  }

  std::vector<fs::path> archive_files;
  archive_files.reserve(arc_candidates.size());
  for (const auto &s : arc_candidates) archive_files.push_back(path_from_u8(s));

  fs::path output_dir, output_path;

  for (const auto &archive : archive_files) {

    if (!fs::is_regular_file(archive)) {
      fprintf(stderr, "%s does not exist.\n", path_to_u8(archive).c_str());
      continue;
    }

    std::string bntx_data;
    if (!mg::fs::read_file(archive, bntx_data)) return -1;
    mg::data::Bntx bntx;

    if(bntx.load(bntx_data)) {
      fprintf(stderr, "Error while opening the %s",
                      path_to_u8(archive).c_str());
      continue;
    }

    const size_t count = bntx.texture_count();

    for (size_t i = 0; i < count; i++) {
      const std::string name = bntx.texture_name(i);
      const std::string san_name = bntx.sanitized_texture_filename(i);

      if (!names.empty() &&
          (std::find(names.begin(), names.end(), name) == names.end() &&
           std::find(names.begin(), names.end(), san_name) == names.end())) {
        continue;
      }

      const bool is_astc = bntx.texture_is_astc(i);
      const fs::path base_dir = paths.empty() ? archive.parent_path() :
                                path_from_u8(paths[0]);
      output_dir = base_dir / (is_astc ? "astc" : "dds");
      if (count > 1) output_dir /= bntx.name();
      output_path = output_dir /
                    path_from_u8(san_name + (is_astc ? ".astc" : ".dds"));

      if (fs::is_regular_file(output_path)) {
        // A file with this name is already there. BNTX archives often list the
        // full-size image first and a reduced copy under the same name after it,
        // so we keep the second one aside under thumbs/ instead of overwriting.
        output_dir = base_dir / (is_astc ? "astc" : "dds") / "thumbs";
        if (count > 1) output_dir /= bntx.name();
        output_path = output_dir /
                      path_from_u8(san_name + (is_astc ? ".astc" : ".dds"));


        fprintf(stderr, "Extracting thumb: '%s' from '%s'\n",
                        path_to_u8(output_path).c_str(),
                        path_to_u8(archive).c_str());
      } else {
        fprintf(stderr, "Extracting '%s' from '%s'\n",
                        path_to_u8(output_path).c_str(),
                        path_to_u8(archive).c_str());
      }

      if (!output_dir.empty()) {
        std::error_code ec;
        fs::create_directories(output_dir, ec);
        if (ec) {
          fprintf(stderr, "Failed to create output directory %s: %s\n",
                          path_to_u8(output_dir).c_str(), ec.message().c_str());
          continue;
        }
      }

      std::string texture;

      if (bntx.extract(i, texture)) {
        if (!mg::fs::write_file(output_path, texture)) continue;
        printf("Wrote %zu bytes to %s\n", texture.size(),
                path_to_u8(output_path).c_str());
      }
    }
  }

  return 0;
}

static int bntx_replace(std::vector<std::string> &archives,
                        std::vector<std::string> &paths,
                        std::vector<std::string> &names,
                        std::string &template_arc) {
  // Handle replacing textures in BNTX container.

  if (archives.size() != 1) {
    fprintf(stderr, "Specify only one output BNTX container or "
                    "directory for it when replacing textures..\n");
    return -1;
  }

  if (template_arc.empty()) template_arc = archives[0];

  if (!fs::is_regular_file(path_from_u8(template_arc))) {
    fprintf(stderr, "Specify in --template a BNTX container"
                    "for replacing textures.\n");
    return -1;
  }

  if (paths.size() != 1) {
    fprintf(stderr, "Specify only one texture file or directory"
                    "with them for replacing into BNTX container.\n");
    return -1;
  }

  if (fs::is_directory(path_from_u8(paths[0])) && !names.empty()) {
    fprintf(stderr, "Texture name is valid only for file in '--paths', "
                    "not for folder.\n");
    return -1;
  }

  if (names.size() > 1) {
    fprintf(stderr, "Specify only one texture name for replacing "
                    "one file in the BNTX container.\n");
    return -1;
  }

  std::vector<std::string> input_candidates;
  if (fs::is_directory(path_from_u8(paths[0]))) {
    input_candidates = walk_directory(path_from_u8(paths[0]));
  } else {
    input_candidates = paths;
  }

  if (input_candidates.empty()) {
    fprintf(stderr, "No files found for replacing in BNTX container.\n");
    return -1;
  }

  if (!names.empty() && input_candidates.size() > 1) {
    fprintf(stderr, "Specify only one texture file to replace the texture "
                    "identified by name within the BNTX container.\n");
    return -1;
  }

  std::vector<fs::path> input_paths;
  input_paths.reserve(input_candidates.size());
  for (const auto &s : input_candidates) input_paths.push_back(path_from_u8(s));

  const fs::path input_bntx = path_from_u8(template_arc);

  std::string bntx_data;
  if (!mg::fs::read_file(input_bntx, bntx_data)) return -1;

  mg::data::Bntx bntx;
  if (bntx.load(bntx_data)) {
    fprintf(stderr, "Error while opening the BNTX file.");
    return -1;
  }

  for (const auto &input_file : input_paths) {
    std::string file_data;
    if (!mg::fs::read_file(input_file, file_data)) return false;
    const std::string texture_name = !names.empty() ? names[0] :
                                     path_to_u8(input_file.stem());
    printf("Replacing %s\n", texture_name.c_str());
    if (!bntx.replace_named(texture_name, file_data, srgb)) return -1;
  }

  std::string out_data;
  if (!bntx.save(out_data)) {
    fprintf(stderr, "Failed to save bntx!\n");
    return -1;
  }

  fs::path output_path, output_dir;

  if (isPotentialDirectory(archives[0])) {
    output_path = path_from_u8(archives[0]) / input_bntx.filename();
  } else {
    output_path = path_from_u8(archives[0]);
  }

  output_dir = output_path.parent_path();

  if (!output_dir.empty()) {
    std::error_code ec;
    fs::create_directories(output_dir, ec);
    if (ec) {
      fprintf(stderr, "Failed to create output directory: %s: %s\n",
                      path_to_u8(output_dir).c_str(), ec.message().c_str());
      return -1;
    }
  }

  if (!mg::fs::write_file(output_path, out_data)) return -1;

  printf("Wrote %zu bytes to %s\n", out_data.size(),
          path_to_u8(output_path).c_str());

  return 0;
}

static void usage(const char *program_name) {
  printf("Usage: %s [options]\n\n", program_name);
  printf("Options:\n\n");
  printf("  -h, --help                    "
          "Show this help message and exit.\n");
  printf("  -hl, --hfa-list               "
          "Create lists of files in HFA archives\n"
          "                                  "
          "in a folder specified in --paths.\n");
  printf("  -he, --hfa-extract            "
          "Extract files from HFA archives.\n");
  printf("  -ai, --as-is                  "
          "Extract files from HFA archives in\n"
          "                                  "
          "their original form (as is) when\n"
          "                                  "
          "specifying a folder in --paths.\n");
  printf("  -hi, --hfa-inject             "
          "Inject files into an HFA archive.\n");
  printf("  -ha, --hfa-add                "
          "Add files to an existing or new\n"
          "                                  "
          "HFA archive. If specified in\n"
          "                                  "
          "--indexes, indexes will be sorted\n"
          "                                  "
          "in ascending order, and the paths\n"
          "                                  "
          "in --paths must match this order.\n");
  printf("  -lz, --lenzu                  "
          "Decompress lenzu files\n"
          "                                  "
          "(as .txt by default).\n");
  printf("  -ct, --ccit-txt               "
          "Convert CCIT to TXT table.\n"
          "                                  "
          "(After Lenzu decompress).\n");
  printf("  -tc, --txt-ccit               "
          "Convert TXT table to CCIT.\n");
  printf("  -cp, --cbg-png                "
          "Convert CBG to PNG.\n");
  printf("  -pc, --png-cbg                "
          "Convert PNG to CBG.\n");
  printf("  -mp, --mzp-png                "
          "Convert MzpImage archives to PNG.\n");
  printf("  -pm, --png-mzp                "
          "Convert PNG to MzpImage archive.\n");
  printf("  -mzi, --mzp-info              "
          "List information about the\n"
          "                                  "
          "existing MZP archive.\n");
  printf("  -mze, --mzp-extract           "
          "Extract .bin entries from\n"
          "                                  "
          "MZP archives to a folder.\n");
  printf("  -mzp, --mzp-pack              "
          "Combine .bin entries (or other\n"
          "                                  "
          "files) into ONE MZP archive.\n");
  printf("  -mzl, --mzp-localize          "
          "Create a localization archive\n"
          "                                  "
          "(script_text.mrg) from\n"
          "                                  "
          "localization string files, for\n"
          "                                  "
          "example named as follows:\n"
          "                                  "
          "01_loc_japanese.txt\n"
          "                                  "
          "02_loc_english.txt\n"
          "                                  "
          "03_loc_schinese.txt\n"
          "                                  "
          "04_loc_tchinese.txt\n"
          "                                  "
          "05_loc_dummy.txt\n");
  printf("  -mxd, --mzx-decompress        "
          "Decompress MZX files.\n");
  printf("  -mxc, --mzx-compress          "
          "Compress files to MZX.\n");
  printf("  -mxi, --mzx-invert            "
          "Invert bytes during decompression\n"
          "                                  "
          "from MZX or compression to MZX.\n");
  printf("  -mri, --mrg-info              "
          "Print the file list contained\n"
          "                                  "
          "in the HED+MRG[+NAM] archive.\n"
          "                                  "
          "Specify '--csv' to get output\n"
          "                                  "
          "in machine-readable format.\n");
  printf("  --csv                         "
          "Output of '--mrg-info' in machine\n"
          "                                  "
          "readable format (CSV).\n");
  printf("  -mre, --mrg-extract           "
          "Extract .dat entries from\n"
          "                                  "
          "HED+MRG[+NAM] archives to a folder.\n");
  printf("  -mrp, --mrg-pack              "
          "Construct a new HED+MRG[+NAM] archive\n"
          "                                  "
          "from individual files.\n");
  printf("  -mrgr, --mrg-replace          "
          "Replace entries in the ONE\n"
          "                                  "
          "HED+MRG[+NAM] archive. Archive file\n"
          "                                  "
          "indices are taken from the filenames.\n"
          "                                  "
          "The expected prefix is of the form\n"
          "                                  "
          "'arcname.00000000.', with the index\n"
          "                                  "
          "left-padded with zeros to 8 digits.\n"
          "                                  "
          "arcname must match the archive name;\n"
          "                                  "
          "the name and extension after the\n"
          "                                  "
          "prefix are ignored. Files with this\n"
          "                                  "
          "naming come from --mrg-extract.\n");
  printf("  -nxd, --nxx-decompress        "
          "Decompress NXX files.\n");
  printf("  -nxgx, --nxgx-compress        "
          "Compress files to NXGX (NXGZ).\n");
  printf("  -nxcx, --nxcx-compress        "
          "Compress files to NXCX (NXZ).\n");
  printf("  -be, --bntx-extract           "
          "Extract textures from BNTX\n"
          "                                  "
          "containers to a folder.\n");
  printf("  -br, --bntx-replace           "
          "Replace textures in a BNTX container.\n"
          "                                  "
          "Specify the replacement texture\n"
          "                                  "
          "file or the folder containing\n"
          "                                  "
          "replacement textures with --paths.\n"
          "                                  "
          "When replacing a single texture,\n"
          "                                  "
          "you can specify its name within\n"
          "                                  "
          "the container using --names if it\n"
          "                                  "
          "differs from the texture file’s name.\n");
  printf("  -kf, --keep-format            "
          "Preserve the original texture formats\n"
          "                                  "
          "during --bntx-replace. By default,\n"
          "                                  "
          "each texture’s format identifier is\n"
          "                                  "
          "changed to its sRGB variant.\n");
  printf("\n"
          "  General rules for --archives and --paths:\n"
          "  * A single path is a folder if its final component has no dot;\n"
          "    otherwise, it is a file.\n"
          "  * A folder or glob requires a single path; it expands to"
          " multiple\n    files only in that case.\n"
          "  * Supports glob patterns, e.g., *.hfa, *.png.\n"
          "  * Use @file to read values from a file, one per line.\n"
          "  * Whether a path is input or output depends on the mode.\n"
          "  * For converters and compressors (CCIT, CBG<>PNG, MzpImage<>PNG,"
          " MZX,\n    Lenzu), --archives and --paths must be both files"
          " or both folders,\n    or glob pattern and folder.\n"
          "  * If --paths gives FILES (not a folder), --archives must be"
          " a single\n    archive (applies to extraction by paths and"
          " to injection).\n"
          "\n");
  printf("  -a, --archives <paths> ...    "
          "Paths to HFA, MZP, MZP Image,\n"
          "                                  "
          "HED+MRG[+NAM], CBG, MZX,\n"
          "                                  "
          "NXX (NXGZ and NXZ), Lenzu,\n"
          "                                  "
          "CCIT or BNTX files, or the\n"
          "                                  "
          "folder containing them.\n");
  printf("  -p, --paths <paths> ...       "
          "Paths to a folder or files for\n"
          "                                  "
          "input or output, depending on mode.\n");
  printf("  -n, --names <names> ...       "
          "Names of files (with extensions) for\n"
          "                                  "
          "extraction from ONE HFA archive\n"
          "                                  "
          "or ONE HED+MRG[+NAM] archive.\n"
          "                                  "
          "Supports glob pattern, e.g., *.ctd.\n"
          "                                  "
          "Use @file to read names from a file,\n"
          "                                  "
          "one name per line.\n"
          "                                  "
          "For --mrg-pack, names populate the\n"
          "                                  "
          "NAM table of the new archive.\n"
          "                                  "
          "For --bntx-extract, specify names\n"
          "                                  "
          "of textures (not using glob) for\n"
          "                                  "
          "extraction from ONE BNTX container.\n"
          "                                  "
          "For --bntx-replace, specify the name\n"
          "                                  "
          "of a single texture in the BNTX\n"
          "                                  "
          "container if it differs from the\n"
          "                                  "
          "replacement file’s name.\n");
  printf("  -i, --indexes <indexes> ...   "
          "Indexes of entries for extraction\n"
          "                                  "
          "from ONE archive (HFA, MZP, or\n"
          "                                  "
          "HED+MRG[+NAM]), or adding files\n"
          "                                  "
          "in ONE HFA archive.\n");
  printf("  -t, --template <path>         "
          "Path to the template archive or folder\n"
          "                                  "
          "containing template archives for\n"
          "                                  "
          "--hfa-inject, --png-cbg and\n"
          "                                  "
          "--png-mzp, and a source archive for\n"
          "                                  "
          "--mrg-replace and --bntx-replace.\n"
          "                                  "
          "If a template is specified, you\n"
          "                                  "
          "can provide a path to a new archive\n"
          "                                  "
          "or folder for new archives\n"
          "                                  "
          "in --archives.\n");
}

static void short_usage(const char *program_name) {
  fprintf(stderr, "Usage: %s [options]\n", program_name);
  fprintf(stderr, "Options: -h, --help; -hl, --hfa-list; -he, --hfa-extract; "
                  "-ai, --as-is;\n         -hi, --hfa-inject; -ha, -hfa-add; "
                  "-lz, --lenzu; -ct, --ccit-txt;\n         -tc, --txt-ccit; "
                  "-cp, --cbg-png; -pc, --png-cbg; -mp, --mzp-png;\n         "
                  "-pm, --png-mzp; -mzi, --mzp-info; -mze, --mzp-extract;\n"
                  "         -mzp, --mzp-pack; -mzl, --mzp-localize (create a "
                  "localization\n            archive); -mxd, --mzx-decompress; "
                  "-mxc, --mzx-compress;\n         -mxi, --mzx-invert; "
                  "-mri, --mrg-info; --csv; -mre, --mrg-extract;\n         "
                  "-mrp, --mrg-pack; -mrgr, --mrg-replace; -nxd, "
                  "--nxx-decompress;\n         -nxgx, --nxgx-compress; -nxcx, "
                  "--nxcx-compress;\n         -be, --bntx-extract; -br, "
                  "--bntx-replace; -kf, --keep-format;\n         -a, --archives"
                  " <paths>; -p, --paths <paths>; -n, --names <names>;\n"
                  "         -i, --indexes <indexes>; -t, --template <path>\n");
}

int main(int argc, char **argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  const auto args = mg::get_utf8_args(argc, argv);
  const char *prog = args.empty() ? "mangetsu_tools" : args[0].c_str();

  if (args.size() < 2) {
    usage(prog);
    return 0;
  }

  bool hfa_list = false, hfa_ext = false, hfa_inj = false, hfa_add = false;
  bool lenzu_dec = false, ccit_txt = false, txt_ccit = false;
  bool cbg_png = false, png_cbg = false, mzp_png = false, png_mzp = false;
  bool mzp_inf = false, mzp_ext = false, mzp_pac = false, mzp_loc = false;
  bool mzx_dec = false, mzx_comp = false;
  bool mrg_inf = false, mrg_ext = false;
  bool mrg_pac = false, mrg_rep = false;
  bool nxx_dec = false, nxgx_comp = false, nxcx_comp = false;
  bool bntx_ext = false, bntx_rep = false;
  std::vector<std::string> archives, paths, names;
  std::string template_arc;

  auto missing = [&](const char *flag) {
    fprintf(stderr, "%s: error: missing values for %s\n", prog, flag);
    short_usage(prog);
  };

  // Parse arguments.
  for (size_t i = 1; i < args.size(); ++i) {
    std::string arg = args[i];
    if (arg == "-h" || arg == "--help") {
      usage(prog);
      return 0;
    } else if (arg == "-hl" || arg == "--hfa-list") {
      hfa_list = true;
    } else if (arg == "-he" || arg == "--hfa-extract") {
      hfa_ext = true;
    } else if (arg == "-ai" || arg == "--as-is") {
      as_is = hfa_ext = true;
    } else if (arg == "-hi" || arg == "--hfa-inject") {
      hfa_inj = true;
    } else if (arg == "-ha" || arg == "--hfa-add") {
      hfa_add = true;
    } else if (arg == "-lz" || arg == "--lenzu") {
      lenzu_dec = true;
    } else if (arg == "-ct" || arg == "--ccit-txt") {
      ccit_txt = true;
    } else if (arg == "-tc" || arg == "--txt-ccit") {
      txt_ccit = true;
    } else if (arg == "-cp" || arg == "--cbg-png") {
      cbg_png = true;
    } else if (arg == "-pc" || arg == "--png-cbg") {
      png_cbg = true;
    } else if (arg == "-mp" || arg == "--mzp-png") {
      mzp_png = true;
    } else if (arg == "-pm" || arg == "--png-mzp") {
      png_mzp = true;
    } else if (arg == "-mzi" || arg == "--mzp-info") {
      mzp_inf = true;
    } else if (arg == "-mze" || arg == "--mzp-extract") {
      mzp_ext = true;
    } else if (arg == "-mzp" || arg == "--mzp-pack") {
      mzp_pac = true;
    } else if (arg == "-mzl" || arg == "--mzp-localize") {
      mzp_loc = true;
    } else if (arg == "-mxd" || arg == "--mzx-decompress") {
      mzx_dec = true;
    } else if (arg == "-mxc" || arg == "--mzx-compress") {
      mzx_comp = true;
    } else if (arg == "-mxi" || arg == "--mzx-invert") {
      mzx_invert = true;
    } else if (arg == "-mri" || arg == "--mrg-info") {
      mrg_inf = true;
    } else if (arg == "--csv") {
      mrg_inf = mrg_csv = true;
    } else if (arg == "-mre" || arg == "--mrg-extract") {
      mrg_ext = true;
    } else if (arg == "-mrp" || arg == "--mrg-pack") {
      mrg_pac = true;
    } else if (arg == "-mrgr" || arg == "--mrg-replace") {
      mrg_rep = true;
    } else if (arg == "-nxd" || arg == "--nxx-decompress") {
      nxx_dec = true;
    } else if (arg == "-nxgx" || arg == "--nxgx-compress") {
      nxgx_comp = true;
    } else if (arg == "-nxcx" || arg == "--nxcx-compress") {
      nxcx_comp = true;
    } else if (arg == "-be" || arg == "--bntx-extract") {
      bntx_ext = true;
    } else if (arg == "-br" || arg == "--bntx-replace") {
      bntx_rep = true;
    } else if (args[i] == "-kf" || args[i] == "--keep-format") {
      srgb = false;
    } else if (arg == "-a" || arg == "--archives") {
      const size_t start = i;
      while (i + 1 < args.size() && !args[i + 1].empty() &&
             args[i + 1][0] != '-') {
        ++i;
        const std::string val = args[i];
        if (val.size() > 1 && val[0] == '@') {
          if (!paths_from_file(val.substr(1), archives)) {
            fprintf(stderr, "Failed to read archives from %s.\n",
                            val.c_str() + 1);
            return -1;
          }
        } else {
          archives.emplace_back(args[i]);
        }
      }
      if (i == start) { missing("--archives"); return -1; }
    } else if (arg == "-p" || arg == "--paths") {
      const size_t start = i;
      while (i + 1 < args.size() && !args[i + 1].empty() &&
             args[i + 1][0] != '-') {
        ++i;
        const std::string val = args[i];
        if (val.size() > 1 && val[0] == '@') {
          if (!paths_from_file(val.substr(1), paths)) {
            fprintf(stderr, "Failed to read paths from %s.\n", val.c_str() + 1);
            return -1;
          }
        } else {
          paths.emplace_back(val);
        }
      }
      if (i == start) { missing("--paths"); return -1; }
    } else if (arg == "-n" || arg == "--names") {
      const size_t start = i;
      while (i + 1 < args.size() && !args[i + 1].empty() &&
             args[i + 1][0] != '-') {
        ++i;
        const std::string val = args[i];
        if (val.size() > 1 && val[0] == '@') {
          if (!paths_from_file(val.substr(1), names)) {
            fprintf(stderr, "Failed to read names from %s.\n", val.c_str() + 1);
            return -1;
          }
        } else {
          names.emplace_back(val);
        }
      }
      if (i == start) { missing("--names"); return -1; }
    } else if (arg == "-i" || arg == "--indexes") {
      const size_t start = i;
      while (i + 1 < args.size() && !args[i + 1].empty() &&
             args[i + 1][0] != '-') {
        ++i;
        char *endptr = nullptr;
        long idx = strtol(args[i].c_str(), &endptr, 0);
        if (endptr == args[i].c_str() || *endptr != '\0') {
          fprintf(stderr, "%s: error: invalid index: %s\n",
                  prog, args[i].c_str());
          return -1;
        }
        indexes.emplace(idx);
      }
      if (i == start) { missing("--indexes"); return -1; }
    } else if (arg == "-t" || arg == "--template") {
      if (i + 1 >= args.size() || args[i + 1].empty() ||
          args[i + 1][0] == '-') {
        missing("--template");
        return -1;
      }
      template_arc = args[++i];
    } else {
      fprintf(stderr, "%s: error: unknown option: %s\n", prog, arg.c_str());
      short_usage(prog);
      return -1;
    }
  }

  // Handle operations.
  if (hfa_list) return listing_hfa(archives, paths);

  if (hfa_ext) return hfa_extract(archives, paths, names);

  if (hfa_inj) return hfa_inject(archives, paths, template_arc);

  if (hfa_add) return hfa_add_files(archives, paths, template_arc);

  if (lenzu_dec) return lenzu_decompress(archives, paths);

  if (ccit_txt) return ccit_to_txt(archives, paths);

  if (txt_ccit) return txt_to_ccit(paths, archives);

  if (cbg_png) return cbg_to_png(archives, paths);

  if (png_cbg) return png_to_cbg(paths, archives, template_arc);

  if (mzp_png) return mzp_to_png(archives, paths);

  if (png_mzp) return png_to_mzp(paths, archives, template_arc);

  if (mzp_inf) return mzp_info(archives);

  if (mzp_ext) return mzp_extract(archives, paths);

  if (mzp_pac) return mzp_pack(paths, archives);

  if (mzp_loc) return mzp_localize(paths, archives);

  if (mzx_dec) return mzx_decompress(archives, paths);

  if (mzx_comp) return mzx_compress(paths, archives);

  if (mrg_inf) return mrg_info(archives);

  if (mrg_ext) return mrg_extract(archives, paths, names);

  if (mrg_pac) return mrg_pack(archives, paths, names);

  if (mrg_rep) return mrg_replace(archives, paths, template_arc);

  if (nxx_dec) return nxx_decompress(archives, paths);

  if (nxgx_comp) return nxgx_compress(paths, archives);

  if (nxcx_comp) return nxcx_compress(paths, archives);

  if (bntx_ext) return bntx_extract(archives, paths, names);

  if (bntx_rep) return bntx_replace(archives, paths, names, template_arc);

  return 0;
}

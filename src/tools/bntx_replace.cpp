#include <string>
#include <cstdio>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#endif

#include <mg/data/bntx.hpp>
#include <mg/util/fs.hpp>
#include <mg/util/encoding.hpp>

namespace fs = std::filesystem;
using mg::fs::path_from_u8;
using mg::fs::path_to_u8;

static bool replace_one(mg::data::Bntx &bntx, const fs::path &dds_path,
                        const std::string &texture_name, bool srgb) {
  std::string dds_data;
  if (!mg::fs::read_file(dds_path, dds_data)) return false;
  // srgb=true  — force sRGB type (default).
  // srgb=false — keep DDS type as-is (--keep-format).
  return bntx.replace_named(texture_name, dds_data, srgb);
}

static void short_usage(const char *program_name) {
  fprintf(stderr, "Usage: %s [options] <bntx_file> <dds_or_dir> <output_dir>\n"
                  "Options: -h, --help; -k, --keep-format; "
                  "[-t texture_name | -d dds_sub_dir]\n",
                  program_name);
}

static void usage(const char *prog) {
  printf("Usage: %s [options] <bntx_file> <dds_or_dir> <output_dir>\n", prog);
  printf("\nReplace a texture in a BNTX file.\n\n"
         "Positional arguments:\n"
         "  <bntx_file>  Path to the BNTX archive to modify.\n"
         "  <dds_or_dir> DDS file to inject, or a directory of *.dds files\n"
         "               (names must match BNTX texture names, without .dds).\n"
         "  <output_dir> Directory to write the modified BNTX to.\n\n"
         "Options:\n"
         "  -h, --help         Show this help message and exit.\n"
         "  -k, --keep-format  Keep the DDS format type as-is.\n"
         "                       Default forces sRGB.\n"
         "  -t NAME            Texture name to replace when dds_or_dir\n"
         "                       is a DDS file.\n"
         "  -d DIR             Subdirectory to use within dds_or_dir when\n"
         "                       it is a folder.\n"
         "                     Use either -t or -d, not both.\n");
}

int main(int argc, char **argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  const auto args = mg::get_utf8_args(argc, argv);
  const char *prog = args.empty() ? "bntx_replace" : args[0].c_str();

  fs::path bntx_file;
  fs::path dds_path;
  fs::path output_folder;
  std::string texture_name;
  fs::path directory_name;
  bool srgb = true;

  for (size_t i = 1; i < args.size(); i++) {
    if (args[i] == "-h" || args[i] == "--help") {
      usage(prog);   // full help
      return 0;      // success, not an error
    } else if (args[i] == "-k" || args[i] == "--keep-format") {
      srgb = false;
    } else if (args[i] == "-t") {
      if (i + 1 >= args.size() || args[i + 1].empty() ||
          args[i + 1][0] == '-') {
        fprintf(stderr, "%s: error: missing value for -t\n", prog);
        short_usage(prog);
        return -1;
      }
      texture_name = args[++i];
    } else if (args[i] == "-d") {
      if (i + 1 >= args.size() || args[i + 1].empty() ||
          args[i + 1][0] == '-') {
        fprintf(stderr, "%s: error: missing value for -d\n", prog);
        short_usage(prog);
        return -1;
      }
      directory_name = path_from_u8(args[++i]);
    } else if (args[i].empty() || args[i][0] == '-') {
      fprintf(stderr, "Unknown option or empty argument: %s\n",
                      args[i].c_str());
      short_usage(prog);
      return -1;
    } else if (bntx_file.empty()) {
      bntx_file = path_from_u8(args[i]);
    } else if (dds_path.empty()) {
      dds_path = path_from_u8(args[i]);
    } else if (output_folder.empty()) {
      output_folder = path_from_u8(args[i]);
    } else {
      fprintf(stderr, "Too many arguments: %s\n", args[i].c_str());
      short_usage(prog);
      return -1;
    }
  }

  if (bntx_file.empty() || dds_path.empty() || output_folder.empty()) {
    fprintf(stderr, "%s: error: the following arguments are required: "
                    "bntx_file, dds_or_dir, output_dir\n", prog);
    short_usage(prog);
    return -1;
  }

  std::string bntx_data;
  if (!mg::fs::read_file(bntx_file, bntx_data)) return -1;

  mg::data::Bntx bntx;
  if (bntx.load(bntx_data)) {
    fprintf(stderr, "Error while opening the BNTX file.");
    return -1;
  }

  const fs::path base_name = directory_name.empty() ? bntx_file.stem() :
                             directory_name;

  bool ok = true;

  if (fs::is_directory(dds_path)) {
    if (!texture_name.empty()) {
      fprintf(stderr, "-t is valid only for file in 'dds_or_dir', "
                      "not for folder.\n");
      return -1;
    }
    bool found = false;
    for (auto &entry : fs::directory_iterator(dds_path)) {
      if (!entry.is_directory()) continue;
      if (entry.path().filename() != base_name) continue;
      found = true;
      for (auto &f : fs::directory_iterator(entry.path())) {
        if (!f.is_regular_file()) continue;
        const std::string tn = path_to_u8(f.path().stem());
        printf("Replacing %s\n", tn.c_str());
        ok = replace_one(bntx, dds_path, tn, srgb);
      }
      break;
    }
    if (!found) {
      fprintf(stderr, "Directory for replacing %s not found!\n",
                      path_to_u8(base_name).c_str());
      return -1;
    }
  } else {
    const std::string tn = texture_name.empty() ? path_to_u8(dds_path.stem()) :
                           texture_name;
    ok = replace_one(bntx, dds_path, tn, srgb);
  }

  if (!ok) return -1;

  std::string out_data;
  if (!bntx.save(out_data)) {
    fprintf(stderr, "Failed to save bntx!\n");
    return -1;
  }

  fs::path out_path = output_folder / bntx_file.filename();

  std::error_code ec;
  fs::create_directories(output_folder, ec);
  if (ec) {
    fprintf(stderr, "Failed to create directory for %s: %s\n",
                    path_to_u8(output_folder).c_str(), ec.message().c_str());
    return -1;
  }

  if (!mg::fs::write_file(out_path, out_data)) return -1;

  printf("Wrote %zu bytes to %s\n", out_data.size(),
          path_to_u8(out_path).c_str());

  return 0;
}

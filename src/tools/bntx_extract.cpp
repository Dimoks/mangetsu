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

int main(int argc, char **argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif

  const auto args = mg::get_utf8_args(argc, argv);

  if (args.size() < 2 || args.size() > 3) {
    fprintf(stderr, "Usage: %s <bntx_file> [output_dir]\n",
            args.empty() ? "bntx_extract" : args[0].c_str());
    return -1;
  }

  const fs::path bntx_path = path_from_u8(args[1]);
  const fs::path out_dir = args.size() == 3 ? path_from_u8(args[2])
                           : bntx_path.parent_path();

  printf("Input: %s\n", path_to_u8(bntx_path).c_str());

  std::string data;
  if (!mg::fs::read_file(bntx_path, data)) return -1;

  mg::data::Bntx bntx;

  if(bntx.load(data)) {
    fprintf(stderr, "Error while opening the BNTX file.");
    return -1;
  }

  fprintf(stderr, "Loaded BNTX: %zu textures, name '%s'\n",
                  bntx.texture_count(), bntx.name().c_str());

  const fs::path base_dir = out_dir;
  const size_t count = bntx.texture_count();

  for (size_t i = 0; i < count; i++) {
    const std::string name = bntx.sanitized_texture_filename(i);
    const bool is_astc = bntx.texture_is_astc(i);

    fs::path dir = base_dir / (is_astc ? "astc" : "dds");
    if (count > 1) dir /= bntx.name();

    fs::path out_path = dir / path_from_u8(name + (is_astc ? ".astc" : ".dds"));

    if (fs::is_regular_file(out_path)) {
      // A file with this name is already there. BNTX archives often list the
      // full-size image first and a reduced copy under the same name after it,
      // so we keep the second one aside under thumbs/ instead of overwriting.
      fs::path thumbs = base_dir / (is_astc ? "astc" : "dds") / "thumbs";
      if (count > 1) thumbs /= bntx.name();
      out_path = thumbs / path_from_u8(name + (is_astc ? ".astc" : ".dds"));

      fprintf(stderr, "Extracting thumb: '%s' from '%s'\n",
                      path_to_u8(out_path).c_str(), args[1].c_str());
    } else {
      fprintf(stderr, "Extracting '%s' from '%s'\n",
                      path_to_u8(out_path).c_str(), args[1].c_str());
    }

    if (!out_path.parent_path().empty()) {
      std::error_code ec;
      fs::create_directories(out_path.parent_path(), ec);
      if (ec) {
        fprintf(stderr, "Failed to create directory for %s: %s\n",
                        path_to_u8(out_path).c_str(), ec.message().c_str());
        continue;
      }
    }

    std::string out_data;

    if (bntx.extract(i, out_data)) {
      if (!mg::fs::write_file(out_path, out_data)) return -1;
      printf("Wrote %zu bytes to %s\n", out_data.size(),
              path_to_u8(out_path).c_str());
    }
  }

  return 0;
}

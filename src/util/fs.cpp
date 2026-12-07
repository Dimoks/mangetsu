#include <mg/util/fs.hpp>
#include <mg/util/encoding.hpp>

#include <fcntl.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <sys/mman.h>

#ifdef _WIN32
#include <io.h>
#include <sys/stat.h>
#else
#include <unistd.h>
#endif

// O_BINARY defined here for cross-compatibility (mode doesn't exist on *nix)
#ifndef O_BINARY
#define O_BINARY 0
#endif

namespace mg {
namespace fs {

// ---------------------------------------------------------------------------
// Path <-> UTF-8
// ---------------------------------------------------------------------------

std::filesystem::path path_from_u8(std::string_view s) {
#ifdef _WIN32
  auto w = u8_to_wstring(s);
  if (!w) {
    fprintf(stderr, "path_from_u8: invalid UTF-8 or too long: '%.*s'\n",
            static_cast<int>(s.size()), s.data());
    return {};
  }
  return std::filesystem::path(*w);
#else
  if (!is_valid_utf8(s)) {
    fprintf(stderr, "path_from_u8: invalid UTF-8: '%.*s'\n",
            static_cast<int>(s.size()), s.data());
    return {};
  }
  return std::filesystem::path(std::string(s));
#endif
}

std::string path_to_u8(const std::filesystem::path &p) {
#ifdef _WIN32
  auto s = wstring_to_u8(p.wstring());
  if (!s) {
    fprintf(stderr, "path_to_u8: path is not valid UTF-8.\n");
    return {};
  }
  return *s;
#else
  std::string s = p.string();
  if (!is_valid_utf8(s)) {
    fprintf(stderr, "path_to_u8: path is not valid UTF-8.\n");
    return {};
  }
  return s;
#endif
}

// ---------------------------------------------------------------------------
// open_for_read / open_for_write
// ---------------------------------------------------------------------------

int open_for_read(const std::filesystem::path &path) {
  if (path.empty()) {
    errno = ENOENT;
    fprintf(stderr, "open_for_read: empty path.\n");
    return -1;
  }
#ifdef _WIN32
  return ::_wopen(path.c_str(), _O_RDONLY | _O_BINARY);
#else
  return ::open(path.c_str(), O_RDONLY | O_BINARY);
#endif
}

int open_for_write(const std::filesystem::path &path) {
  if (path.empty()) {
    errno = ENOENT;
    fprintf(stderr, "open_for_write: empty path.\n");
    return -1;
  }
#ifdef _WIN32
  return ::_wopen(path.c_str(), _O_RDWR | _O_CREAT | _O_TRUNC | _O_BINARY,
                  _S_IREAD | _S_IWRITE);
#else
  return ::open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_BINARY, 0644);
#endif
}

// ---------------------------------------------------------------------------
// read_fd / write_fd / close_fd
// ---------------------------------------------------------------------------

ssize_t read_fd(int fd, void *buf, size_t size) {
#ifdef _WIN32
  return ::_read(fd, buf, static_cast<unsigned>(size));
#else
  return ::read(fd, buf, size);
#endif
}

ssize_t write_fd(int fd, const void *buf, size_t size) {
#ifdef _WIN32
  return ::_write(fd, buf, static_cast<unsigned>(size));
#else
  return ::write(fd, buf, size);
#endif
}

bool write_exact(int fd, const void *buf, size_t size, const char *what) {
  const ssize_t bytes_written = mg::fs::write_fd(fd, buf, size);
  if (bytes_written < 0) {
    fprintf(stderr, "write failed (%s): %s\n", what, strerror(errno));
    return false;
  }
  if (static_cast<size_t>(bytes_written) != size) {
    fprintf(stderr, "short write (%s): wrote %zu of %zu bytes\n",
            what, static_cast<size_t>(bytes_written), size);
    return false;
  }
  return true;
}

off_t lseek_fd(int fd, off_t offset, int whence) {
#ifdef _WIN32
  return ::_lseeki64(fd, offset, whence);
#else
  return ::lseek(fd, offset, whence);
#endif
}

int close_fd(int fd) {
#ifdef _WIN32
  return ::_close(fd);
#else
  return ::close(fd);
#endif
}

// ---------------------------------------------------------------------------
// MappedFile
// ---------------------------------------------------------------------------

MappedFile::~MappedFile() {
  ::munmap(const_cast<uint8_t *>(_data), static_cast<size_t>(_size));
}

std::unique_ptr<MappedFile>
MappedFile::open(const std::filesystem::path &path) {
  const int fd = open_for_read(path);
  if (fd == -1) {
    fprintf(stderr, "MappedFile::open: failed to open '%s': %s\n",
            path_to_u8(path).c_str(), strerror(errno));
    return nullptr;
  }

  std::shared_ptr<void> _defer_close_fd(nullptr, [=](...) { close_fd(fd); });

  const off_t file_size = lseek_fd(fd, 0, SEEK_END);
  if (file_size < 0) {
    fprintf(stderr, "MappedFile::open: lseek failed for '%s': %s\n",
            path_to_u8(path).c_str(), strerror(errno));
    return nullptr;
  }
  if (file_size == 0) {
    fprintf(stderr, "MappedFile::open: '%s' is empty.\n",
            path_to_u8(path).c_str());
    return nullptr;
  }

  if (lseek_fd(fd, 0, SEEK_SET) < 0) {
    fprintf(stderr, "MappedFile::open: lseek(SEEK_SET) failed for '%s': %s\n",
            path_to_u8(path).c_str(), strerror(errno));
    return nullptr;
  }

  void *mmapped = ::mmap(nullptr, static_cast<size_t>(file_size),
                         PROT_READ, MAP_PRIVATE, fd, 0);
  if (mmapped == MAP_FAILED) {
    fprintf(stderr, "MappedFile::open: mmap failed for '%s': %s\n",
            path_to_u8(path).c_str(), strerror(errno));
    return nullptr;
  }

  return std::unique_ptr<MappedFile>(new MappedFile(
      reinterpret_cast<uint8_t *>(mmapped), static_cast<ssize_t>(file_size)));
}

// ---------------------------------------------------------------------------
// read_file
// ---------------------------------------------------------------------------

bool read_file(const std::filesystem::path &path, std::string &out) {
  const int fd = open_for_read(path);
  if (fd == -1) {
    fprintf(stderr, "read_file: failed to open '%s': %s\n",
            path_to_u8(path).c_str(), strerror(errno));
    return false;
  }
  std::shared_ptr<void> _defer_close_fd(nullptr, [=](...) { close_fd(fd); });

  static const size_t read_blocksz = 4096;
  char buffer[read_blocksz];
  out.clear();
  while (true) {
    ssize_t bytes_read = read_fd(fd, buffer, read_blocksz);
    if (bytes_read < 0) {
      fprintf(stderr, "read_file: read failed for '%s': %s\n",
              path_to_u8(path).c_str(), strerror(errno));
      return false;
    }
    if (bytes_read == 0) break;              // EOF
    out.append(buffer, static_cast<size_t>(bytes_read));
  }

  return true;
}

// ---------------------------------------------------------------------------
// write_file
// ---------------------------------------------------------------------------

bool write_file(const std::filesystem::path &path, std::string_view data) {
  OutputsGuard output_guard({path});
  const int fd = open_for_write(path);
  if (fd == -1) {
    fprintf(stderr, "write_file: failed to open '%s': %s\n",
            path_to_u8(path).c_str(), strerror(errno));
    return false;
  }
  std::shared_ptr<void> _defer_close_fd(nullptr, [=](...) { close_fd(fd); });

  size_t total_bytes_written = 0;
  while (total_bytes_written < data.size()) {
    const ssize_t wrote_bytes = write_fd(fd, data.data() + total_bytes_written,
                                         data.size() - total_bytes_written);
    if (wrote_bytes < 0) {
      fprintf(stderr, "write_file: write failed for '%s': %s\n",
              path_to_u8(path).c_str(), strerror(errno));
      return false;
    }
    if (wrote_bytes == 0) {
      fprintf(stderr, "write_file: write returned 0 for '%s'\n",
              path_to_u8(path).c_str());
      return false;
    }
    total_bytes_written += static_cast<size_t>(wrote_bytes);
  }
  output_guard.commit();
  return true;
}

bool write_file(const std::filesystem::path &path, const std::string &data) {
  return write_file(path, std::string_view(data));
}

} // namespace fs
} // namespace mg

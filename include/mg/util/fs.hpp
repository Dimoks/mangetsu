#pragma once

#include <stdint.h>
#include <sys/types.h>

#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#include <filesystem>

namespace mg::fs {

// ---------------------------------------------------------------------------
// Path <-> UTF-8
// ---------------------------------------------------------------------------

std::filesystem::path path_from_u8(std::string_view s);
std::string path_to_u8(const std::filesystem::path &p);

// ---------------------------------------------------------------------------
// Raw fd I/O
// ---------------------------------------------------------------------------

class OutputsGuard {
public:
  explicit OutputsGuard(std::vector<std::filesystem::path> paths)
      : _paths(std::move(paths)) {}

  ~OutputsGuard() {
    if (_committed) return;
    std::error_code ec;
    for (const auto &p : _paths) std::filesystem::remove(p, ec);
  }

  OutputsGuard(const OutputsGuard &) = delete;
  OutputsGuard &operator=(const OutputsGuard &) = delete;
  OutputsGuard(OutputsGuard &&) = delete;
  OutputsGuard &operator=(OutputsGuard &&) = delete;

  void commit() noexcept { _committed = true; }

private:
  std::vector<std::filesystem::path> _paths;
  bool _committed = false;
};

int open_for_read(const std::filesystem::path &path);
int open_for_write(const std::filesystem::path &path);

// Returns the number of bytes read, 0 on EOF, -1 on error (errno is set).
ssize_t read_fd(int fd, void *buf, size_t size);

// Returns the number of bytes written, -1 on error (errno is set).
ssize_t write_fd(int fd, const void *buf, size_t size);

bool write_exact(int fd, const void *buf, size_t size, const char *what);

off_t lseek_fd(int fd, off_t offset, int whence);

// Closes the fd. Returns 0 on success, -1 on error.
int close_fd(int fd);

// ---------------------------------------------------------------------------
// MappedFile / read / write
// ---------------------------------------------------------------------------

class MappedFile {
public:
  static std::unique_ptr<MappedFile> open(const std::filesystem::path &path);
  ~MappedFile();

  const uint8_t *data() const { return _data; }
  ssize_t size() const { return _size; }
  std::string_view string_view() const {
    return std::string_view(reinterpret_cast<const char *>(_data),
                            static_cast<size_t>(_size));
  }

private:
  MappedFile(const uint8_t *data, ssize_t size) : _data(data), _size(size) {}
  MappedFile(const MappedFile &) = delete;
  MappedFile &operator=(const MappedFile &) = delete;
  const uint8_t *const _data;
  const ssize_t _size;
};

bool read_file(const std::filesystem::path &path, std::string &out);
bool write_file(const std::filesystem::path &path, std::string_view data);
bool write_file(const std::filesystem::path &path, const std::string &data);

} // namespace mg::fs

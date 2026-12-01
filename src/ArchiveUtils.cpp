#include <archive.h>
#include <archive_entry.h>
#include <curl/curl.h>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>
namespace falcon::pm::detail {
struct ArchiveReaderDeleter {
  void operator()(archive *a) const {
    if (a != nullptr) {
      archive_read_free(a);
    }
  }
};

struct ArchiveWriterDeleter {
  void operator()(archive *a) const {
    if (a != nullptr) {
      archive_write_free(a);
    }
  }
};

using ArchiveReaderPtr = std::unique_ptr<archive, ArchiveReaderDeleter>;
using ArchiveWriterPtr = std::unique_ptr<archive, ArchiveWriterDeleter>;
static inline void check_archive(int rc, archive *a) {
  if (rc != ARCHIVE_OK) {
    throw std::runtime_error(archive_error_string(a));
  }
}
template <typename T> static T *check_not_null(T *ptr, std::string_view msg) {
  if (ptr == nullptr) {
    throw std::runtime_error(std::string(msg));
  }
  return ptr;
}

static std::filesystem::path
strip_path_components(const std::filesystem::path &path, int count) {
  auto it = path.begin();
  for (int i = 0; i < count && it != path.end(); ++i) {
    ++it;
  }
  std::filesystem::path result;
  for (; it != path.end(); ++it) {
    result /= *it;
  }
  return result;
}

static void copy_archive_data(archive *reader, archive *writer) {
  const void *buffer = nullptr;
  size_t size = 0;
  la_int64_t offset = 0;

  while (true) {
    int rc = archive_read_data_block(reader, &buffer, &size, &offset);
    if (rc == ARCHIVE_EOF) {
      return;
    }
    check_archive(rc, reader);
    check_archive(static_cast<int>(
                      archive_write_data_block(writer, buffer, size, offset)),
                  writer);
  }
}

static void extract_entry(archive *reader, archive *writer,
                          archive_entry *entry,
                          const std::filesystem::path &output_dir,
                          int strip_components,
                          const std::filesystem::path &package_subdir) {
  auto rel =
      strip_path_components(archive_entry_pathname(entry), strip_components);
  if (!package_subdir.empty()) {
    auto rel_string = rel.generic_string();
    auto package_string = package_subdir.generic_string();
    if (!rel_string.starts_with(package_string)) {
      archive_read_data_skip(reader);
      return;
    }
    rel = std::filesystem::relative(rel, package_subdir);
  }
  if (rel.empty()) {
    archive_read_data_skip(reader);
    return;
  }

  auto output_path = output_dir / rel;
  archive_entry_set_pathname(entry, output_path.c_str());
  check_archive(archive_write_header(writer, entry), writer);

  copy_archive_data(reader, writer);
  check_archive(archive_write_finish_entry(writer), writer);
}
} // namespace falcon::pm::detail
namespace falcon::pm {
void extract_tarball(const std::filesystem::path &archive_path,
                     const std::filesystem::path &output_dir,
                     int strip_components = 0,
                     const std::filesystem::path &package_subdir = {}) {

  detail::ArchiveReaderPtr reader(
      detail::check_not_null(archive_read_new(), "archive_read_new failed"));
  archive_read_support_format_tar(reader.get());
  archive_read_support_filter_gzip(reader.get());
  detail::check_archive(
      archive_read_open_filename(reader.get(), archive_path.c_str(), 10240),
      reader.get());

  detail::ArchiveWriterPtr writer(detail::check_not_null(
      archive_write_disk_new(), "archive_write_disk_new failed"));
  archive_write_disk_set_options(
      writer.get(), ARCHIVE_EXTRACT_TIME | ARCHIVE_EXTRACT_PERM |
                        ARCHIVE_EXTRACT_ACL | ARCHIVE_EXTRACT_FFLAGS);

  archive_entry *entry = nullptr;

  while (true) {
    int rc = archive_read_next_header(reader.get(), &entry);
    if (rc == ARCHIVE_EOF) {
      break;
    }
    detail::check_archive(rc, reader.get());
    detail::extract_entry(reader.get(), writer.get(), entry, output_dir,
                          strip_components, package_subdir);
  }
}
} // namespace falcon::pm

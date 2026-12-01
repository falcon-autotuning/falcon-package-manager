#pragma once

#include <filesystem>

namespace falcon::pm {

void extract_tarball(const std::filesystem::path &archive_path,
                     const std::filesystem::path &output_dir,
                     int strip_components = 0,
                     const std::filesystem::path &package_subdir = {});

}

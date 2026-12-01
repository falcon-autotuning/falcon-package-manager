#include "falcon-package-manager/PackageManager.hpp"
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace fs = std::filesystem;

inline void require_network() {
  int sock = socket(AF_INET, SOCK_STREAM, 0);
  if (sock < 0) {
    GTEST_SKIP() << "Network check failed: cannot create socket";
    return;
  }
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(53);
  addr.sin_addr.s_addr = htonl(0x08080808);
  int result = connect(sock, reinterpret_cast<sockaddr *>(&addr), sizeof(addr));
  close(sock);
  if (result != 0) {
    GTEST_SKIP() << "Network unavailable: skipping test";
  }
}

class GitHubPackageIntegrationTest : public ::testing::Test {
protected:
  static fs::path tmp_;

  static void SetUpTestSuite() {
    require_network();

    tmp_ = fs::temp_directory_path() / "falcon_pm_github_integration";

    fs::remove_all(tmp_);
    fs::create_directories(tmp_);

    falcon::pm::PackageManager::init(tmp_, "test-project");
  }

  static void TearDownTestSuite() { fs::remove_all(tmp_); }
};

fs::path GitHubPackageIntegrationTest::tmp_;

TEST_F(GitHubPackageIntegrationTest, InstallArrayPackageFromGitHub) {
  falcon::pm::PackageManager pm(tmp_);

  std::string array_url =
      "github.com/falcon-autotuning/std-lib/collections/array";

  try {
    pm.install(array_url);
    EXPECT_EQ(pm.manifest().dependencies.size(), 1U);
    EXPECT_EQ(pm.manifest().dependencies.front().name, "array");
  } catch (const std::exception &e) {
    GTEST_SKIP() << "Network error: " << e.what();
  }
}

TEST_F(GitHubPackageIntegrationTest, ResolveImportsFromGitHubPackages) {
  falcon::pm::PackageManager pm(tmp_);

  std::string array_url =
      "github.com/falcon-autotuning/std-lib/collections/array";
  std::string map_url = "github.com/falcon-autotuning/std-lib/collections/map";

  try {
    pm.install(array_url);
    pm.install(map_url);

    auto main_fal = tmp_ / "main.fal";
    std::ofstream main_f(main_fal);
    main_f << "import \"" << array_url << "\";\n";
    main_f << "import \"" << map_url << "\";\n";
    main_f.close();

    auto resolved = pm.resolve_imports(main_fal, {array_url, map_url});
    ASSERT_EQ(resolved.size(), 2u);
    EXPECT_EQ(resolved[0].module_name, "array");
    EXPECT_EQ(resolved[1].module_name, "map");
  } catch (const std::exception &e) {
    GTEST_SKIP() << "Network error: " << e.what();
  }
}

TEST_F(GitHubPackageIntegrationTest, CachingPreventsRedundantDownloads) {
  falcon::pm::PackageManager pm(tmp_);

  std::string array_url =
      "github.com/falcon-autotuning/std-lib/collections/array";

  try {
    pm.install(array_url);
    auto list1 = pm.list();

    pm.install(array_url);
    auto list2 = pm.list();

    EXPECT_EQ(list1.size(), list2.size());
  } catch (const std::exception &e) {
    GTEST_SKIP() << "Network error: " << e.what();
  }
}

TEST_F(GitHubPackageIntegrationTest, PackageStructureIsMaintained) {
  falcon::pm::PackageManager pm(tmp_);

  std::string array_url =
      "github.com/falcon-autotuning/std-lib/collections/array";

  try {
    pm.install(array_url);

    auto cache_dir = tmp_ / ".falcon" / "cache" / "std-lib";
    auto package_dir = cache_dir / "collections" / "array";

    EXPECT_TRUE(std::filesystem::exists(package_dir));
    EXPECT_TRUE(std::filesystem::exists(package_dir / "falcon.yml"));
    EXPECT_TRUE(std::filesystem::exists(package_dir / "array.fal"));
  } catch (const std::exception &e) {
    GTEST_SKIP() << "Network error: " << e.what();
  }
}

TEST_F(GitHubPackageIntegrationTest,
       NestedModulePathDoesNotRequireOwnFalconManifest) {
  falcon::pm::PackageManager pm(tmp_);

  const std::string import_path =
      "github.com/falcon-autotuning/std-lib/collections/array/tests";

  try {
    auto resolved = pm.resolve_imports(tmp_ / "dummy.fal", {import_path});

    ASSERT_EQ(resolved.size(), 1u);

    // The important assertion:
    // resolution succeeded even though
    // libs/collections/tests likely has no falcon.yml.
    EXPECT_TRUE(std::filesystem::exists(resolved.front().absolute_path));

  } catch (const std::exception &e) {
    FAIL() << e.what();
  }
}

TEST_F(GitHubPackageIntegrationTest, VersionedModuleImportResolvesCorrectly) {
  falcon::pm::PackageManager pm(tmp_);

  const std::string import_path =
      "github.com/falcon-autotuning/std-lib/collections/array@v1.2.5";

  try {
    auto resolved = pm.resolve_imports(tmp_ / "dummy.fal", {import_path});

    ASSERT_EQ(resolved.size(), 1u);

    EXPECT_TRUE(std::filesystem::exists(resolved.front().absolute_path));

    EXPECT_EQ(resolved.front().module_name, "array");

  } catch (const std::exception &e) {
    FAIL() << e.what();
  }
}

TEST_F(GitHubPackageIntegrationTest,
       VersionedModuleImportUsesTestingDirectory) {
  falcon::pm::PackageManager pm(tmp_);

  const std::string import_path =
      "github.com/falcon-autotuning/std-lib/testing@v1.2.5";

  auto resolved = pm.resolve_imports(tmp_ / "dummy.fal", {import_path});

  ASSERT_EQ(resolved.size(), 1u);

  EXPECT_NE(resolved.front().package_root.string().find("testing"),
            std::string::npos);

  EXPECT_EQ(resolved.front().package_root.string().find('@'),
            std::string::npos);
}

TEST_F(GitHubPackageIntegrationTest,
       ExplicitImportVersionOverridesManifestVersion) {
  falcon::pm::PackageManager pm(tmp_);

  auto manifest = falcon::pm::PackageManifest::load(tmp_ / "falcon.yml");

  falcon::pm::Dependency dep;
  dep.name = "array";
  dep.github = "github.com/falcon-autotuning/std-lib/collections/array";
  dep.version = "v1.2.4";

  manifest.dependencies.push_back(dep);
  manifest.save(tmp_ / "falcon.yml");

  const std::string import_path =
      "github.com/falcon-autotuning/std-lib/collections/array@v1.2.5";

  auto resolved = pm.resolve_imports(tmp_ / "dummy.fal", {import_path});

  ASSERT_EQ(resolved.size(), 1u);
  EXPECT_EQ(resolved.front().resolved_version, "v1.2.5");
  EXPECT_TRUE(std::filesystem::exists(resolved.front().absolute_path));
}

TEST_F(GitHubPackageIntegrationTest,
       ManifestVersionUsedWhenImportOmitsVersion) {
  falcon::pm::PackageManager pm(tmp_);

  auto manifest = falcon::pm::PackageManifest::load(tmp_ / "falcon.yml");

  falcon::pm::Dependency dep;
  dep.name = "array";
  dep.github = "github.com/falcon-autotuning/std-lib/collections/array";
  dep.version = "v1.2.5";

  manifest.dependencies.push_back(dep);
  manifest.save(tmp_ / "falcon.yml");

  auto resolved = pm.resolve_imports(
      tmp_ / "dummy.fal",
      {"github.com/falcon-autotuning/std-lib/collections/array"});

  ASSERT_EQ(resolved.size(), 1U);
  EXPECT_EQ(resolved.front().resolved_version,
            "v1.2.5"); // resolved from the manifest
  EXPECT_TRUE(std::filesystem::exists(resolved.front().absolute_path));
}

TEST_F(GitHubPackageIntegrationTest, LatestVersionUsedWhenNoVersionSpecified) {
  falcon::pm::PackageManager pm(tmp_);

  auto resolved = pm.resolve_imports(
      tmp_ / "dummy.fal",
      {"github.com/falcon-autotuning/std-lib/collections/array"});

  ASSERT_EQ(resolved.size(), 1u);

  EXPECT_EQ(resolved.front().resolved_version,
            "v1.2.5"); // is the latest version
  EXPECT_TRUE(std::filesystem::exists(resolved.front().absolute_path));
}

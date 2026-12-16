// Stage 4: directory traversal, exclude filtering, path mirroring and the worker pool.
#include "test_framework.hpp"
#include "vulcan/batch_runner.hpp"
#include "vulcan/compiler_verifier.hpp"

#include <algorithm>
#include <atomic>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>

using namespace vulcan;
namespace fs = std::filesystem;

namespace {

void touch(const fs::path& path, std::string_view content = "print(1)\n") {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << content;
}

std::string read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::vector<std::string> relatives(const ScanResult& scan) {
    std::vector<std::string> out;
    for (const auto& f : scan.files) out.push_back(f.relative.generic_string());
    return out;
}

/// A tree with sources, unsupported files and commonly excluded directories.
void make_project(const fs::path& root) {
    touch(root / "main.py");
    touch(root / "lib" / "util.rb", "puts 1\n");
    touch(root / "lib" / "deep" / "fast.asm", "ret\n");
    touch(root / "lib" / "deep" / "arm.s", "ret\n");
    touch(root / "README.md", "# readme\n");
    touch(root / "lib" / "notes.txt", "x\n");
    touch(root / ".git" / "hooks" / "pre-commit.py");
    touch(root / "__pycache__" / "main.cpython-312.py");
    touch(root / "venv" / "lib" / "site.py");
    touch(root / "build" / "generated.py");
    touch(root / "tests" / "test_main.py");
}

TranspileResult fake_success(const TranspileRequest& request) {
    TranspileResult r;
    r.success = true;
    r.language = SourceLanguage::Python;
    r.attempts = 1;
    CompilerResult c;
    c.success = true;
    r.history.push_back(c);
    r.cpp_code = "// from " + request.input_path.filename().string() + "\nint main() {}\n";
    return r;
}

}  // namespace

TEST_CASE("glob_match supports *, ? and **") {
    CHECK(glob_match("*.py", "main.py"));
    CHECK(!glob_match("*.py", "lib/main.py"));
    CHECK(glob_match("venv*", "venv3"));
    CHECK(glob_match("test_?.py", "test_a.py"));
    CHECK(!glob_match("test_?.py", "test_ab.py"));
    CHECK(glob_match("vendor/**", "vendor/a/b/c.py"));
    CHECK(glob_match("**/gen/*.py", "src/gen/x.py"));
    CHECK(glob_match("**/gen/*.py", "gen/x.py"));
    CHECK(!glob_match("src/*.py", "src/a/b.py"));
    CHECK(glob_match("src/**/*.py", "src/a/b.py"));
    CHECK(glob_match("", ""));
    CHECK(!glob_match("a", ""));
}

TEST_CASE("is_excluded matches component names and relative paths") {
    const std::vector<std::string> patterns{"build", "*_test.py", "vendor/third_party", "src/gen/*.rb"};
    CHECK(is_excluded("build", patterns));
    CHECK(is_excluded("a/build/x.py", patterns));
    CHECK(is_excluded("pkg/io_test.py", patterns));
    CHECK(is_excluded("vendor/third_party/x/y.py", patterns));
    CHECK(is_excluded("src/gen/a.rb", patterns));
    CHECK(!is_excluded("src/gen/sub/a.rb", patterns));
    CHECK(!is_excluded("builder/x.py", patterns));
    CHECK(!is_excluded("vendor/mine.py", patterns));
    CHECK(is_excluded("x/venv/y.py", {"venv/"}));  // trailing slash means the same directory
    CHECK(is_excluded("cache/a.py", {"./cache"}));
    CHECK(is_excluded("lib/win/a.py", {"lib\\win"}));
    CHECK(!is_excluded("a.py", {""}));
}

TEST_CASE("mirror_output_path keeps the folder structure and swaps the extension") {
    CHECK(mirror_output_path("pkg/sub/mod.py", "out") == fs::path("out/pkg/sub/mod.cpp").lexically_normal());
    CHECK(mirror_output_path("x.s", "out") == fs::path("out/x.cpp").lexically_normal());
    CHECK(mirror_output_path("a/x.py", "out", true) == fs::path("out/a/x.py.cpp").lexically_normal());
}

TEST_CASE("scan_directory finds supported sources and applies default and user excludes") {
    TempDirectory dir;
    REQUIRE(dir.valid());
    const fs::path in = dir.path() / "project";
    make_project(in);

    const ScanResult all = scan_directory(in, dir.path() / "out");
    REQUIRE(all.ok());
    CHECK(relatives(all) == std::vector<std::string>({"build/generated.py", "lib/deep/arm.s", "lib/deep/fast.asm",
                                                      "lib/util.rb", "main.py", "tests/test_main.py"}));

    ScanOptions options;
    options.excludes = {"build", "tests/"};
    const ScanResult filtered = scan_directory(in, dir.path() / "out", options);
    CHECK(relatives(filtered) ==
          std::vector<std::string>({"lib/deep/arm.s", "lib/deep/fast.asm", "lib/util.rb", "main.py"}));

    ScanOptions no_defaults;
    no_defaults.use_default_excludes = false;
    const auto raw = relatives(scan_directory(in, dir.path() / "out", no_defaults));
    CHECK(std::find(raw.begin(), raw.end(), "venv/lib/site.py") != raw.end());
    CHECK(std::find(raw.begin(), raw.end(), ".git/hooks/pre-commit.py") != raw.end());
}

TEST_CASE("scan_directory mirrors outputs under the output directory") {
    TempDirectory dir;
    REQUIRE(dir.valid());
    const fs::path in = dir.path() / "src";
    const fs::path out = dir.path() / "cpp";
    touch(in / "pkg" / "mod.py");
    const ScanResult scan = scan_directory(in, out);
    REQUIRE(scan.files.size() == 1);
    CHECK(scan.files[0].source == in / "pkg" / "mod.py");
    CHECK(scan.files[0].output == (out / "pkg" / "mod.cpp").lexically_normal());
}

TEST_CASE("scan_directory keeps extensions when two sources would collide") {
    TempDirectory dir;
    REQUIRE(dir.valid());
    touch(dir.path() / "in" / "algo.py");
    touch(dir.path() / "in" / "algo.rb", "puts 1\n");
    touch(dir.path() / "in" / "solo.py");
    const ScanResult scan = scan_directory(dir.path() / "in", dir.path() / "out");
    REQUIRE(scan.files.size() == 3);
    std::set<std::string> outputs;
    for (const auto& f : scan.files) outputs.insert(f.output.filename().string());
    CHECK(outputs == std::set<std::string>({"algo.py.cpp", "algo.rb.cpp", "solo.cpp"}));
}

TEST_CASE("scan_directory skips an output directory nested in the input") {
    TempDirectory dir;
    REQUIRE(dir.valid());
    touch(dir.path() / "a.py");
    touch(dir.path() / "out" / "old.py");
    const ScanResult scan = scan_directory(dir.path(), dir.path() / "out");
    CHECK(relatives(scan) == std::vector<std::string>({"a.py"}));
}

TEST_CASE("scan_directory rejects a missing input directory") {
    const ScanResult scan = scan_directory("/definitely/not/here/vulcan", "out");
    CHECK(!scan.ok());
    CHECK(scan.error.find("not a directory") != std::string::npos);
}

#ifndef _WIN32
TEST_CASE("scan_directory does not follow symbolic links") {
    TempDirectory outside;
    TempDirectory dir;
    REQUIRE(outside.valid());
    REQUIRE(dir.valid());
    touch(outside.path() / "secret.py");
    touch(dir.path() / "real.py");
    std::error_code ec;
    fs::create_symlink(outside.path() / "secret.py", dir.path() / "link.py", ec);
    REQUIRE(!ec);
    fs::create_directory_symlink(outside.path(), dir.path() / "linked_dir", ec);
    REQUIRE(!ec);
    const ScanResult scan = scan_directory(dir.path(), dir.path() / "out");
    CHECK(relatives(scan) == std::vector<std::string>({"real.py"}));
    REQUIRE(scan.skipped.size() == 1);
    CHECK(scan.skipped[0].find("link.py: symbolic link not followed") != std::string::npos);
}
#endif

TEST_CASE("BatchRunner translates every file, writes mirrored outputs and keeps scan order") {
    TempDirectory dir;
    REQUIRE(dir.valid());
    const fs::path in = dir.path() / "in";
    for (int i = 0; i < 12; ++i) touch(in / ("pkg" + std::to_string(i % 3)) / ("m" + std::to_string(i) + ".py"));
    const ScanResult scan = scan_directory(in, dir.path() / "out");
    REQUIRE(scan.files.size() == 12);

    std::atomic<int> factories{0};
    std::atomic<int> active{0};
    std::atomic<int> peak{0};
    BatchOptions options;
    options.jobs = 4;
    std::vector<std::size_t> progress;
    options.progress = [&](std::size_t done, std::size_t total, const BatchFileResult&) {
        CHECK(total == 12);
        progress.push_back(done);  // serialised by the runner, so no lock here
    };
    BatchRunner runner(
        [&]() -> TranspileFn {
            ++factories;
            return [&](const TranspileRequest& request, const LogFn& log) {
                const int now = ++active;
                int seen = peak.load();
                while (now > seen && !peak.compare_exchange_weak(seen, now)) {
                }
                log("translating");
                std::this_thread::sleep_for(std::chrono::milliseconds{20});
                --active;
                return fake_success(request);
            };
        },
        options);
    const BatchReport report = runner.run(scan.files);

    CHECK(report.jobs == 4);
    CHECK(factories == 4);          // one transpiler (LLM client) per worker
    CHECK(peak <= 4);               // bounded concurrency
    CHECK(peak >= 2);               // and actually parallel
    REQUIRE(report.files.size() == 12);
    CHECK(report.succeeded() == 12);
    std::sort(progress.begin(), progress.end());
    for (std::size_t i = 0; i < progress.size(); ++i) CHECK(progress[i] == i + 1);
    for (std::size_t i = 0; i < 12; ++i) {
        CHECK(report.files[i].source == scan.files[i].relative);
        CHECK(fs::exists(scan.files[i].output));
        CHECK(read_file(scan.files[i].output).find("// from " + scan.files[i].source.filename().string()) == 0);
    }
}

TEST_CASE("BatchRunner records failures without writing output") {
    TempDirectory dir;
    REQUIRE(dir.valid());
    const fs::path in = dir.path() / "in";
    touch(in / "ok.py");
    touch(in / "broken.py");
    touch(in / "differs.rb", "puts 1\n");
    touch(in / "huge.py", std::string(1024 * 1024 + 1, '#'));
    const ScanResult scan = scan_directory(in, dir.path() / "out");
    REQUIRE(scan.files.size() == 4);

    BatchOptions options;
    options.jobs = 2;
    options.request_template.max_retries = 1;
    std::mutex seen_mutex;
    std::vector<int> seen_retries;
    BatchRunner runner(
        [&]() -> TranspileFn {
            return [&](const TranspileRequest& request, const LogFn&) {
                {
                    const std::lock_guard lock(seen_mutex);
                    seen_retries.push_back(request.max_retries);
                }
                const std::string name = request.input_path.filename().string();
                if (name == "broken.py") {
                    TranspileResult r;
                    r.language = SourceLanguage::Python;
                    r.attempts = 2;
                    r.error = "still does not compile after 1 repair round(s)";
                    CompilerResult c;
                    c.diagnostics = "broken.cpp:1:1: error: expected ';'";
                    r.history = {c, c};
                    return r;
                }
                if (name == "differs.rb") {
                    TranspileResult r = fake_success(request);
                    r.success = false;
                    r.language = SourceLanguage::Ruby;
                    r.error = "behaviour differs";
                    r.behavior.status = DiffStatus::Mismatch;
                    r.behavior.test_cases_run = 3;
                    r.behavior.test_cases_passed = 2;
                    r.behavior.mismatch_details = "case 3: expected \"1\", got \"2\"";
                    return r;
                }
                return fake_success(request);
            };
        },
        options);
    const BatchReport report = runner.run(scan.files);
    REQUIRE(report.files.size() == 4);
    CHECK(seen_retries == std::vector<int>({1, 1, 1}));  // the oversized file never reaches the LLM

    const auto find = [&](std::string_view name) -> const BatchFileResult& {
        return *std::find_if(report.files.begin(), report.files.end(),
                             [&](const BatchFileResult& f) { return f.source.generic_string() == name; });
    };
    CHECK(find("ok.py").status == BatchFileStatus::Translated);
    CHECK(find("broken.py").status == BatchFileStatus::TranslateFailed);
    CHECK(find("broken.py").diagnostics.find("expected ';'") != std::string::npos);
    CHECK(!find("broken.py").compiled);
    CHECK(find("differs.rb").status == BatchFileStatus::BehaviorMismatch);
    CHECK(find("differs.rb").tests_passed == 2);
    CHECK(find("huge.py").status == BatchFileStatus::InputError);
    CHECK(find("huge.py").error.find("1 MiB") != std::string::npos);
    CHECK(fs::exists(dir.path() / "out" / "ok.cpp"));
    CHECK(!fs::exists(dir.path() / "out" / "broken.cpp"));
    CHECK(!fs::exists(dir.path() / "out" / "differs.cpp"));
    CHECK(report.succeeded() == 1);
    CHECK(report.failed() == 3);
}

TEST_CASE("BatchRunner contains exceptions and a failing factory") {
    TempDirectory dir;
    REQUIRE(dir.valid());
    touch(dir.path() / "in" / "a.py");
    const ScanResult scan = scan_directory(dir.path() / "in", dir.path() / "out");

    BatchRunner throwing([]() -> TranspileFn {
        return [](const TranspileRequest&, const LogFn&) -> TranspileResult { throw std::runtime_error("boom"); };
    }, {});
    const BatchReport a = throwing.run(scan.files);
    REQUIRE(a.files.size() == 1);
    CHECK(a.files[0].status == BatchFileStatus::InternalError);
    CHECK(a.files[0].error.find("boom") != std::string::npos);

    BatchRunner no_factory([]() -> TranspileFn { throw std::runtime_error("no client"); }, {});
    const BatchReport b = no_factory.run(scan.files);
    CHECK(b.files[0].status == BatchFileStatus::InternalError);
}

TEST_CASE("BatchRunner clamps --jobs to the file count") {
    BatchOptions options;
    options.jobs = 16;
    BatchRunner runner([]() -> TranspileFn { return {}; }, options);
    CHECK(runner.run({}).jobs == 1);
}
